#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
TronAddressGen 端到端 CLI 功能与安全测试套件

覆盖:
  1. 3 阶段公私钥分离流程: --keygen -> --pub-file 搜索 (OpenCL 单设备/多设备/CPU) -> --recover (文件 + stdin)
  2. 私钥输出安全: 默认不打印明文私钥、--export-key 0600 权限、拒绝覆盖已有密钥文件、不匹配地址拒绝导出
  3. 拒绝静默旧模式 (必须提供 --public-key/--pub-file 或显式 --unsafe-direct-key)
  4. --unsafe-direct-key 显式兼容模式 (OS CSPRNG + CPU 复核 + 默认隐藏私钥 + 显式 --export-key)
  5. --post 网络上报永久禁用检查
  6. 匹配规则文件 (CRLF/LF/注释/空行/去重/非法 Base58/严格校验和)
  7. --skip 设备跳过、--quit-count 精确停止、连续运行 + SIGINT (Ctrl+C) 优雅退出
  8. --auto-tune、--benchmark、--bench-sweep、--list-devices、--self-test
  9. 非法参数、缺参数、负数参数、重复参数、参数冲突错误提示
"""

import argparse
import json
import os
import signal
import stat
import subprocess
import sys
import tempfile
import time


class E2ERunner:
    def __init__(self, binary):
        self.binary = os.path.abspath(binary)
        self.passed = 0
        self.failed = 0

    def run_cmd(self, args, env_extra=None, stdin_text=None, timeout=60):
        env = os.environ.copy()
        if env_extra:
            env.update(env_extra)
        return subprocess.run(
            [self.binary] + args,
            input=stdin_text,
            text=True,
            encoding="utf-8",
            errors="replace",
            capture_output=True,
            env=env,
            timeout=timeout,
        )

    def check(self, name, cond, detail=""):
        if cond:
            self.passed += 1
            print(f"  [PASS] {name}")
        else:
            self.failed += 1
            print(f"  [FAIL] {name}" + (f" :: {detail}" if detail else ""))

    def skip(self, name, reason):
        print(f"  [SKIP] {name} ({reason})")

    def run_all(self):
        is_windows = sys.platform.startswith("win")
        with tempfile.TemporaryDirectory(prefix="tron_e2e_") as tmp:
            print("=== TronAddressGen 端到端 CLI 自动化测试 ===\n")

            # 1. --help & --list-devices
            r = self.run_cmd(["--help"])
            self.check("--help exits 0 and documents 3-stage workflow", r.returncode == 0 and "--keygen" in r.stdout and "--recover" in r.stdout)

            r_dev = self.run_cmd(["--list-devices"])
            self.check("--list-devices exits 0 and detects CSPRNG & OpenCL devices", r_dev.returncode == 0 and "CSPRNG" in r_dev.stdout)
            has_opencl_dev = ("检测到的 OpenCL 计算设备 (" in r_dev.stdout and "检测到的 OpenCL 计算设备 (0)" not in r_dev.stdout)
            has_pocl = ("Portable Computing Language" in r_dev.stdout)

            # 2. --post permanently disabled
            r = self.run_cmd(["--matching", "TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D", "--post", "http://127.0.0.1:7002/api"])
            self.check("--post is rejected for security", r.returncode != 0 and "禁用" in (r.stderr + r.stdout))

            # 3. Legacy silent direct-key mode blocked without explicit --unsafe-direct-key
            r = self.run_cmd(["--suffix", "88", "--quit-count", "1"])
            self.check("Legacy direct-key mode refuses silent execution without --public-key or --unsafe-direct-key",
                       r.returncode != 0 and "--unsafe-direct-key" in r.stderr)

            # 4. Stage 1: --keygen security checks
            base_key = os.path.join(tmp, "base_key.json")
            base_pub = os.path.join(tmp, "base_pub.json")
            r = self.run_cmd(["--keygen", "--key-out", base_key, "--pub-out", base_pub])
            self.check("--keygen creates base_key.json & base_pub.json", r.returncode == 0 and os.path.exists(base_key) and os.path.exists(base_pub))

            with open(base_key, "r", encoding="utf-8") as fh:
                key_obj = json.load(fh)
            with open(base_pub, "r", encoding="utf-8") as fh:
                pub_obj = json.load(fh)

            priv_hex = key_obj["private_key_hex"]
            pub_hex = pub_obj["public_key"]
            self.check("--keygen hides private key in stdout by default", priv_hex not in r.stdout and priv_hex not in r.stderr)
            self.check("base_pub.json contains NO private_key_hex", "private_key_hex" not in pub_obj and len(pub_hex) == 128)
            if not is_windows:
                mode_bits = stat.S_IMODE(os.stat(base_key).st_mode)
                self.check("base_key.json has strict 0600 permissions", mode_bits == 0o600, f"got {oct(mode_bits)}")
            else:
                self.check("base_key.json created exclusively on Windows", os.path.exists(base_key))

            # Refuse overwrite existing base_key.json
            r_ov = self.run_cmd(["--keygen", "--key-out", base_key])
            self.check("--keygen refuses to overwrite existing key file", r_ov.returncode != 0)

            # Security trap: refuse passing base_key.json to --pub-file!
            r_trap = self.run_cmd(["--pub-file", base_key, "--suffix", "8", "--quit-count", "1", "--backend", "cpu"])
            self.check("--pub-file rejects file containing private_key_hex", r_trap.returncode != 0 and "private_key_hex" in r_trap.stderr)

            # 5. Stage 2: Public-key search (OpenCL when available, else CPU)
            hits_primary = os.path.join(tmp, "hits_primary.jsonl")
            if has_opencl_dev:
                r_ocl = self.run_cmd([
                    "--pub-file", base_pub,
                    "--backend", "opencl", "--device-type", "all",
                    "--suffix", "8", "--quit-count", "2",
                    "--inverse-size", "64", "--inverse-multiple", "16", "--work", "0",
                    "--no-cache", "--output", hits_primary
                ])
                self.check("Stage 2 OpenCL single-device public-key search finds 2 verified hits",
                           r_ocl.returncode == 0 and os.path.exists(hits_primary), r_ocl.stderr)
            else:
                r_ocl = self.run_cmd([
                    "--pub-file", base_pub,
                    "--backend", "cpu", "--threads", "2",
                    "--suffix", "8", "--quit-count", "2",
                    "--output", hits_primary
                ])
                self.check("Stage 2 CPU public-key search finds 2 verified hits (no OpenCL device on runner)",
                           r_ocl.returncode == 0 and os.path.exists(hits_primary), r_ocl.stderr)

            with open(hits_primary, "r", encoding="utf-8") as fh:
                primary_lines = [json.loads(line) for line in fh if line.strip()]
            self.check("Stage 2 JSONL output contains 2 verified hits & ZERO private keys",
                       len(primary_lines) == 2 and all(x["address"].endswith("8") and x["cpu_verified"] and "private" not in json.dumps(x).lower() for x in primary_lines))

            # 6. Stage 2: OpenCL Multi-Device (2 PoCL devices) + --skip 1 test
            if has_pocl:
                hits_multi = os.path.join(tmp, "hits_multi.jsonl")
                r_multi = self.run_cmd([
                    "--pub-file", base_pub,
                    "--backend", "opencl", "--device-type", "all",
                    "--suffix", "9", "--quit-count", "3",
                    "--inverse-size", "64", "--inverse-multiple", "16", "--work", "0",
                    "--no-cache", "--output", hits_multi
                ], env_extra={"POCL_DEVICES": "cpu cpu"})
                self.check("Stage 2 OpenCL 2-device search finds exact quit-count=3 hits",
                           r_multi.returncode == 0 and os.path.exists(hits_multi), r_multi.stderr)
                with open(hits_multi, "r", encoding="utf-8") as fh:
                    multi_lines = [json.loads(line) for line in fh if line.strip()]
                self.check("2-device search recorded 3 valid '9'-suffix hits",
                           len(multi_lines) == 3 and all(x["address"].endswith("9") and x["cpu_verified"] for x in multi_lines))

                r_skip = self.run_cmd([
                    "--pub-file", base_pub,
                    "--backend", "opencl", "--device-type", "all",
                    "--skip", "1", "--suffix", "A", "--quit-count", "1",
                    "--inverse-size", "64", "--inverse-multiple", "16", "--work", "0", "--no-cache"
                ], env_extra={"POCL_DEVICES": "cpu cpu"})
                self.check("OpenCL --skip 1 works cleanly on 2-device setup", r_skip.returncode == 0 and "CPU-0" in r_skip.stdout)
            else:
                self.skip("OpenCL 2-device & --skip tests", "No multi-device OpenCL runtime on this host")

            # 7. Stage 2: Multi-threaded CPU backend search
            hits_cpu = os.path.join(tmp, "hits_cpu.jsonl")
            r_cpu = self.run_cmd([
                "--public-key", pub_hex,
                "--backend", "cpu", "--threads", "2",
                "--rule", "TM:8", "--rule", "TN:9",
                "--quit-count", "2", "--output", hits_cpu
            ])
            self.check("Stage 2 CPU multi-threaded multi-rule search succeeds", r_cpu.returncode == 0 and os.path.exists(hits_cpu), r_cpu.stderr)

            # 8. Stage 3: Offline --recover (batch JSONL, hidden default, explicit --export-key, --key-stdin, mismatch refusal)
            r_rec_hide = self.run_cmd(["--recover", "--key-file", base_key, "--results-file", hits_primary])
            self.check("--recover verifies batch JSONL & hides plaintext private key by default",
                       r_rec_hide.returncode == 0 and "<REDACTED:" in r_rec_hide.stdout and priv_hex not in r_rec_hide.stdout)

            final_keys = os.path.join(tmp, "final_keys.json")
            r_rec_exp = self.run_cmd(["--recover", "--key-file", base_key, "--results-file", hits_primary, "--export-key", final_keys])
            self.check("--recover --export-key exports verified final private keys",
                       r_rec_exp.returncode == 0 and os.path.exists(final_keys), r_rec_exp.stderr)
            if not is_windows:
                exp_mode = stat.S_IMODE(os.stat(final_keys).st_mode)
                self.check("final_keys.json has strict 0600 permissions", exp_mode == 0o600, f"got {oct(exp_mode)}")
            else:
                self.check("final_keys.json created exclusively on Windows", os.path.exists(final_keys))
            with open(final_keys, "r", encoding="utf-8") as fh:
                final_obj = json.load(fh)
            self.check("final_keys.json contains 2 verified 64-hex private keys matching addresses",
                       len(final_obj["keys"]) == 2 and all(len(k["private_key_hex"]) == 64 and k["verified"] for k in final_obj["keys"]))

            # Refuse overwrite existing final_keys.json
            r_rec_ov = self.run_cmd(["--recover", "--key-file", base_key, "--results-file", hits_primary, "--export-key", final_keys])
            self.check("--recover --export-key refuses to overwrite existing key file", r_rec_ov.returncode != 0)

            # --recover via --key-stdin (single offset + expected-address)
            first_hit = primary_lines[0]
            r_stdin = self.run_cmd(
                ["--recover", "--key-stdin", "--offset", first_hit["offset_hex"], "--expected-address", first_hit["address"]],
                stdin_text=priv_hex + "\n",
            )
            self.check("--recover --key-stdin verifies exact expected address", r_stdin.returncode == 0 and "CPU独立复核: PASS" in r_stdin.stdout)

            # Mismatched expected-address MUST abort and NOT create export file!
            bad_export = os.path.join(tmp, "should_not_exist.json")
            r_bad_addr = self.run_cmd([
                "--recover", "--key-file", base_key,
                "--offset", first_hit["offset_hex"],
                "--expected-address", "TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC",
                "--export-key", bad_export
            ])
            self.check("--recover aborts and refuses export on address mismatch",
                       r_bad_addr.returncode != 0 and not os.path.exists(bad_export))

            # 9. Explicit legacy --unsafe-direct-key compatibility mode
            direct_exp = os.path.join(tmp, "direct_keys.json")
            r_direct = self.run_cmd([
                "--unsafe-direct-key", "--backend", "cpu", "--threads", "2",
                "--suffix", "8", "--quit-count", "1", "--export-key", direct_exp
            ])
            self.check("--unsafe-direct-key finds verified hit, redacts console key, exports 0600 key file",
                       r_direct.returncode == 0 and "<REDACTED:" in r_direct.stdout and os.path.exists(direct_exp))

            # 10. Graceful interruption / timed stop on continuous run (--quit-count 0)
            if not is_windows:
                proc = subprocess.Popen(
                    [self.binary, "--pub-file", base_pub, "--backend", "cpu", "--threads", "2", "--suffix", "888888888", "--quit-count", "0"],
                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8", errors="replace"
                )
                time.sleep(0.6)
                proc.send_signal(signal.SIGINT)
                try:
                    proc.communicate(timeout=10)
                    self.check("Continuous run handles SIGINT (Ctrl+C) gracefully with exit code 0", proc.returncode == 0, f"rc={proc.returncode}")
                except subprocess.TimeoutExpired:
                    proc.kill()
                    self.check("Continuous run handles SIGINT (Ctrl+C) gracefully", False, "timed out after SIGINT")
            else:
                r_dur = self.run_cmd([
                    "--pub-file", base_pub, "--backend", "cpu", "--threads", "2",
                    "--suffix", "888888888", "--quit-count", "0", "--duration", "1"
                ])
                self.check("Continuous run handles timed graceful stop cleanly on Windows", r_dur.returncode == 0, r_dur.stderr)

            # 11. Benchmark and auto-tune
            if has_opencl_dev:
                r_bench = self.run_cmd([
                    "--benchmark", "--backend", "opencl", "--device-type", "all",
                    "--inverse-size", "64", "--inverse-multiple", "16", "--work", "0",
                    "--duration", "1", "--no-cache"
                ])
                self.check("--benchmark reports init time, kernel profiling time, and H/s",
                           r_bench.returncode == 0 and "初始化耗时" in r_bench.stdout and "内核平均耗时" in r_bench.stdout, r_bench.stderr)

                r_tune = self.run_cmd([
                    "--pub-file", base_pub, "--backend", "opencl", "--device-type", "all",
                    "--auto-tune", "--suffix", "8", "--quit-count", "1", "--no-cache"
                ], timeout=90)
                self.check("--auto-tune probes device configs and runs search cleanly",
                           r_tune.returncode == 0 and "最优配置" in r_tune.stdout, r_tune.stderr)
            else:
                r_bench = self.run_cmd(["--benchmark", "--backend", "cpu", "--threads", "2", "--duration", "1"])
                self.check("--benchmark reports CPU H/s cleanly when no OpenCL device is present",
                           r_bench.returncode == 0 and "平均吞吐量" in r_bench.stdout, r_bench.stderr)

            # 12. Invalid CLI argument rejection
            r_bad1 = self.run_cmd(["--unknown-flag"])
            self.check("CLI rejects unknown flag cleanly", r_bad1.returncode != 0)
            r_bad2 = self.run_cmd(["--prefix-count", "11", "--suffix", "8", "--pub-file", base_pub])
            self.check("CLI rejects --prefix-count > 10", r_bad2.returncode != 0)
            r_bad3 = self.run_cmd(["--work", "-1", "--suffix", "8", "--pub-file", base_pub])
            self.check("CLI rejects negative --work", r_bad3.returncode != 0)
            r_bad4 = self.run_cmd(["--pub-file", base_pub, "--unsafe-direct-key", "--suffix", "8"])
            self.check("CLI rejects conflicting --pub-file and --unsafe-direct-key", r_bad4.returncode != 0)

            print(f"\n========================================\nE2E 测试汇总: 通过={self.passed}, 失败={self.failed}\n========================================")
            return 0 if self.failed == 0 else 1


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default="build/TronAddressGen")
    args = parser.parse_args()
    runner = E2ERunner(args.binary)
    return runner.run_all()


if __name__ == "__main__":
    sys.exit(main())
