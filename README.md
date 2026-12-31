# TronAddressGen

安全、高性能、可独立验证的 **TRON（波场）靓号地址生成器**（C++17 / OpenCL GPU / 多线程 CPU）。

## 核心特性

- **真实 TRON 地址派生与校验**：严格遵循 `私钥 -> secp256k1 非压缩公钥 -> Keccak-256（0x01 填充）-> 后 20 字节 -> 0x41 主网前缀 -> 双 SHA-256 校验和 -> Base58Check 34 位地址`。
- **三阶段公私钥分离安全架构**（默认推荐）：
  1. **阶段 1（离线）**：使用操作系统级 CSPRNG（Windows `BCryptGenRandom` / Linux `getrandom` / macOS `SecRandomCopyBytes`）与拒绝采样生成基础密钥对 `(k0, P0)`，基础私钥仅留存离线本地。
  2. **阶段 2（GPU / CPU 搜索）**：仅传入基础公钥 `P0` 与公开偏移量 `s`（`P = P0 + s × G`），**基础私钥永不进入 GPU 显存**；每条命中均由主机侧 CPU 独立重新派生并复核，不一致立即报错中止。
  3. **阶段 3（离线还原）**：在可信离线环境计算 `k = (k0 + s) mod n`，独立重新派生 TRON 地址并与搜索结果比对，完全一致才允许显式导出私钥（`0600` 权限、禁止覆盖已有文件、内存可靠清零）。
- **完整匹配能力**：
  - 支持 1–10 位前缀、1–10 位后缀（已彻底修复原版 10 位后缀漏检第 10 位与 Base58 栈越界问题）。
  - 支持单规则内 **前缀 AND 后缀**、多规则间 **OR**（上限 256 条，使用 `uint32_t` 防止 `cl_uchar` 溢出）。
  - 支持 `--matching`（34 位地址/模板/文件）、`--prefix`、`--suffix`、可重复 `--rule PREFIX:SUFFIX`、`--case-insensitive`、`--strict-address`。
  - 自动兼容 CRLF / LF / UTF-8 BOM、忽略空行与 `#`/`//` 注释、自动去重，并拦截非法 Base58 字符（`0`/`O`/`I`/`l`）与波场主网数学不可达前缀（超出 `T9yD14Nj...`–`TYsbWxNn...` 范围）。
- **高性能 OpenCL GPU 与无 GPU 回退**：
  - secp256k1 快速模约简（`p = 2^256 - (2^32 + 977)`）、融合 `profanity_iterate_tron` 内核（消除全局内存往返）、`__constant` 常量表 + 16 字滚动 SHA-256、32 位 limb Base58 编码。
  - **数学无损快速预过滤**：前缀规则在双 SHA-256 前执行 Top-64 位区间预过滤；后缀规则在 Base58 前执行 `mod 3364 (= 58^2)` 点积预过滤（跳过 98.28%–99.97% 的完整 Base58 编码）。
  - 每张设备独立线程调度（避免 OpenCL 回调死锁）、全句柄 RAII 零泄漏、内容寻址内核缓存（自动校验驱动/设备/参数/源码哈希，失效自动回退重编）。
  - 内置 `--auto-tune` 实测自动调优、`--benchmark` / `--bench-sweep` 独立基准测试、`--self-test` 内置交叉自检，以及无 GPU 时自动回退的多线程 CPU 后端。
- **完全离线无联网**：永久移除并禁用 `--post` 网络上报，零网络库依赖，附带自动化无联网安全审计脚本 `tests/audit_no_network.py`。

## 编译说明

### Linux / macOS（CMake + C++17）

Linux 依赖 OpenCL 开发头文件与 ICD（无 OpenCL 时自动降级构建纯 CPU 版本）：

```bash
# Ubuntu / Debian（如无独立 GPU 可安装 pocl-opencl-icd 验证 OpenCL 路径）
sudo apt-get install -y cmake g++ opencl-headers ocl-icd-opencl-dev

cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

仅编译纯 CPU 版本（不依赖 OpenCL SDK）：

```bash
cmake -B build-cpu -DTRON_ENABLE_OPENCL=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-cpu -j
```

### Windows（Visual Studio 2022 或 CMake）

1. 使用 **Visual Studio 2022** 打开 `TronAddressGen.sln`，选择 `Release | x64` 直接生成（工程已内置 `opencl_x64-windows` 头文件/库、C++17、`/utf-8` 与 `bcrypt.lib`）。
2. 或使用 CMake：
   ```powershell
   cmake -B build -A x64
   cmake --build build --config Release
   ```

## 快速上手

### 1. 运行内置密码学与 GPU/CPU 自检

```bash
./build/TronAddressGen --self-test
# 无独立 GPU 时可使用 --device-type all 检测 OpenCL CPU 设备
./build/TronAddressGen --self-test --device-type all
```

### 2. 推荐三阶段安全流程（私钥不进入 GPU）

```bash
# 阶段 1：在可信离线机器生成基础密钥对（私钥文件自动设 0600，默认不在终端打印）
./build/TronAddressGen --keygen --key-out base_key.json --pub-out base_pub.json

# 阶段 2：仅将 base_pub.json 拷贝至 GPU 机器执行搜索（仅输出公开地址与偏移量）
./build/TronAddressGen --pub-file base_pub.json --suffix 888888 --quit-count 1 --output hits.jsonl

# 多规则 / 前后缀组合示例
./build/TronAddressGen --pub-file base_pub.json --rule TA8:888888 --rule TM9:999999 --quit-count 3 --output hits.jsonl

# 阶段 3：将 hits.jsonl 拷回可信离线机器，还原最终私钥并独立复核地址一致性
./build/TronAddressGen --recover --key-file base_key.json --results-file hits.jsonl --export-key final_keys.json
```

> 也可通过 `--key-stdin` 从标准输入传入基础私钥，避免密钥出现在命令行历史或进程列表中：
> `cat base_key.hex | ./build/TronAddressGen --recover --key-stdin --offset <OFFSET> --expected-address <TRON_ADDR> --export-key final.json`

### 3. 硬件检测、自动调优与性能基准测试

```bash
# 列出检测到的 OpenCL 设备与 CPU 核心信息
./build/TronAddressGen --list-devices

# 自动实测不同工作组与批次参数并选择最优配置
./build/TronAddressGen --pub-file base_pub.json --suffix 888888 --auto-tune --quit-count 1

# 独立性能基准测试与多参数扫描
./build/TronAddressGen --benchmark --duration 5
./build/TronAddressGen --benchmark --bench-sweep --duration 5
```

### 4. 旧版单阶段直接搜索兼容模式（仅限完全可信的离线本机）

为防止误用旧版流程，直接省略 `--public-key` / `--pub-file` 会被拦截并提示三阶段流程。若确认处于离线可信环境且需要旧版单步体验，必须显式传入 `--unsafe-direct-key`：

```bash
./build/TronAddressGen --unsafe-direct-key --matching TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D --suffix-count 6 --quit-count 1 --export-key direct_keys.json
```

## 自动化测试与安全审计

```bash
# C++ 单元测试 + 第三方 libsecp256k1 / OpenSSL 3 独立交叉验证 + OpenCL 植入测试
./build/tron_tests

# 源码与二进制无联网、无弱随机数审计
python3 tests/audit_no_network.py --binary build/TronAddressGen

# 端到端 CLI 工作流与安全边界测试
python3 tests/test_cli_e2e.py --binary build/TronAddressGen
```

## 工程验收文档

完整优化记录、安全审计、测试报告、性能基准对比与迁移指南位于 `docs/optimization/`：

- [优化总结](docs/optimization/optimization_summary.md)
- [安全审计报告](docs/optimization/security_audit.md)
- [测试报告](docs/optimization/test_report.md)
- [性能基准报告](docs/optimization/benchmark_report.md)
- [迁移与使用指南](docs/optimization/migration_and_usage.md)

## 安全提示

1. 使用任何生成的靓号地址接收大额资产前，请务必离线验证私钥可正确派生出目标 TRON 地址。
2. 建议为高价值 TRON 账户配置多重签名（Multi-Sig）权限。
3. 妥善离线保管 `base_key.json` 与 `final_keys.json`，切勿上传、截图或提交至代码仓库。
