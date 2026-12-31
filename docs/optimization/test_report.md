# TronAddressGen 全量测试与交叉验证报告

---

## 1. 测试环境与依赖版本

| 项目 | 详情 |
| --- | --- |
| 操作系统 | Linux `6.18.65 #1-DevBox SMP PREEMPT_DYNAMIC x86_64` (Ubuntu 24.04) |
| CPU / 内存 | Intel(R) Xeon(R) CPU @ 2.30GHz (4 核心) / 15 GiB RAM |
| 编译器（多编译器验证） | `g++ 13.3.0`（主构建与纯 CPU 构建）、`clang++ 18.1.3`（交叉编译器构建） |
| 构建系统 | CMake `3.28.3` + CTest |
| OpenCL 运行时 | PoCL `5.0+debian` (OpenCL 3.0, LLVM 16.0.6)，单设备与 `POCL_DEVICES="cpu cpu"` 双设备 |
| GUI 框架 | Linux Qt `6.4.2` Widgets (`offscreen`)；Windows CI Qt `6.7.3` Widgets (`msvc2019_64`) |
| Windows x64 CI 环境 | GitHub Actions `windows-latest` (MSVC `14.52.37025`, Windows SDK `10.0.26100.0`, Ninja, Inno Setup 6) |
| 第三方独立交叉验证库 | Bitcoin Core `libsecp256k1` (`0.2.0-2`)、OpenSSL `libcrypto` (`3.0.13`) |
| 资产安全声明 | 所有测试均使用公开测试向量（如 `k = 1`、`k = n - 1`）或运行期临时生成的无资产随机测试密钥，并在测试结束后自动清理；未在任何测试中使用或提交真实资产私钥 |

---

## 2. 测试汇总总览

### 2.1 Linux 主构建（GCC 13.3.0 + Qt 6.4.2 + OpenCL 3.0）核心与 GUI 测试套件

| 序号 | 测试套件 | 执行命令 | 总数 | 通过 | 失败 | 跳过 | 结论 |
| :---: | --- | --- | ---: | ---: | ---: | ---: | :---: |
| 1 | 内置密码学与前后端交叉自检 | `./build/TronAddressGen-cli --self-test --device-type all` | 29 | 29 | 0 | 0 | **PASS** |
| 2 | C++ 单元测试 + `libsecp256k1`/OpenSSL + 双设备 OpenCL | `POCL_DEVICES="cpu cpu" ./build/tron_tests` | 43 | 43 | 0 | 0 | **PASS** |
| 3 | Qt 6 Widgets 桌面 GUI 自动化套件（双设备/暂停恢复/离线还原/自检） | `QT_QPA_PLATFORM=offscreen POCL_DEVICES="cpu cpu" ./build/tron_gui_tests -v2` | 8 | 8 | 0 | 0 | **PASS** |
| 4 | 桌面 GUI 端到端冒烟验证 | `QT_QPA_PLATFORM=offscreen ./build/TronAddressGen --gui-smoke-test` | 1 | 1 | 0 | 0 | **PASS** |
| 5 | 无联网 / 弱 PRNG / 动态库安全审计（GUI + CLI 双产物） | `python3 tests/audit_no_network.py --binary build/TronAddressGen --binary build/TronAddressGen-cli` | 1 | 1 | 0 | 0 | **PASS** |
| 6 | CLI 端到端全流程测试（三阶段/多卡/CPU/信号/安全） | `python3 tests/test_cli_e2e.py --binary build/TronAddressGen-cli` | 31 | 31 | 0 | 0 | **PASS** |
| — | **Linux 主构建独立测试用例合计** | — | **113** | **113** | **0** | **0** | **100% PASS** |
| 7 | CTest 集成回归（含 GUI + 核心 + CLI 自检） | `ctest --test-dir build --output-on-failure` | 3 | 3 | 0 | 0 | **PASS** |

### 2.2 多编译器、纯 CLI/纯 CPU 与真实 Windows x64 CI 验证

| 序号 | 构建变体 / 环境 | 编译警告数 | 执行命令 / CI 作业 | 总数 | 通过 | 失败 | 跳过 | 跳过原因 |
| :---: | --- | ---: | --- | ---: | ---: | ---: | ---: | --- |
| 8 | Clang 18.1.3 + OpenCL 3.0 | 0 | `POCL_DEVICES="cpu cpu" /tmp/tron_clang_verify/tron_tests` | 43 | 43 | 0 | 0 | 无 |
| 9a | GCC 13.3.0 纯 CPU 构建 (`-DTRON_ENABLE_OPENCL=OFF`) | 0 | `/tmp/tron_cpu_verify/tron_tests` | 37 | 36 | 0 | 1 | 显式关闭 OpenCL，预期跳过 OpenCL 区块 |
| 9b | GCC 13.3.0 纯 CPU 构建 (`-DTRON_ENABLE_OPENCL=OFF`) | 0 | `/tmp/tron_cpu_verify/TronAddressGen --self-test` | 28 | 27 | 0 | 1 | 显式关闭 OpenCL，预期跳过 OpenCL 交叉验证 |
| 10 | GCC 13.3.0 纯 CLI 构建 (`-DTRON_BUILD_GUI=OFF`) | 0 | `ctest --test-dir /tmp/tron_cli_only_verify --output-on-failure` | 2 | 2 | 0 | 0 | 无 |
| 11 | **Windows x64 MSVC 14.52 + Qt 6.7.3 (GitHub Actions `#53057100242`)** | 0 错误 | `tron_tests.exe` + `TronAddressGen-cli.exe --self-test` + `tron_gui_tests.exe` + `audit_no_network.py` + `test_cli_e2e.py` + 洁净 Windows 便携版/安装版冒烟与卸载 | 92+ | 89+ | 0 | 3 | Windows Runner 无物理 GPU 且无外部 `libsecp256k1`（详见 [`gui_release_report.md`](gui_release_report.md)） |

---

## 3. 全量测试清单与结果明细

### 3.1 内置密码学与后端自检（`--self-test --device-type all`，29/29 通过）

| 类别 | 测试项 | 结果 |
| --- | --- | :---: |
| 哈希标准向量 | Keccak-256(`""`) 确认 `0x01` 填充（非 SHA3 `0x06`） | PASS |
| 哈希标准向量 | Keccak-256(`"abc"`) 标准测试向量 | PASS |
| 哈希标准向量 | SHA-256(`""`) NIST 测试向量 | PASS |
| 哈希标准向量 | SHA-256(`"abc"`) NIST 测试向量 | PASS |
| secp256k1 & TRON | `1 * G == G` 且位于曲线上 | PASS |
| secp256k1 & TRON | 私钥 `k = 1` → Keccak-256 后 20 字节验证 | PASS |
| secp256k1 & TRON | 私钥 `k = 1` → Base58Check 地址 `TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC` | PASS |
| secp256k1 & TRON | `validateTronAddress(k=1)` 格式与校验和验证 | PASS |
| secp256k1 & TRON | `2 * G` 已知 X 坐标验证 | PASS |
| 曲线阶边界与标量合成 | 非法私钥 `0` 拒绝 | PASS |
| 曲线阶边界与标量合成 | 非法私钥 `n` 拒绝 | PASS |
| 曲线阶边界与标量合成 | 合法边界私钥 `n - 1` 接受 | PASS |
| 曲线阶边界与标量合成 | `(n - 1) * G == -G`（X 相同、Y 取模反） | PASS |
| 曲线阶边界与标量合成 | `combinePrivateKeyAndOffset(n - 1, 1)` 拒绝合成后的非法零标量 | PASS |
| 曲线阶边界与标量合成 | `combinePrivateKeyAndOffset(n - 1, 2)` 正确模 `n` 回绕为 `1` | PASS |
| 256 位偏移量进位修复 | 中间 64 位字为 `0` 时不发生原版虚假进位 | PASS |
| 256 位偏移量进位修复 | 跨 limb 与 `foundId` 的 256 位进位链精确传播 | PASS |
| 系统 CSPRNG | `Linux getrandom(2)` 连续生成 64 个唯一且合法的 secp256k1 私钥 | PASS |
| 后缀边界回归 | 后缀长度 `1` 精确匹配且任意单字符翻转均拒绝 | PASS |
| 后缀边界回归 | 后缀长度 `5` 精确匹配且任意单字符翻转均拒绝 | PASS |
| 后缀边界回归 | 后缀长度 `6` 精确匹配且任意单字符翻转均拒绝 | PASS |
| 后缀边界回归 | 后缀长度 `9` 精确匹配且任意单字符翻转均拒绝 | PASS |
| 后缀边界回归 | 后缀长度 `10` 精确匹配且任意单字符翻转均拒绝 | PASS |
| 规则引擎语义 | 多规则 OR + 单规则（前缀 AND 后缀）语义验证 | PASS |
| 规则引擎语义 | 拒绝数学上不可达的 TRON 主网前缀（`T999 < T9yD...`） | PASS |
| 规则引擎语义 | 拒绝非法 Base58 字符（`0`/`O`/`I`/`l`） | PASS |
| 端到端后端验证 | CPU 后端公钥分离搜索 + `(k0 + s) mod n` 离线还原一致性 | PASS |
| OpenCL 交叉验证 | OpenCL 内核 vs CPU 逐比特比对 32 组 Keccak-256 + 双 SHA-256 + Base58Check | PASS |
| OpenCL 交叉验证 | OpenCL 实时公钥分离搜索 + 前/后缀预过滤 + 离线还原一致性 | PASS |

### 3.2 C++ 单元测试与第三方密码学库交叉验证（`tron_tests`，43/43 通过）

#### 模块 1：密码学核心与第三方库独立交叉验证（17/17）
1. `Keccak-256("") == c5d24601...` — **PASS**
2. `Keccak-256("abc") == 4e03657a...` — **PASS**
3. `Keccak-256(200*'A')` 跨块确定性 — **PASS**
4. **SHA-256 与 OpenSSL 3 `EVP_sha256` 独立交叉验证**（覆盖 `0/1/3/21/32/55/56/63/64/65/128/200` 共 12 组边界长度） — **PASS**
5. **secp256k1 `derivePublicKey` 及压缩公钥解压与 Bitcoin Core `libsecp256k1` 独立交叉验证**（69 组私钥，含 `1, 2, 3, n-2, n-1` 边界与 64 组随机密钥） — **PASS**
6. **secp256k1 `P0 + offset * G` 与 Bitcoin Core `libsecp256k1` `secp256k1_ec_pubkey_tweak_add` 独立交叉验证**（69 对公钥/偏移量） — **PASS**
7. 私钥 `1` 对应 TRON 地址 `TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC` — **PASS**
8. `validateTronAddress` 接受真实合法 TRON 地址 — **PASS**
9. `validateTronAddress` 识别手工篡改模板的校验和错误 — **PASS**
10. `validateTronAddress` 拒绝含 `0`/`O` 非 Base58 字符的地址 — **PASS**
11. `validateTronAddress` 拒绝 33 位错误长度地址 — **PASS**
12. `isValidPrivateKey(0) == false` — **PASS**
13. `isValidPrivateKey(N) == false` — **PASS**
14. `isValidPrivateKey(N + 1) == false` — **PASS**
15. `isValidPrivateKey(2^256 - 1) == false` — **PASS**
16. OS CSPRNG 生成 512 个唯一合法私钥且比特 0/1 分布均衡（约 0.5） — **PASS**
17. 多设备偏移量分区严格互斥、小于 `N` 且无 256 位溢出 — **PASS**

#### 模块 2：TRON 匹配规则、边界与无损预过滤（9/9）
18. 后缀长度 `1..10` 全长度精确匹配且每个字符位单独翻转均拒绝 — **PASS**
19. 前缀长度 `1..10` 全长度精确匹配且每个字符位单独翻转均拒绝 — **PASS**
20. CRLF + UTF-8 BOM + 空行 + `#`/`//` 注释 + 重复规则去重（3 条唯一规则、去重 1 条） — **PASS**
21. 多规则 OR 命中规则 `#0`（34 位真实地址） — **PASS**
22. 多规则 OR 命中规则 `#1`（`PREFIX:SUFFIX` 组合规则） — **PASS**
23. `--strict-address` 拒绝校验和无效的 34 位模板地址 — **PASS**
24. 默认模板模式兼容有效 Base58 的 34 位靓号模板并发出告警 — **PASS**
25. 规则数量上限校验（270 条规则 > 256 上限被明确拒绝，彻底防止 `cl_uchar` 溢出） — **PASS**
26. 前缀 Top-64 与后缀 `mod 3364` 快速预过滤在 300 个随机 TRON 地址上实现 **0 漏报（0 false negatives）** — **PASS**

#### 模块 3：`ArgParser` 严格校验、`SpeedSample` 与私钥存储安全（10/10）
27. `ArgParser` 拒绝无符号数值参数的负数输入 — **PASS**
28. `ArgParser` 拒绝数值参数尾部非数字垃圾字符 — **PASS**
29. `ArgParser` 拒绝不可重复选项的重复传参 — **PASS**
30. `ArgParser` 拒绝缺少参数值的选项 — **PASS**
31. `ArgParser` 正确解析 `--flag=value` 语法 — **PASS**
32. `SpeedSample` 在瞬时连续采样（0ms 间隔）下绝不产生 `NaN`/`Inf` — **PASS**
33. `secureZero` 可靠清零敏感内存缓冲区 — **PASS**
34. `writeSensitiveFileExclusive` 拒绝覆盖已存在的密钥文件 — **PASS**
35. `writeSensitiveFileExclusive` 在 POSIX 平台强制设置 `0600` 文件权限 — **PASS**
36. `loadPublicKeyFile` 拒绝误加载包含 `private_key_hex` 的私钥文件 — **PASS**

#### 模块 4：OpenCL 植入精确匹配、缓存回退与多设备调度（7/7）
37. **OpenCL 植入 10 位后缀命中**：精确命中目标偏移量并通过离线私钥还原 — **PASS**
38. **OpenCL 植入 10 位前缀命中**（开启 Top-64 预过滤）：精确命中目标偏移量 — **PASS**
39. **OpenCL 植入 10 位前缀 + 10 位后缀组合命中**：精确命中目标偏移量 — **PASS**
40. **OpenCL 10 位后缀负向回归测试**：当仅第 10 位后缀字符不同（9/10 匹配）时准确拒绝，确认修复原版 `for (i = 19; i > 10; --i)` 仅测 9 位缺陷 — **PASS**
41. OpenCL 内核二进制缓存：首次编译保存缓存，二次启动成功命中缓存 — **PASS**
42. OpenCL 损坏缓存安全回退：人为破坏缓存二进制后自动告警并回退至源码重新编译成功 — **PASS**
43. **多设备 OpenCL（2 设备 `POCL_DEVICES="cpu cpu"`）**：精确命中 `--quit-count 4`，`0` 错误、`0` 泄漏 — **PASS**

### 3.3 静态安全、零联网与动态库依赖审计（`tests/audit_no_network.py`，PASS）

- 扫描 `39` 个核心 C++/OpenCL 与 Qt 6 GUI 源文件：
  - **0** 处网络库/Socket/HTTP/QtNetwork 引用（无 `curl`/`libcurl`/`WinHTTP`/`WinINet`/`sys/socket.h`/`QNetworkAccessManager`/`QTcpSocket` 等）。
  - **0** 处不安全伪随机数引擎（无 `mt19937`/`mt19937_64`/`rand()`/`srand()`/`std::random_device`）。
  - 确认 3 平台系统 CSPRNG 全部实现到位：`BCryptGenRandom=OK`、`getrandom=OK`、`SecRandomCopyBytes=OK`。
- 检查编译产物依赖：
  - Linux (`ldd`)：`build/TronAddressGen`（Qt 6 GUI）与 `build/TronAddressGen-cli` 均零 `libQt6Network` / `libcurl` / `libssl` / `libssh` 链接。
  - Windows (`dumpbin /DEPENDENTS`，GitHub Actions Run `#53057100242`)：`TronAddressGen.exe` 与 `TronAddressGen-cli.exe` 均零网络 DLL 依赖，且 `OpenCL.dll` 位于延迟加载段。

### 3.4 Qt 6 Widgets 桌面 GUI 自动化测试（`tests/test_gui.cpp`，8/8 通过）

- 覆盖：硬件/OpenCL 探测、实时地址规则校验与主网可达性拦截、阶段 1 离线密钥生成与搜索期 `k0` 隔离、配置 JSON 保存/加载拒绝 `private_key_hex`、CPU 搜索与协作暂停/恢复/优雅停止、双设备 OpenCL (`POCL_DEVICES="cpu cpu"`) 搜索与释放、阶段 3 离线还原与导出权限校验、异步内置自检。详见 [`gui_release_report.md`](gui_release_report.md)。

### 3.5 CLI 端到端自动化测试（`tests/test_cli_e2e.py`，Linux 31/31、Windows 27/27 通过）

| 序号 | 端到端场景 | 结果 |
| :---: | --- | :---: |
| 1–4 | `--help` 文档完整、`--list-devices` 硬件与 CSPRNG 检测、`--post` 强制拒绝、默认阻止无提示直接私钥模式 | PASS (4/4) |
| 5–10 | `--keygen` 生成双文件、默认脱敏控制台私钥、公钥文件无私钥、私钥文件权限 `0600`、拒绝覆盖已有密钥、`--pub-file` 拒绝加载私钥文件 | PASS (6/6) |
| 11–16 | OpenCL 单设备安全公钥搜索（`quit-count=2`）、JSONL 无私钥、OpenCL 双设备精确 `quit-count=3`、双设备 `9` 后缀校验、`--skip 1` 跳过设备、CPU 多线程多规则搜索 | PASS (6/6) |
| 17–23 | `--recover` 批量复核默认不打印明文私钥、`--export-key` 导出 `0600` 校验私钥、拒绝覆盖已有导出文件、`--key-stdin` 单条精确复核、地址不匹配时立即中止并拒绝导出 | PASS (7/7) |
| 24–27 | `--unsafe-direct-key` 兼容模式复核+脱敏+`0600` 导出、连续运行 `SIGINT` (Ctrl+C) 优雅退出返回码 `0`、`--benchmark` 性能剖析输出、`--auto-tune` 自动寻优搜索 | PASS (4/4) |
| 28–31 | 非法参数拦截：未知标志、`--prefix-count > 10`、负数 `--work`、`--pub-file` 与 `--unsafe-direct-key` 冲突 | PASS (4/4) |

---

## 4. 环境限制与未覆盖项说明

| 项目 | 当前状态 | 说明 |
| --- | --- | --- |
| 物理离散 GPU（NVIDIA CUDA OpenCL / AMD ROCm OpenCL）实机运行 | 云端验证容器与 GitHub Actions `windows-latest` 节点均无物理 GPU，**尚未完成实机测试** | OpenCL 内核已通过 PoCL 5.0 严格 OpenCL 3.0（LLVM/Clang 前端）零警告编译与双设备并发/10 位植入匹配验证；物理显卡验证命令见 [`benchmark_report.md`](benchmark_report.md) |
| Windows x64 MSVC + Qt 6 实机编译、打包与洁净部署 | **已完成验证**（GitHub Actions Run `#53057100242`） | 已在真实 Windows Server x64（MSVC 14.52 + Qt 6.7.3）完成构建、全部测试、`/DELAYLOAD:OpenCL.dll` 校验，以及无 Qt 洁净 Windows 便携版解压直跑与 `Setup.exe` 安装/卸载验证（详见 [`gui_release_report.md`](gui_release_report.md)） |
| macOS Clang 实机编译 | 当前未在 macOS 宿主机运行 | `CMakeLists.txt` 已配置 macOS `Security`（`SecRandomCopyBytes`）与 `OpenCL` Framework 链接，建议在 macOS 目标机执行 `ctest` 复验 |
| 长期（数小时/数天）物理 GPU 稳定性拷机 | 未在本短时任务中运行 | 已通过 RAII 句柄封装、双设备并发启停压测、协作暂停/恢复与 `SIGINT` 优雅退出验证无句柄泄漏，但长时间满载热稳定性需在真实 GPU 宿主机上实测确认 |
