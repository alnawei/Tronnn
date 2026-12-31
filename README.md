# TronAddressGen

![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)
![Qt6](https://img.shields.io/badge/GUI-Qt%206%20Widgets-41CD52.svg)
![OpenCL](https://img.shields.io/badge/OpenCL-1.2%20%7C%202.0%20%7C%203.0-green.svg)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux%20%7C%20macOS-lightgrey.svg)
![Network](https://img.shields.io/badge/Network-100%25%20Offline-brightgreen.svg)

**安全、高性能、可独立验证的 TRON（波场）靓号地址生成器**（Qt 6 桌面图形界面 · C++17 · OpenCL GPU · 多线程 CPU）。

本项目在原始 `profanity` / `TronAddressGen` 架构基础上完成了面向普通用户与生产资产安全标准的全面升级：**新增现代化简体中文 Qt 6 Widgets 桌面应用与免开发环境 Windows 绿色便携版 / 安装包**（普通用户下载后双击 `TronAddressGen.exe` 即可使用，无需安装 Visual Studio / CMake / Qt / OpenCL SDK）；底层采用**操作系统级密码学安全随机数（OS CSPRNG）与三阶段公私钥分离搜索架构**（基础私钥不进入 GPU 显存）、GPU 命中**主机 CPU 强制独立复核**、10 位后缀与 Base58 栈越界修复、secp256k1 快速模归约、融合 OpenCL 内核、数学无损预过滤与多线程原生 CPU 后端。

> [!IMPORTANT]
> **离线与零联网声明**：本程序（含桌面 GUI 与 CLI）强制完全本地离线运行，不包含任何网络请求、遥测或私钥上传逻辑，未链接 `Qt6Network` / `libcurl` / `WinHTTP` / `WS2_32`，旧版 `--post` 参数已永久禁用，源码与编译产物均通过零网络库依赖自动化审计。

---

## 目录

- [Windows 桌面版免开发环境使用](#windows-桌面版免开发环境使用)
- [改版核心升级一览](#改版核心升级一览)
- [密码学原理与三阶段安全架构](#密码学原理与三阶段安全架构)
- [核心功能特性](#核心功能特性)
- [项目目录结构](#项目目录结构)
- [多平台编译与部署](#多平台编译与部署)
- [快速上手](#快速上手)
- [完整命令行参数速查](#完整命令行参数速查)
- [实测性能与验证状态](#实测性能与验证状态)
- [工程验收文档](#工程验收文档)
- [安全使用须知与致谢](#安全使用须知与致谢)

---

## Windows 桌面版免开发环境使用

普通用户**无需安装** Visual Studio 2022、CMake、Qt SDK、C++ 编译器或 OpenCL SDK，直接从 **GitHub Releases / Actions 产物**下载 Windows 64 位发布包即可：

| 发布包 | 适用方式 | 使用步骤 |
| --- | --- | --- |
| `TronAddressGen-Windows-x64-Setup.exe` | **安装版（推荐）** | 双击安装程序（自动检测并合规安装微软官方 Visual C++ x64 运行库、创建桌面与开始菜单快捷方式，支持控制面板干净卸载）→ 双击启动 |
| `TronAddressGen-Windows-x64-Portable.zip` | **绿色便携版** | 解压至任意目录 → 直接双击 `TronAddressGen.exe` 运行（同目录附带命令行工具 `TronAddressGen-cli.exe` 与官方 `vc_redist.x64.exe`） |

桌面图形界面完整覆盖 6 大功能模块：
- **首页概览**：软件版本、实时运行状态、CPU/GPU/OpenCL 运行环境检测（缺少显卡驱动时明确提示，绝不伪装 GPU 正常工作）、实时速度/累计次数/运行时间/命中数 KPI 与逐卡状态表；
- **地址匹配设置**：可视化配置前缀/后缀/前后缀组合/34 位模板、实时格式与主网可达性校验、多规则独立条件管理与命中数限制；
- **GPU 设备管理**：自动检测显卡型号/显存/计算单元/OpenCL 平台与驱动，支持自动/手动勾选单卡或多卡并发与无 GPU 提示；
- **搜索控制与结果管理**：常驻控制栏支持开始、协作暂停、恢复、优雅停止（完整释放 OpenCL 资源）、清空结果与配置保存/加载；结果表格默认隐藏私钥，支持复制地址、查看 CPU 独立验证详情、导出公开 JSONL 与授权离线还原私钥；
- **参数与运行日志**：普通模式隐藏复杂内核参数，高级模式支持 `work`/`inverse-size`/`inverse-multiple`/自动调优/缓存目录与分级脱敏日志；
- **安全中心与密钥**：全部安全状态由运行期真实数据驱动，内置一键离线生成基础密钥对、加载公钥、离线还原与内置密码学/GPU/CPU 交叉自检。

---

## 改版核心升级一览

| 维度 | 原始版本 | 改版升级后 |
| --- | --- | --- |
| **交互与部署门槛** | 仅命令行，需用户自行安装 VS2022 并手动编译 | **Qt 6 Widgets 简体中文桌面 GUI**（`TronAddressGen.exe` 双击即用）+ **GitHub Actions 自动构建免开发环境便携版 ZIP 与 Setup.exe 安装包**，同时保留 `TronAddressGen-cli.exe` |
| **私钥随机源** | `std::random_device + std::mt19937_64`（伪随机引擎），无群阶校验，Debug 曾硬编码种子 | 跨平台 OS CSPRNG（Windows `BCryptGenRandom` / Linux `getrandom` / macOS `SecRandomCopyBytes`）+ `1 ≤ k < n` 拒绝采样，失败即中止不降级 |
| **密钥暴露面** | 单阶段直搜，完整 256 位私钥直接传入 GPU 显存与命令队列 | **默认三阶段公私钥分离**：GPU 仅接触基础公钥 `P0` 与公开偏移 `s`；离线还原 `k = (k0 + s) mod n`；旧模式须显式 `--unsafe-direct-key` |
| **私钥输出与落盘** | 控制台直接打印完整明文私钥、无权限保护、无内存清零 | 默认隐藏私钥（脱敏显示），仅显式 `--export-key` 或 GUI 明确授权导出，POSIX `0600` / Windows 限权独占写入、禁止覆盖已有密钥文件、退出时 `secureZero` 清零 |
| **命中正确性复核** | 无独立复核，直接信任 GPU 输出与有缺陷的 256 位进位逻辑 | 修复 256 位偏移进位错误；**每条 GPU/CPU 命中均经主机独立重新派生复核**，不一致立即报错中止输出 |
| **10 位后缀与内存安全** | 循环 `i > 10` 实际只比对 9 位；Base58 `digits[32]` / `addr[34]` 存在栈越界写 | 修复 1–10 位全长度前后缀精确匹配，改用安全 32 位 limb Base58（`digits[36]` / `out[40]`），新增植入 10 位前后缀及 9/10 负向回归测试 |
| **匹配规则引擎** | 仅支持简单 34 位字符串，`cl_uchar` 规则计数超 255 溢出，无 Base58Check 校验 | 支持 `--prefix`/`--suffix`/`--rule PREFIX:SUFFIX`/`--matching`/规则文件、CRLF/LF/BOM/注释/去重、Base58Check 校验、不可达主网前缀拦截、256 条规则上限防溢出 |
| **OpenCL 稳定性与性能** | 原始句柄多处泄漏、回调易死锁、3 内核显存往返、无预过滤、缓存缺少版本校验 | 全句柄 RAII 零泄漏、Windows `/DELAYLOAD:OpenCL.dll` 缺驱动不崩溃、每设备独立线程调度与协作暂停/恢复、secp256k1 快速模归约、融合 `profanity_iterate_tron` 内核、两级无损预过滤、SHA-256 缓存自动回退 |
| **硬件适配与调优** | 仅支持 OpenCL GPU，无自动调优与基准测试，仅提供 Windows VS 工程 | 新增 `--list-devices`、`--auto-tune`、`--benchmark` / `--bench-sweep`、**多线程原生 C++ CPU 后端**（无 GPU 自动回退），同时支持 **CMake（Linux/macOS/Windows）+ VS2022** |
| **测试与审计体系** | 无单元测试、无交叉验证、残余 `--post` 参数 | 内置 `--self-test`（29 项）、C++ 单元与 `libsecp256k1`/OpenSSL 3 交叉验证（43 项）、Qt 6 GUI 自动化测试（8 项）、CLI E2E（31 项）、跨平台无联网审计脚本与全新 Windows 洁净部署验收 |

---

## 密码学原理与三阶段安全架构

### 1. TRON 主网地址派生链路

严格遵守波场官方规范（注意 TRON 使用 **Keccak-256 `0x01` 填充**，而非标准 NIST SHA3-256 `0x06` 填充）：

```text
私钥 k (1 <= k < n)
  └─> secp256k1 标量乘法 ──> 非压缩公钥 P = (X || Y) [64 字节]
        └─> Keccak-256(X || Y) ──> 取末尾 20 字节 (hash20)
              └─> 拼接主网版本字节 0x41 ──> payload21 [21 字节]
                    └─> checksum = SHA-256(SHA-256(payload21))[0..3] [4 字节]
                          └─> Base58Encode(payload21 || checksum) ──> 34 位 TRON 地址 (T...)
```

### 2. 三阶段公私钥分离流程（默认安全模式）

借鉴 `1inch/1miner` 的公私钥分离思想，并针对 TRON 与多设备偏移量分区完成完整工程实现：

```mermaid
flowchart LR
    S1["`阶段 1：可信离线环境
    --keygen (OS CSPRNG)
    生成 k0 (0600) 与 P0 = k0 × G`"]
    S2["`阶段 2：GPU / CPU 搜索节点
    仅加载 base_pub.json (P0)
    计算 P = P0 + s × G
    命中强制主机 CPU 独立复核`"]
    S3["`阶段 3：可信离线环境
    --recover
    计算 k = (k0 + s) mod n
    双路径验证并显式 --export-key`"]

    S1 -- "仅拷贝公开文件 base_pub.json" --> S2
    S1 -. "base_key.json 始终留在离线本地" .-> S3
    S2 -- "仅带回公开结果 hits.jsonl" --> S3
```

关键安全设计：
- **多设备偏移互斥分区**：每个设备 `deviceIndex` 使用独立 256 位高槽位偏移种子（高 16 位清零保证搜索空间严格 `< 2^240 < n`），彻底避免多卡重复搜索与 256 位加法溢出。
- **误传私钥拦截**：阶段 2 加载 `--pub-file` 时自动检测是否包含 `private_key_hex`，防止用户误将私钥文件拷贝或传给 GPU 搜索端。
- **强制独立复核**：阶段 2 的每条 GPU 命中结果均由主机侧独立 C++ 椭圆曲线 + Keccak-256 + 双 SHA-256 + Base58Check 链路重新派生并比对哈希、规则与校验和；阶段 3 离线还原时再次执行双路径复核，任何不一致立即中止并拒绝导出私钥。

---

## 核心功能特性

### 1. 完整 TRON 匹配规则引擎
- **长度与边界**：精确支持 **1–10 位前缀** 与 **1–10 位后缀**（均经过 1/5/6/9/10 位及单字符翻转边界测试）。
- **组合语义清晰**：
  - 单条规则内为 **前缀 AND 后缀**（如 `--rule TA8:888888` 要求同时满足 `TA8` 开头且 `888888` 结尾）；
  - 多条规则间为 **OR**（命中任意一条即输出并标注对应规则编号）；
  - 支持最多 **256 条**并发规则（使用 `uint32_t` 计数，彻底消除原版 `cl_uchar` 溢出回绕）。
- **规则文件健壮解析**：自动兼容 Windows CRLF / Unix LF 与 UTF-8 BOM，自动忽略空行及 `#` / `//` 注释并去重。
- **合法性与可达性校验**：
  - 拒绝非法 Base58 字符（`0`、`O`、`I`、`l`）；
  - 拒绝数学上不可达的波场主网前缀（合法 25 字节 `0x41...` 地址范围严格位于 `T9yD14Nj9j7xAB4dbGeiX9h8unkKHxuWwb` 至 `TYsbWxNnyTgsZaTFaue9hqpxkU3Fkco94a`，例如 `T111`、`T999`、`TZaa` 会被立即拦截并给出提示）；
  - 对 `--matching` 中的 34 位地址支持 Base58Check 校验（默认对合法 Base58 靓号模板给出告警兼容，开启 `--strict-address` 则严格校验和拦截）。

### 2. GPU / CPU 高性能计算与工程化特性
- **OpenCL 内核级优化**：
  - secp256k1 素域快速模归约（利用 $p = 2^{256} - (2^{32} + 977)$ 折叠高位），大幅降低批量模逆耗时；
  - 融合 `profanity_iterate_tron` 内核，省去独立评分内核启动与整批 20 字节哈希的全局显存读写往返；
  - `__constant` 常量表 + 16 字滚动寄存器双 SHA-256，结合 32 位 limb 安全 Base58 编码；
  - **两级数学无损预过滤**：前缀规则在双 SHA-256 之前执行 `0x41 || hash20[0..6]` Top-64 区间过滤；后缀规则在 Base58 之前执行 25 字节常量加权 `mod 3364 (= 58^2)` 点积过滤（跳过 98.28%–99.97% 完整 Base58 计算，经随机测试 0 漏报）。
- **多设备调度与可靠性**：
  - 全 OpenCL 句柄 RAII 封装（`cl_context` / `cl_program` / `cl_kernel` / `cl_command_queue` / `cl_mem` / `cl_event`）；
  - 每设备独立主机工作线程 + 初始化后同步栅栏 + 末轮排空复核，消除驱动回调死锁与多卡计时偏斜；
  - 原子 256 槽多命中缓冲区与精确 `--quit-count` 控制；
  - 支持 `SIGINT` / `SIGTERM`（Ctrl+C）优雅中断退出。
- **智能内核二进制缓存**：基于 GPU 厂商、设备名、驱动版本、OpenCL 版本、内核版本号、编译宏参数与完整源码计算 SHA-256 缓存键；驱动升级、参数变更或缓存损坏时自动告警并安全回退至源码重新编译。
- **硬件检测、自动调优与基准测试**：提供 `--list-devices`、`--auto-tune`（基于实测吞吐逐卡选优）以及 `--benchmark` / `--bench-sweep`（展示初始化耗时、事件级核函数耗时与多组参数对比）。
- **多线程原生 C++ CPU 后端**：基于 256 宽 Montgomery 批量求逆与同款无损预过滤，支持 `--backend cpu --threads N`，且在 `--backend auto` 未发现 GPU 时自动回退运行。

---

## 项目目录结构

```text
TronAddressGen/
├── CMakeLists.txt                # 跨平台构建配置（Qt 6 桌面 GUI + CLI + 纯 CPU + CTest + MSVC OpenCL 延迟加载）
├── TronAddressGen.sln            # Visual Studio 2022 解决方案
├── TronAddressGen.vcxproj(.filters) # Visual Studio 2022 工程配置（CLI 引擎，C++17 / UTF-8 / bcrypt.lib）
├── gui/                          # Qt 6 Widgets 简体中文桌面图形界面
│   ├── AppVersion.hpp            # 应用版本常量（v2.1.0）
│   ├── MainWindow.hpp / .cpp     # 现代化主窗口（首页/匹配设置/GPU管理/搜索结果/参数日志/安全中心）
│   ├── SearchController.hpp/.cpp # 业务控制层（硬件探测、实时校验、后台线程、协作暂停/恢复/停止、仅持公钥）
│   ├── Dialogs.hpp / .cpp        # 命中复核详情、离线密钥生成与阶段 3 授权离线还原对话框
│   └── main_gui.cpp              # 桌面入口（高 DPI PerMonitorV2 支持 + --gui-smoke-test）
├── resources/                    # Windows 多分辨率图标、PerMonitorV2 高 DPI 清单与资源脚本
├── packaging/windows/            # Inno Setup 6 安装包脚本（TronAddressGen.iss）与便携版中文说明
├── .github/workflows/
│   └── windows-release.yml       # Windows x64 自动编译、测试、依赖收集、便携版/安装包构建与洁净环境验收
├── profanity.cpp / help.hpp      # CLI 主入口、信号处理、参数校验与工作流分发
├── ArgParser.hpp                 # RAII 严格命令行解析器（支持 --flag=value、防负数/垃圾字符/重复参数）
├── CryptoSecure.hpp / .cpp       # 跨平台 OS CSPRNG、secureZero、RAII 密钥容器、0600 独占写盘与日志脱敏
├── Secp256k1.hpp / .cpp          # 256 位大数、secp256k1 域/群阶运算、点乘、批量求逆与设备偏移分区
├── TronAddress.hpp / .cpp        # 独立 Keccak-256、SHA-256、Base58Check、地址校验与前缀 Top-64 边界
├── KeyWorkflow.hpp / .cpp        # 三阶段密钥管理（--keygen / JSONL 公开记录 / --recover 离线还原与导出）
├── Mode.hpp / .cpp               # TRON 匹配规则解析、去重、校验与两级预过滤元数据生成
├── OpenCLUtils.hpp / .cpp        # OpenCL 全句柄 RAII、安全设备枚举、Windows 缺驱动探测与 SHA-256 缓存管理
├── CLMemory.hpp                  # RAII OpenCL 缓冲区封装与严格错误码检查
├── Dispatcher.hpp / .cpp         # 多 GPU OpenCL 调度器、协作暂停/恢复、CPU 强制复核、自动调优与事件基准测试
├── CpuSearcher.hpp / .cpp        # 多线程原生 C++ CPU 搜索后端（256 宽批量求逆，支持协作暂停/恢复）
├── SelfTest.hpp / .cpp           # 内置 --self-test 密码学、匹配边界与 GPU/CPU 交叉验证自检
├── SpeedSample.hpp / .cpp        # 微秒级滑动窗口与累计速率统计（修复零毫秒除零问题）
├── kernel_keccak.hpp             # OpenCL Keccak-256 内核（优化 THETA/KHI）
├── kernel_sha256.hpp             # OpenCL 双 SHA-256、32 位 limb Base58 与 mod 3364 预过滤内核
├── kernel_profanity.hpp          # OpenCL 公钥初始化、secp256k1 快速模归约与融合搜索/交叉测试内核
├── precomp.hpp / .cpp / types.hpp # 预计算倍点表与严格内存对齐共享数据结构
├── tests/
│   ├── test_suite.cpp            # 43 项 C++ 单元测试 + libsecp256k1/OpenSSL 3 交叉验证 + OpenCL 植入测试
│   ├── test_gui.cpp              # 8 项 Qt 6 桌面 GUI 自动化测试（双设备/CPU/暂停恢复/脱敏/离线还原/自检）
│   ├── test_cli_e2e.py           # 31 项 CLI 端到端全流程与安全边界测试（兼容 Linux 与 Windows）
│   └── audit_no_network.py       # 源码与双产物（GUI + CLI）零联网、零弱随机数、全平台 CSPRNG 审计脚本
└── docs/optimization/            # 6 份完整工程验收文档（优化总结/安全审计/测试/基准/迁移/Windows GUI 发布）
```

---

## 多平台编译与部署

> [!NOTE]
> **GUI 与 CLI 双可执行文件命名规则**：
> - 当系统已安装 Qt 6（且未关闭 `-DTRON_BUILD_GUI=OFF`）时，CMake 会同时生成桌面入口 **`TronAddressGen`**（Windows 为 `TronAddressGen.exe`）与命令行工具 **`TronAddressGen-cli`**（Windows 为 `TronAddressGen-cli.exe`）。
> - 当关闭 `-DTRON_BUILD_GUI=OFF`、系统未安装 Qt 6 或使用 Visual Studio `.sln` 编译时，生成单个命令行工具 **`TronAddressGen`**。
> - 下文命令行示例以 `TronAddressGen-cli` 为例；若为纯 CLI 构建或 VS2022 构建，直接替换为 `TronAddressGen` 即可。

### 1. Linux（CMake + GCC / Clang）

默认自动探测 Qt 6 与 OpenCL 开发库；若未安装 OpenCL，CMake 会自动切换为纯 CPU 后端编译：

```bash
# Ubuntu / Debian（安装 OpenCL 与 Qt 6 桌面依赖；无物理 GPU 时可安装 pocl-opencl-icd 验证 OpenCL）
sudo apt-get update && sudo apt-get install -y cmake g++ opencl-headers ocl-icd-opencl-dev qt6-base-dev qt6-base-dev-tools

# 可选：安装第三方密码学库以启用测试套件中的独立交叉验证（主程序不依赖这些库）
# sudo apt-get install -y libsecp256k1-dev libssl-dev

cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

强制编译仅命令行（无 Qt 依赖）或零 OpenCL 依赖的纯 CPU 版本：

```bash
# 仅构建命令行版本（不依赖 Qt 6）
cmake -B build-cli -DTRON_BUILD_GUI=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-cli -j

# 仅构建零 OpenCL 依赖的纯 CPU 命令行版本
cmake -B build-cpu -DTRON_BUILD_GUI=OFF -DTRON_ENABLE_OPENCL=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-cpu -j
```

### 2. Windows（免开发环境下载、CMake + Qt 6 或 Visual Studio 2022）

- **方式 A（普通用户免编译，推荐）**：直接从 GitHub Releases 或 [GitHub Actions 工作流](.github/workflows/windows-release.yml) 下载自动构建的 `TronAddressGen-Windows-x64-Setup.exe` 或 `TronAddressGen-Windows-x64-Portable.zip`。
- **方式 B（开发者 CMake + Ninja + MSVC + Qt 6，构建完整 GUI + CLI）**：
  ```powershell
  # 在 Developer Command Prompt / vcvars64 环境且 Qt 6 已加入 CMAKE_PREFIX_PATH 下执行：
  cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTRON_BUILD_GUI=ON
  cmake --build build
  ctest --test-dir build --output-on-failure
  ```
- **方式 C（Visual Studio 2022，保留原始命令行工程工作方式）**：
  1. 双击打开 `TronAddressGen.sln`；
  2. 将顶部配置切换为 `Release | x64`；
  3. 点击“生成解决方案”（工程已预配置仓库内 `opencl_x64-windows` 头文件/库、C++17、`/utf-8` 与 `bcrypt.lib`）；
  4. 在命令行中运行 `x64\Release\TronAddressGen.exe --help`。

### 3. macOS（CMake + Clang）

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

> macOS 构建会自动链接系统 `Security` Framework（提供 `SecRandomCopyBytes`）与 `OpenCL` Framework；也可加 `-DTRON_ENABLE_OPENCL=OFF` 或 `-DTRON_BUILD_GUI=OFF` 按需裁剪。

---

## 快速上手

> 普通 Windows 桌面用户直接双击 `TronAddressGen.exe` 即可通过中文图形界面完成密钥生成、地址匹配、多卡调度与离线还原。以下为命令行（`TronAddressGen-cli`，纯 CLI 构建下为 `TronAddressGen`）完整示例。

### 第一步：检测硬件与运行内置自检

```bash
# 查看可用 OpenCL 设备（型号/显存/计算单元/驱动/OpenCL 版本）、CPU 核心数与系统 CSPRNG
./build/TronAddressGen-cli --list-devices

# 运行内置密码学、1-10 位后缀边界、CPU 后端与 GPU/CPU 逐比特交叉验证自检
./build/TronAddressGen-cli --self-test
# 无独立 GPU 时可使用 --device-type all 纳入 OpenCL CPU 设备
./build/TronAddressGen-cli --self-test --device-type all
```

### 第二步：推荐三阶段安全流程（私钥不接触 GPU）

```bash
# 【阶段 1】在可信离线机器生成基础密钥对
# base_key.json 自动设 0600 权限且拒绝覆盖；终端默认不打印完整私钥
./build/TronAddressGen-cli --keygen --key-out base_key.json --pub-out base_pub.json

# 【阶段 2】仅将不含私钥的 base_pub.json 拷贝至 GPU 机器搜索
# 命中结果自动经 CPU 独立复核，并以公开 JSONL 格式记录地址与偏移量
./build/TronAddressGen-cli --pub-file base_pub.json --suffix 888888 --quit-count 1 --output hits.jsonl

# 【阶段 3】将 hits.jsonl 拷回可信离线机器，还原最终私钥并双路径验证一致性
# 仅在地址完全一致时才允许通过 --export-key 独占导出私钥文件（0600 权限）
./build/TronAddressGen-cli --recover --key-file base_key.json --results-file hits.jsonl --export-key final_keys.json
```

> 也支持通过标准输入管道传入基础私钥，避免密钥留存在命令历史或进程参数中：
> ```bash
> cat base_key.hex | ./build/TronAddressGen-cli --recover --key-stdin --offset <64位偏移HEX> --expected-address <TRON地址> --export-key final.json
> ```

### 第三步：丰富匹配模式与规则文件示例

```bash
# 1) 单纯前缀 / 单纯后缀 / 前后缀组合（AND）
./build/TronAddressGen-cli --pub-file base_pub.json --prefix TAAA --suffix 8888 --quit-count 1

# 2) 多条自定义组合规则并发搜索（单规则内 AND，多规则间 OR，最多 256 条）
./build/TronAddressGen-cli --pub-file base_pub.json --rule TA8:888888 --rule TM9:999999 --rule :666666 --quit-count 3 --output hits.jsonl

# 3) 使用规则文件（支持 34 位地址/模板、PREFIX:SUFFIX、空行、# 和 // 注释、CRLF/LF、自动去重）
./build/TronAddressGen-cli --pub-file base_pub.json --matching rules.txt --prefix-count 2 --suffix-count 6 --quit-count 5

# 4) 严格校验 34 位目标地址的 Base58Check 校验和 / 不区分字母大小写
./build/TronAddressGen-cli --pub-file base_pub.json --matching TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D --suffix-count 6 --strict-address --case-insensitive --quit-count 1
```

规则文件 `rules.txt` 示例：

```text
# 注释与空行会被自动忽略，支持 CRLF/LF 与 UTF-8 BOM
TA8:888888
:MrMiHa
TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D
```

### 第四步：多卡调度、自动调优、基准测试与纯 CPU 模式

```bash
# 跳过第 0 号显卡（多卡主机可重复传入 -s）
./build/TronAddressGen-cli --pub-file base_pub.json --suffix 888888 -s 0 --quit-count 1

# 启动前对每张卡实测不同 work / inverse-size / inverse-multiple 组合并自动选优
./build/TronAddressGen-cli --pub-file base_pub.json --suffix 888888 --auto-tune --output hits.jsonl --quit-count 1

# 独立性能基准测试（含初始化耗时与 OpenCL 事件级核函数耗时）及多参数对比扫描
./build/TronAddressGen-cli --benchmark --suffix 888888 --duration 10
./build/TronAddressGen-cli --benchmark --bench-sweep --suffix 888888 --duration 5

# 显式使用多线程原生 CPU 后端（无 GPU 时 --backend auto 也会自动回退至此后端）
./build/TronAddressGen-cli --backend cpu --threads 4 --pub-file base_pub.json --suffix 8888 --quit-count 1 --output cpu_hits.jsonl
```

### 第五步：旧版单阶段直接搜索兼容模式（仅限完全可信的离线本机）

为防止误沿用旧版直接把私钥送入 GPU 的高风险流程，未提供 `--public-key` / `--pub-file` 时程序会默认拦截并提示三阶段流程。若确认在完全隔离的可信本地运行，需显式声明 `--unsafe-direct-key`（仍强制使用 OS CSPRNG、CPU 复核与默认脱敏）：

```bash
./build/TronAddressGen-cli --unsafe-direct-key --matching TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D --suffix-count 6 --quit-count 1 --export-key direct_keys.json
```

---

## 完整命令行参数速查

### 三阶段密钥与安全流程

| 参数 | 说明 |
| --- | --- |
| `--keygen` | 使用操作系统 CSPRNG 生成基础密钥对 `(k0, P0)` |
| `--key-out <file>` | 保存基础私钥文件（`0600` 权限，禁止覆盖已有文件） |
| `--pub-out <file>` | 保存基础公钥文件（无私钥，可安全分发至 GPU 机器） |
| `-z, --public-key <hex>` | 直接指定基础公钥 `P0`（支持 128 位未压缩 / 130 位 `04` 前缀 / 66 位压缩公钥） |
| `--pub-file <file>` | 从 `--pub-out` 生成的公钥文件加载 `P0`（自动拦截私钥文件） |
| `-o, --output <file>` | 将阶段 2 命中记录（仅公开地址、偏移量、规则与复核状态）追加写入 JSONL |
| `--recover` | 离线还原最终私钥 `k = (k0 + s) mod n` 并执行双路径地址一致性复核 |
| `--key-file <file>` | 离线还原时指定基础私钥文件 |
| `--key-stdin` | 从标准输入读取基础私钥（避免出现在命令历史和进程列表） |
| `--offset <hex>` | 离线还原单条命中的 64 位十六进制偏移量 |
| `--expected-address <T...>` | 离线还原单条命中时的预期 TRON 地址（不一致立即拒绝导出） |
| `--results-file <file>` | 离线批量还原阶段 2 输出的 JSONL 文件 |
| `--export-key <file>` | 显式导出复核通过的最终私钥文件（`0600` 权限，禁止覆盖已有文件） |
| `--show-private-key` | 显式在终端显示明文私钥（默认隐藏脱敏，请谨慎使用） |
| `--unsafe-direct-key` | 显式启用旧版单阶段直接私钥搜索兼容模式（仅限完全可信离线环境） |

### 匹配规则配置

| 参数 | 默认值 | 说明 |
| --- | --- | --- |
| `-m, --matching <arg>` | — | 匹配 34 位 TRON 地址、模板、`PREFIX:SUFFIX` 或规则文件路径 |
| `--prefix <Base58>` | — | 指定地址前缀（须以 `T` 开头，1–10 位，校验主网可达性） |
| `--suffix <Base58>` | — | 指定地址后缀（合法 Base58 字符，1–10 位） |
| `-r, --rule <PREFIX:SUFFIX>` | — | 可重复指定多条规则（单规则内 AND，多规则间 OR，上限 256 条） |
| `-b, --prefix-count <0..10>` | `0` | 对 `--matching` 生效的最小前缀匹配长度 |
| `-e, --suffix-count <0..10>` | `6` | 对 `--matching` 生效的最小后缀匹配长度 |
| `--case-insensitive` | 关闭 | 启用字母不区分大小写匹配（默认严格区分大小写） |
| `--strict-address` | 关闭 | 对 `--matching` 中的 34 位地址强制要求 Base58Check 校验和合法 |
| `-q, --quit-count <N>` | `0` | 命中并复核通过 `N` 条后自动停止（`0` 表示持续运行） |

### 计算后端、设备调度与性能调优

| 参数 | 默认值 | 说明 |
| --- | --- | --- |
| `--backend <auto\|opencl\|cpu>` | `auto` | 计算后端选择（`auto` 优先 OpenCL GPU，无 GPU 自动回退多线程 CPU） |
| `--device-type <gpu\|cpu\|all>` | `gpu` | OpenCL 枚举设备类型 |
| `--list-devices` | — | 列出所有检测到的 OpenCL 计算设备、CPU 核心数与系统 CSPRNG |
| `-s, --skip <index>` | — | 跳过指定索引的 OpenCL 设备（可重复传入） |
| `-t, --threads <N>` | 自动核心数 | 原生 CPU 后端工作线程数 |
| `-w, --work <size>` | `64` | OpenCL 本地工作组大小（`0` 由驱动自动决定） |
| `-W, --work-max <size>` | `0` | 单次内核分派最大工作项数（`0` 为自动） |
| `-i, --inverse-size <1..1024>` | `255` | 批量模逆宽度 |
| `-I, --inverse-multiple <N>` | `16384` | 批量模逆并发组数（单轮批次 = `i × I`） |
| `-n, --no-cache` | 关闭 | 禁用 OpenCL 二进制内核缓存 |
| `--cache-dir <dir>` | `.tronaddressgen_cache` | OpenCL 内容寻址二进制缓存目录 |
| `--auto-tune` | 关闭 | 启动前实测候选参数组合，为每张设备自动选择最高吞吐配置 |
| `--benchmark` | 关闭 | 独立性能基准测试模式（输出初始化耗时、核函数耗时与吞吐量） |
| `--bench-sweep` | 关闭 | 与 `--benchmark` 配合，对比多组工作组与批次参数性能 |
| `--profile` | 关闭 | 在常规运行中启用 OpenCL 事件级核函数耗时统计 |
| `-d, --duration <seconds>` | `0`（不限） | 限制运行或基准测试持续时长（秒） |
| `--quiet` | 关闭 | 精简终端进度输出 |
| `--self-test` | — | 运行内置密码学、规则边界与 GPU/CPU 交叉验证自检 |
| `-h, --help` | — | 显示完整中文帮助信息 |

---

## 实测性能与验证状态

### 1. 同口径性能实测摘要

测试环境：Linux x86_64（4 核 Intel Xeon @ 2.30GHz，15 GiB RAM，PoCL 5.0 OpenCL 3.0，GCC 13.3.0 `-O3`；云端验证容器与 GitHub Actions 托管节点均无物理离散 GPU，物理 NVIDIA/AMD GPU 可使用 `--benchmark --bench-sweep` 直接实测）。详细对比见 [性能基准报告](docs/optimization/benchmark_report.md)。

| 对比项目 | 原始基线（3 内核） | 改版优化后（2 融合内核） | 实际变化 |
| --- | ---: | ---: | ---: |
| 单 OpenCL 设备 · 6 位后缀 (`i=255, I=64`) | `257.288 KH/s` | **`519.338 KH/s`** | **`+101.85%` (`2.02x`)** |
| 单 OpenCL 设备 · 4 位前缀 (`i=255, I=64`) | `283.988 KH/s` | **`565.568 KH/s`** | **`+99.15%` (`1.99x`)** |
| 单 OpenCL 设备 · 2 前缀 + 6 后缀 (`i=255, I=64`) | `251.065 KH/s` | **`565.371 KH/s`** | **`+125.19%` (`2.25x`)** |
| 单 OpenCL 设备 · 参数寻优 (`work=64, i=255, I=128`) | `257.288 KH/s` | **`749.301 KH/s`** | **`+191.23%` (`2.91x`)** |
| 双 OpenCL 设备并发 (`POCL_DEVICES="cpu cpu"`) | `426.171 KH/s` | **`794.207 KH/s`**（偏差 `0.57%`） | **`+86.36%` (`1.86x`)** |
| 二进制缓存热启动 vs 冷启动初始化耗时 | `5.160 s`（冷编译） | **`2.722 s`**（命中缓存） | **`-47.25%`** |
| 原生 C++ 4 核 CPU 后端（新增能力） | 不支持 | **`1.313 MH/s`**（后缀）/ **`1.927 MH/s`**（前缀） | 4 核并行效率 `99.5%` |

### 2. 自动化测试、Windows 洁净部署与安全审计

```bash
# 1) 内置密码学与 GPU/CPU 交叉自检（29/29 通过）
./build/TronAddressGen-cli --self-test --device-type all

# 2) C++ 单元测试 + Bitcoin Core libsecp256k1 / OpenSSL 3 独立交叉验证 + 双设备 OpenCL（43/43 通过）
POCL_DEVICES="cpu cpu" ./build/tron_tests

# 3) Qt 6 Widgets 桌面 GUI 自动化测试（双设备/CPU/暂停恢复/脱敏/离线还原/异步自检，8/8 通过）
QT_QPA_PLATFORM=offscreen POCL_DEVICES="cpu cpu" ./build/tron_gui_tests -v2

# 4) 源码与双产物（GUI + CLI）零联网、零弱随机数、全平台 CSPRNG 安全审计（PASS）
python3 tests/audit_no_network.py --binary build/TronAddressGen --binary build/TronAddressGen-cli

# 5) 端到端 CLI 工作流、文件权限、拒绝覆盖、SIGINT 与异常参数测试（31/31 通过）
python3 tests/test_cli_e2e.py --binary build/TronAddressGen-cli
```

> [!NOTE]
> **Windows x64 真实洁净环境验证已完成（物理离散 GPU 仍待实机补充）**：通过 GitHub Actions 工作流 `.github/workflows/windows-release.yml`（实测 Run [`#53057100242`](https://github.com/alnawei/Tronnn/actions/runs/53057100242)），已完成 MSVC x64 + Qt 6.7.3 Release 构建、全量测试、`/DELAYLOAD:OpenCL.dll` 校验、零 `Qt6Network` 审计，以及在**无 Qt、精简 `PATH` 的全新 Windows Runner** 上对便携版 ZIP 解压直跑和 `Setup.exe` 静默安装/启动/卸载的完整验证。因云端托管环境无物理 NVIDIA/AMD 独立显卡，物理 GPU 实机满载测试仍待在独立显卡宿主机上补充。

完整测试矩阵见 [测试报告](docs/optimization/test_report.md) 与 [Windows GUI 与免开发环境发布验收报告](docs/optimization/gui_release_report.md)。

---

## 工程验收文档

本次工程重构、安全加固与 Windows 桌面版交付的全部过程、审计结论与迁移说明均已归档至 `docs/optimization/`：

- [优化总结 (`optimization_summary.md`)](docs/optimization/optimization_summary.md) — 架构演进对比、全部修改/新增文件说明与参考项目源码级甄别
- [安全审计报告 (`security_audit.md`)](docs/optimization/security_audit.md) — 原有安全漏洞清单、CSPRNG 与公私钥分离设计、GUI 安全隔离、零联网验证与残余风险说明
- [测试报告 (`test_report.md`)](docs/optimization/test_report.md) — Linux 全量 112 项与 Windows x64 实测验证清单、多编译器验证结果与环境限制说明
- [性能基准报告 (`benchmark_report.md`)](docs/optimization/benchmark_report.md) — 原始基线 vs 优化版实测数据、参数扫描、多设备负载均衡与物理 GPU 复现命令
- [迁移与使用指南 (`migration_and_usage.md`)](docs/optimization/migration_and_usage.md) — 桌面 GUI 与 CLI 三阶段密钥完整操作手册、新旧参数兼容对照与多平台编译部署说明
- [Windows GUI 与免开发环境发布验收报告 (`gui_release_report.md`)](docs/optimization/gui_release_report.md) — Qt 6 桌面分层架构、界面功能、依赖打包、GitHub Actions 流程与洁净环境验收结果

---

## 安全使用须知与致谢

### 安全须知

> [!CAUTION]
> 1. **转入资产前务必二次离线校验**：使用任何生成的靓号地址接收资产前，请务必在可信离线环境或独立波场钱包中确认私钥能精确派生出对应 TRON 地址，并先用极小额资产测试收发。
> 2. **启用 TRON 多签（Multi-Sig）**：高价值或长期使用的靓号账户建议在链上配置多重签名权限，降低单点私钥泄露风险。
> 3. **离线妥善保管密钥文件**：切勿将 `base_key.json`、`final_keys.json` 上传至云盘、聊天工具或提交至 Git 仓库（`.gitignore` 已默认屏蔽常见密钥文件与构建产物）。
> 4. **公用/租用算力务必使用三阶段分离模式**：在云 GPU 或他人算力设备上只拷贝 `base_pub.json`，严禁在不可信主机运行 `--keygen`、`--recover` 或 `--unsafe-direct-key`。

### 参考与致谢
- 原始项目演进自 `profanity` 与 `TronAddressGen`；
- 架构与安全工程设计参考了 [`1inch/1miner`](https://github.com/1inch/1miner)（公私钥分离 profanity 模式、secp256k1 快速模归约、主机 CPU 独立复核与自检思路）与 [`wanminguo/vanity-generator`](https://github.com/wanminguo/vanity-generator)（CPU/GPU 双引擎、32 位 limb Base58 与零联网审计思路）。本项目所有密码学与内核实现均已独立审查并通过第三方标准库（Bitcoin Core `libsecp256k1`、OpenSSL 3）交叉验证。
