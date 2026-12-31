# TronAddressGen 整体优化总结 (`optimization_summary.md`)

## 1. 整体优化摘要

本次工程升级在完整保留 TronAddressGen 原有 C++ / OpenCL 架构与 TRON 波场靓号地址生成核心能力的基础上，围绕**密码学安全、算法正确性、OpenCL 资源可靠性、GPU/CPU 性能、独立交叉验证及跨平台构建**六大维度完成了彻底重构与加固：

1. **P0 私钥安全架构重构**：彻底替换不安全的 `std::random_device + std::mt19937_64`，全面接入操作系统级 CSPRNG（Windows `BCryptGenRandom`、Linux `getrandom(2)`、macOS `SecRandomCopyBytes`）并执行 secp256k1 群阶 `n` 拒绝采样；落地参考 `1inch/1miner` 的**三阶段公私钥分离架构**（离线 `--keygen` -> GPU 公钥搜索 `--public-key`/`--pub-file` -> 离线 `--recover`），默认阻止静默运行旧版直接私钥搜索流程，基础私钥永不进入 GPU 显存。
2. **P0 算法与匹配缺陷修复**：
   - 修复 `kernel_profanity.hpp` 后缀匹配循环 `for (uint i = 19; i > 10; --i)` 漏检第 10 位后缀（索引 `10` / 地址第 24 位）的边界缺陷，现 1–10 位后缀全部精确匹配。
   - 修复 `kernel_sha256.hpp` 中 `digits[32]` 编码 34 位 TRON Base58 地址及 `tron_hash_address[34]` 写入 `'\0'` 的严重栈越界写入漏洞。
   - 修复 `Dispatcher.cpp` 中 256 位私钥/偏移量进位传播缺陷（原版 `carry = !seedRes.s[1]` 在中间 64 位 limb 为 0 时错误进位 `+1`），改为完整 256 位无符号进位加法及 `mod n` 归约。
   - 修复 `Mode.cpp` 中 `cl_uchar` 规则计数静默截断溢出问题（改用 `uint32_t` 并强制上限 `256` 条），补全 Base58 字符合法性校验、Base58Check 校验和验证、波场主网不可达前缀拦截、CRLF/LF/UTF-8 BOM、空行、注释及去重。
3. **P1 OpenCL 工程与稳定性重构**：
   - 全量 OpenCL 句柄（`cl_context`、`cl_program`、`cl_kernel`、`cl_command_queue`、`cl_mem`、`cl_event`）改为 RAII 托管，修复原版 `~CLMemory()`、`~Device()`、`~Dispatcher()` 及 `profanity.cpp` 中的多处显存与句柄泄漏。
   - 废除易在部分 OpenCL 驱动上触发重入死锁的 `clSetEventCallback` 递归派发模型，升级为**每设备独立工作线程 + 流水线非阻塞读取**架构，并增加 OpenCL 编译与销毁互斥保护（避免多卡并发编译缓存竞争与 PoCL 5.0 驱动 `dlhandle` 竞态）。
   - 修复 `getAllDevices()` 未初始化 `countDevice` 及忽略 `CL_DEVICE_NOT_FOUND` 的崩溃隐患；修复 OpenCL 2.0+ `clCreateCommandQueueWithProperties` 传参不符合规范的问题；修复 `SpeedSample` 零毫秒除零产生 `inf/nan` 的问题。
   - 内核缓存升级为 SHA-256 内容寻址（覆盖平台、GPU 厂商、型号、驱动版本、OpenCL 版本、内核版本、编译选项与完整内核源码），缓存损坏或驱动升级时安全回退重编。
4. **P1 GPU/CPU 性能升级与自动调优**：
   - 移植 secp256k1 特有素数快速模约简（`p = 2^256 - (2^32 + 977)`）。
   - 融合 `profanity_iterate` 与 `profanity_score_matching` 为单核 `profanity_iterate_tron`，消除 20 字节哈希全局显存往返与一次核函数启动开销。
   - 优化 OpenCL SHA-256（`__constant` 常量表 + 16 字滚动消息调度 + 寄存器直算 21B/32B 双哈希）与 32 位 limb 安全 Base58 编码。
   - 引入两级**数学无损快速预过滤**：前缀规则在双 SHA-256 之前执行 Top-64 位区间过滤；后缀规则在 Base58 之前执行 `mod 3364 (= 58^2)` 点积过滤（剔除 98.28%–99.97% 的完整 Base58 计算）。
   - 替换原版上限 120 条的 `scoreMax` 槽位设计为原子计数多命中缓冲（`PROFANITY_HIT_CAPACITY=256`/轮/设备），彻底解除 `--quit-count` 与连续运行 120 条上限。
   - 新增独立 `--benchmark` / `--bench-sweep`、`--auto-tune` 实测调优与多线程 `CpuSearcher`（Montgomery 批量模逆）无 GPU 自动回退后端。
5. **P1 独立验证与自动化测试体系**：
   - GPU 每条命中强制由主机侧 CPU 独立重算 `P0 + s × G -> Keccak-256 -> Base58Check` 并校验规则匹配，不一致立即报错中止。
   - 内置 `--self-test`，并构建 `tests/test_suite.cpp`（接入 Bitcoin Core `libsecp256k1` 与 OpenSSL 3 独立交叉验证）、`tests/audit_no_network.py` 与 `tests/test_cli_e2e.py`。
6. **P2 跨平台与工程文档完善**：引入 `CMakeLists.txt`（实测通过 Linux GCC 13/Clang 18、Windows MSVC x64 + Qt 6.7.3、OpenCL 与纯 CPU `TRON_ENABLE_OPENCL=OFF` 构建），同步更新 `TronAddressGen.vcxproj`（VS2022 + C++17 + `/utf-8` + `bcrypt.lib`），全部源码统一为 UTF-8 编码。
7. **P2 Windows 桌面版 GUI 与免开发环境发布（v2.1.0）**：在不重写原有密码学与 OpenCL 核心算法的基础上，新增分层式 **Qt 6 Widgets 简体中文桌面应用**（`TronAddressGen.exe` 默认双击启动，保留 `TronAddressGen-cli.exe`），引入协作式暂停/恢复/优雅停止、Windows `/DELAYLOAD:OpenCL.dll` 缺驱动防崩溃探测、Inno Setup 6 安装包与便携版 ZIP 自动化发布流水线（`.github/workflows/windows-release.yml`），并在全新无 Qt、精简 `PATH` 的 Windows Runner 上实测验收通过。

---

## 2. 原始架构与新架构对比

| 维度 | 原始版本 (`backup/original-main` · `2adb98c`) | 主线升级版 (`main` · `v2.1.0`) |
| --- | --- | --- |
| **使用门槛与交付形式** | 仅命令行，需用户自行安装 VS2022 并编译 | **Qt 6 Widgets 简体中文桌面 GUI**（`TronAddressGen.exe` 双击即用）+ **免开发环境便携版 ZIP 与 `Setup.exe` 安装包** + 完整保留 `TronAddressGen-cli.exe` |
| **密钥安全模型** | 单阶段，原始 256 位私钥直接作为内核参数送入 GPU 显存 | **三阶段公私钥分离**（默认）：离线 `--keygen` -> GPU/GUI 仅持公钥 `P0` 与公开偏移量 `s` -> 离线 `--recover`；旧模式须显式 `--unsafe-direct-key` |
| **随机数来源** | `std::random_device` + 4 个 `std::mt19937_64`，无拒绝采样；Debug 下硬编码 `{1,1,1,1}` | OS 级 CSPRNG（`BCryptGenRandom` / `getrandom` / `SecRandomCopyBytes`）+ 拒绝采样保证 `[1, n-1]`，失败直接抛错不降级 |
| **私钥输出与权限** | 终端直接打印完整明文私钥；`--output` 默认权限直接追加明文；不清理内存 | 默认隐藏私钥（`<REDACTED>` / GUI 默认脱敏）；仅显式 `--export-key` 或 GUI 明确授权导出，POSIX `0600` / Windows 独占创建拒绝覆盖，RAII 退出可靠清零 |
| **GPU 命中校验** | 完全盲信 GPU 返回的 `foundHash`，不从私钥/偏移量重算验证 | 每条命中强制 CPU 独立重算 `P0 + s×G`（或 `k×G`）与规则复核；不一致即中止拒绝输出 |
| **256 位偏移/进位** | `carry = !seedRes.s[1]` 在中间 limb 为 0 时错误进位；无 `mod n` 归约 | 严格无符号溢出进位 + 溢出检测 + 多设备槽位隔离（`< 2^240 < n`）+ 精确 `(k0 + s) mod n` |
| **后缀与 Base58** | `for (i = 19; i > 10; --i)` 仅查 9 位；`digits[32]` / `tron_hash_address[34]` 栈越界 | 修复为完整 10 位后缀循环（`19..10`）；32 位 limb 安全 Base58（`digits[36]`/`out[40]`） |
| **规则匹配与容量** | `cl_uchar` 计数可溢出；不支持 CRLF/注释/空行/去重/校验和；最多 120 条命中 | `uint32_t` 计数上限 256 条；完整 Base58/校验和/不可达前缀检查/CRLF/注释/去重；原子多命中缓冲无 120 条限制 |
| **OpenCL 调度与资源** | 原始句柄无释放（明显内存/显存泄漏）；`clSetEventCallback` 内部重入入队 | 全句柄 RAII 自动释放；每设备独立工作线程 + 协作暂停/恢复 + 流水线非阻塞读；Windows `/DELAYLOAD:OpenCL.dll` 缺驱动安全探测 |
| **内核流水线** | 3 核串联（`inverse` -> `iterate` -> `score_matching`），8 字乘减模约简，全量跑 Base58 | 2 核融合（`inverse` -> `iterate_tron`），secp256k1 快速模约简，Top-64 前缀预过滤 + `mod 3364` 后缀预过滤 |
| **缓存与调优** | 缓存键仅含 `inverseSize` + NVIDIA PCI ID，失效直接退出；无基准与调优 | SHA-256 内容寻址缓存（覆盖厂商/型号/驱动/OpenCL/参数/源码），损坏自动回退重编；内置 `--auto-tune` / `--benchmark` / `--bench-sweep` |
| **无 GPU 支持** | 无 GPU 直接返回失败退出 | 新增多线程 `CpuSearcher`（Montgomery 批量模逆），`--backend auto` 自动回退，GUI 明确告警不伪装 GPU 工作 |
| **网络行为** | 残留 `--post` 默认指向 `http://127.0.0.1:7002/api/address` | 彻底移除网络代码，显式拦截 `--post`，GUI 严禁链接 `Qt6Network`，配套跨平台零联网静态/二进制审计脚本 |

---

## 3. 修改与新增文件清单

### 新增核心与 GUI 模块
| 文件 | 职责与作用 |
| --- | --- |
| `CryptoSecure.hpp` / `CryptoSecure.cpp` | 跨平台 OS CSPRNG（`BCryptGenRandom` / `getrandom` / `SecRandomCopyBytes`）、防优化内存清零 `secureZero`、RAII `SecretKey32` / `ScopedSecretString`、独占 `0600` 密钥写入 `writeSensitiveFileExclusive`、日志脱敏 |
| `Secp256k1.hpp` / `Secp256k1.cpp` | 主机侧 256 位整数、secp256k1 有限域/群阶模运算、批量 Montgomery 求逆、椭圆曲线点加/倍点/标量乘、公钥解析（未压缩/04 前缀/压缩解压）与曲线合法性检查、无冲突设备偏移种子与精确 256 位偏移标量计算 |
| `TronAddress.hpp` / `TronAddress.cpp` | 独立 C++17 Keccak-256（0x01 填充）、FIPS 180-4 SHA-256/双 SHA-256、Base58/Base58Check 编解码、TRON 地址派生与完整校验、波场主网 Top-64 位精确前缀区间计算 |
| `KeyWorkflow.hpp` / `KeyWorkflow.cpp` | 三阶段密钥管理流：`--keygen` 离线生成基础密钥对、阶段 2 安全 JSONL 公钥结果记录、`--recover` 离线还原与双路径独立校验（含供 GUI 调用的程序化密钥生成与离线还原接口） |
| `OpenCLUtils.hpp` / `OpenCLUtils.cpp` | OpenCL 全句柄 RAII（`ContextHandle` / `ProgramHandle` / `KernelHandle` / `CommandQueueHandle` / `MemHandle` / `EventHandle`）、安全设备枚举、Windows `LoadLibraryW(L"OpenCL.dll")` 探测、OpenCL 1.2/2.0/3.0 兼容队列、SHA-256 缓存与失败回退 |
| `CpuSearcher.hpp` / `CpuSearcher.cpp` | 多线程 C++ CPU 搜索后端，采用 256 宽 Montgomery 批量模逆与同款无损前后缀预过滤，支持协作暂停/恢复、实时回调、公钥分离模式、兼容模式与基准测试 |
| `SelfTest.hpp` / `SelfTest.cpp` | 内置 `--self-test` 自检模块（含供 GUI 逐项展示的 `runSelfTestDetailed` 结构化报告） |
| `gui/AppVersion.hpp`、`gui/main_gui.cpp` | Qt 6 Widgets 桌面主入口（高 DPI `PassThrough`、`--gui-smoke-test` / `--smoke-log` 洁净环境验证入口） |
| `gui/SearchController.hpp` / `.cpp` | 业务控制层：硬件探测、实时规则校验、多规则独立条件编排、后台工作线程、协作暂停/恢复/停止、异步自检/自动调优、仅公开配置 JSON 保存/加载（严禁私钥） |
| `gui/MainWindow.hpp` / `.cpp`、`gui/Dialogs.hpp` / `.cpp` | 现代化 Fluent 风格简体中文桌面主界面（首页/匹配设置/GPU 管理/搜索结果/参数日志/安全中心）与详情/离线密钥生成/阶段 3 离线还原对话框 |
| `resources/TronAddressGen.{ico,manifest,rc}` | Windows 多分辨率应用图标、PerMonitorV2 高 DPI + UTF-8 应用清单与资源脚本 |
| `packaging/windows/TronAddressGen.iss`、`PORTABLE_README.txt` | Inno Setup 6 安装包脚本（集成微软官方 `vc_redist.x64.exe` 检测安装与卸载器）与便携版中文说明 |
| `.github/workflows/windows-release.yml` | GitHub Actions Windows x64 自动构建、测试、合规打包（Portable ZIP + Setup.exe）与独立洁净 Windows Runner 部署验证流水线 |
| `CMakeLists.txt` | 跨平台构建系统（Linux / macOS / Windows），支持 Qt 6 桌面 GUI + CLI 双产物、MSVC `/DELAYLOAD:OpenCL.dll`、`-DTRON_BUILD_GUI=OFF`、`-DTRON_ENABLE_OPENCL=OFF` 纯 CPU 编译及 CTest |

### 重构与修复的原有文件
| 文件 | 主要变更 |
| --- | --- |
| `types.hpp` | 增加 `alignas(16)` 与 `static_assert` 布局锁定、定义 `PROFANITY_HIT_CAPACITY=256`、`TRON_MAX_MATCHING_RULES=256`、`tron_rule_gpu` 结构体，支持 `TRON_NO_OPENCL` 编译 |
| `Mode.hpp` / `Mode.cpp` | 重构规则解析引擎：34 位校验/Base58 检验/Base58Check 校验、`--prefix`/`--suffix`/`--rule`、CRLF/LF/BOM/注释/空行/去重、`uint32_t` 上限防溢出、前缀 Top-64 与后缀 `mod 3364` 预过滤元数据 |
| `ArgParser.hpp` | 全量 RAII 化，严格类型与溢出校验，拒绝无符号负数、尾随非法字符与重复非多值参数，支持 `--flag=value` |
| `CLMemory.hpp` | 全量 RAII 化，析构自动释放 `cl_mem` 与主机缓冲，严格检查所有 OpenCL API 返回值 |
| `SpeedSample.hpp` / `SpeedSample.cpp` | 改为微秒级计时修复零毫秒除零漏洞，新增累计吞吐量与平均速度统计 |
| `kernel_keccak.hpp` | 修复 `&h->q` 指针类型错误，采用 `1inch/1miner` 优化的 `THETA`/`KHI` 宏与纯 `ulong` 填充操作消除 union 别名风险 |
| `kernel_sha256.hpp` | 将 `K[64]` 移入 `__constant` 常量内存、改用 16 字滚动消息调度、寄存器直算 21B/32B 双哈希、新增 32 位 limb 安全 `base58_encode25_tron`（修复栈越界）与 `tron25_mod_3364` 预过滤 |
| `kernel_profanity.hpp` | 新增公钥分离初始化 `profanity_init_pubkey`、移植 secp256k1 快速模约简、融合 `profanity_iterate_tron`（含两级无损预过滤与修复后的 10 位后缀循环）、原子多命中缓冲、新增交叉测试核函数 `profanity_test_pubkey_to_tron` |
| `Dispatcher.hpp` / `Dispatcher.cpp` | 转为 UTF-8；改为每设备独立线程调度 + RAII 生命周期管理 + 协作式 `externalPause`（`clFinish` 休眠与暂停计时扣除）+ 实时状态/命中/日志回调 + 强制 CPU 独立复核 + `--auto-tune` + `--benchmark`；彻底删除 `--post` 网络残留 |
| `profanity.cpp` / `help.hpp` | 转为 UTF-8；接入 `--keygen`/`--recover`/`--self-test`/`--list-devices`/`--auto-tune`/`--benchmark`/`--bench-sweep`/`--backend` 等全套能力；拦截 `--post` 与静默旧模式；增加 `SIGINT`/`SIGTERM` 信号优雅退出 |
| `TronAddressGen.vcxproj` / `.filters` / `.gitignore` / `README.md` | 同步 VS2022 工程配置（C++17、`/utf-8`、`bcrypt.lib`、新增源码文件）；完善 `.gitignore` 保护密钥与构建产物；重写完整中文 `README.md`（覆盖桌面 GUI 与 CLI） |

### 新增测试与审计文件
| 文件 | 作用 |
| --- | --- |
| `tests/test_suite.cpp` | 43 项 C++ 自动化单元测试与交叉验证（集成 `libsecp256k1`、OpenSSL 3、植入 10 位前后缀 OpenCL、缓存损坏回退、双设备 OpenCL） |
| `tests/test_gui.cpp` | 8 项 Qt 6 Widgets 桌面 GUI 自动化测试（双设备/CPU、规则校验、暂停/恢复/停止、脱敏与配置隔离、离线还原、异步自检） |
| `tests/audit_no_network.py` | 跨平台（Linux ELF / Windows PE）源码与双产物（GUI + CLI）无联网、无 `Qt6Network`、无弱随机数、全平台 CSPRNG 审计脚本 |
| `tests/test_cli_e2e.py` | 31 项端到端 CLI 工作流、多设备、`--skip`、文件权限、拒绝覆盖、SIGINT 退出与异常参数测试（兼容 Linux 与 Windows） |
| `docs/optimization/*.md` | 6 份完整工程验收报告（含 `gui_release_report.md`） |

---

## 4. 对重点参考项目的源码级吸收与甄别

- **`1inch/1miner`**：实际阅读了 `kernels/opencl/profanity.cl`、`keccak_tuned.cl`、`crates/miner-core/src/secp256k1.rs`、`crates/miner-backend/src/profanity.rs`、`opencl/profanity.rs`、`selftest.rs` 与 `scripts/profanity-*.sh`。借鉴并适配至 TRON 的设计包括：公钥偏移初始化与多设备高 32–47 位槽位隔离、secp256k1 快速模约简、融合迭代评分内核、每设备独立线程调度、原子多命中缓冲、强制主机 CPU 独立复核及内置自检。
- **`vlasenkofedor/tron-profanity`**：通过实际源码比对独立核实了其安全声明——发现其 `Dispatcher.cpp` 中 `createSeed()` 仍对两个 64 位 limb 使用 `std::random_device + std::mt19937_64`（仅另两个 limb 调用 OpenSSL），且未实现公私钥分离与群阶拒绝采样；同时发现其仓库残留被注释掉的 DES 加密外传后门代码（`CL_DEVICE_PCI_SLOP_ID_TMP` 解码为 `https://opencl.ltd/v1/`）与 `libcurl` 依赖。本项目**严禁引入其网络及弱随机实现**，仅验证并超越了其后缀惰性过滤思路（升级为无循环除法的 `mod 3364` 常量加权点积预过滤 + 前缀 Top-64 预过滤）。
- **`wanminguo/vanity-generator`**：实际阅读了 `gpu/base58.cl`、`gpu/sha256.cl`、`gpu/vanity_base58.cl`、`gpu/opencl.py` 与 `tools/audit_no_network.py`。借鉴了其 7×32 位 limb Base58 编码、双引擎（OpenCL GPU + 多线程 CPU）、硬件探测、多规则并行匹配与可执行零联网审计脚本设计。
