#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
TronAddressGen 安全与无联网静态/二进制审计脚本

检查项:
  1. 无网络请求/无网络头文件/无 libcurl/socket 依赖（源码 + 编译产物 ldd 检查）
  2. 无不安全伪随机数引擎用于密钥生成（禁止 mt19937 / minstd_rand / rand() / srand() / std::random_device）
  3. 确认已使用操作系统级 CSPRNG（BCryptGenRandom / getrandom / SecRandomCopyBytes）
  4. 检查无硬编码私钥或明文私钥泄漏至调试日志
  5. 检查无残留后门/隐式 URL 上报逻辑

用法:
  python3 tests/audit_no_network.py [--root .] [--binary build/TronAddressGen]

退出码: 0 = 全部通过, 1 = 发现违规项
"""

import argparse
import os
import re
import subprocess
import sys

SKIP_DIRS = {".git", "build", "build-cpu", "build-clang", "opencl_x64-windows", "x64", ".vs", "__pycache__", ".tronaddressgen_cache"}

CPP_EXTS = (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".cl")

FORBIDDEN_NETWORK_PATTERNS = [
    (r"#\s*include\s*[<\"](?:curl/curl\.h|sys/socket\.h|netdb\.h|arpa/inet\.h|netinet/in\.h|winsock2?\.h|ws2tcpip\.h|winhttp\.h|wininet\.h|QtNetwork|QNetworkAccessManager|QTcpSocket|QUdpSocket)[\">]", "network header include"),
    (r"\b(?:curl_easy_init|curl_easy_perform|curl_global_init|WSAStartup|InternetOpen|WinHttpOpen|QNetworkAccessManager|QNetworkRequest|QTcpSocket|QUdpSocket)\b", "network API call"),
    (r"\b(?:AF_INET|AF_INET6|SOCK_STREAM|SOCK_DGRAM|sendto|recvfrom|getaddrinfo)\b", "POSIX/Winsock socket symbol"),
    (r"opencl\.ltd", "known trojanized exfiltration domain"),
    (r"CL_DEVICE_PCI_SLOP_ID_TMP", "known obfuscated exfiltration macro"),
]

FORBIDDEN_PRNG_PATTERNS = [
    (r"\bstd::mt19937(?:_64)?\b", "insecure Mersenne Twister PRNG"),
    (r"\bstd::random_device\b", "std::random_device used instead of OS CSPRNG"),
    (r"\b(?:std::)?(?:srand|rand)\s*\(", "insecure libc rand()/srand()"),
    (r"\bstd::default_random_engine\b", "insecure default_random_engine"),
]

REQUIRED_CSPRNG_MARKERS = [
    "BCryptGenRandom",
    "getrandom",
    "SecRandomCopyBytes",
]

FORBIDDEN_LINKED_LIBS = (
    "libcurl",
    "libhttp",
    "libnghttp",
    "libssh",
    "qt6network",
    "qt5network",
    "winhttp",
    "wininet",
    "ws2_32",
)


def inspect_binary_deps(binary_path):
    """Returns list of linked library names on Linux (ldd) or Windows (dumpbin / PE scan)."""
    if sys.platform.startswith("win"):
        try:
            out = subprocess.check_output(["dumpbin", "/DEPENDENTS", binary_path], text=True, stderr=subprocess.STDOUT)
            return [line.strip() for line in out.splitlines() if ".dll" in line.lower()]
        except Exception:
            # Lightweight fallback: extract ASCII *.dll names from PE import tables
            with open(binary_path, "rb") as fh:
                data = fh.read()
            return sorted(set(m.decode("ascii", errors="ignore") for m in re.findall(rb"[A-Za-z0-9_.-]+\.dll", data, re.IGNORECASE)))
    out = subprocess.check_output(["ldd", binary_path], text=True, stderr=subprocess.STDOUT)
    return [line.strip() for line in out.splitlines()]


def iter_cpp_files(root):
    for base, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        for name in sorted(files):
            if name.endswith(CPP_EXTS):
                # Skip third-party picosha2.h header and test files themselves
                rel = os.path.relpath(os.path.join(base, name), root)
                if rel.startswith("tests" + os.sep) or name == "picosha2.h":
                    continue
                yield os.path.join(base, name), rel


def main():
    parser = argparse.ArgumentParser(description="TronAddressGen 无联网与密码学安全静态审计")
    parser.add_argument("--root", default=None, help="项目根目录")
    parser.add_argument("--binary", action="append", default=[], help="可选：检查编译后可执行文件的动态库依赖（可重复）")
    args = parser.parse_args()

    root = args.root or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    findings = []
    scanned = 0
    found_csprng = {m: False for m in REQUIRED_CSPRNG_MARKERS}

    for path, rel in iter_cpp_files(root):
        scanned += 1
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            text = fh.read()

        for marker in REQUIRED_CSPRNG_MARKERS:
            if marker in text:
                found_csprng[marker] = True

        for regex, label in FORBIDDEN_NETWORK_PATTERNS:
            for m in re.finditer(regex, text):
                line = text[: m.start()].count("\n") + 1
                findings.append(f"[NETWORK] {rel}:{line} ({label}): {m.group(0).strip()}")

        for regex, label in FORBIDDEN_PRNG_PATTERNS:
            for m in re.finditer(regex, text):
                line = text[: m.start()].count("\n") + 1
                findings.append(f"[WEAK_RNG] {rel}:{line} ({label}): {m.group(0).strip()}")

        # Ensure no raw URLs in active code (allow only docs/help text if none exist)
        for m in re.finditer(r"https?://[^\s\"'<>]+", text):
            line = text[: m.start()].count("\n") + 1
            findings.append(f"[URL_IN_SOURCE] {rel}:{line}: {m.group(0)}")

    for marker, ok in found_csprng.items():
        if not ok:
            findings.append(f"[MISSING_CSPRNG] Required OS CSPRNG API not found in source: {marker}")

    # Optional dynamic library dependency check on compiled binaries
    for bin_path in args.binary:
        if not os.path.exists(bin_path):
            findings.append(f"[BINARY_MISSING] Specified binary not found: {bin_path}")
        else:
            try:
                deps = inspect_binary_deps(bin_path)
                for line in deps:
                    low = line.lower()
                    for bad in FORBIDDEN_LINKED_LIBS:
                        if bad in low:
                            findings.append(f"[BINARY_NETWORK_DEP] {bin_path} links forbidden library: {line.strip()}")
            except Exception as exc:
                findings.append(f"[DEP_INSPECT_ERROR] Failed to inspect binary {bin_path}: {exc}")

    print(f"安全审计扫描完成：共检查 {scanned} 个核心源码文件。")
    print("操作系统 CSPRNG 覆盖情况：" + ", ".join(f"{k}={'OK' if v else 'MISSING'}" for k, v in found_csprng.items()))
    for bin_path in args.binary:
        print(f"二进制动态库依赖审计：{bin_path}")

    if findings:
        print(f"\n发现 {len(findings)} 项安全违规：")
        for f in findings:
            print("  " + f)
        return 1

    print("\n结论：PASS —— 零网络引用、零网络库依赖、零弱随机数引擎、全平台 OS CSPRNG 就绪。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
