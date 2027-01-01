# TronAddressGen Windows GUI 可视化桌面版与免开发环境部署验收报告

---

## 1. 架构设计与分层说明

本次在完整保留原有 C++17 / OpenCL 核心引擎与 CLI 能力（不重写密码学和 GPU 核心算法）的基础上，构建了清晰分层的 **Qt 6 Widgets 桌面应用**，实现普通用户免安装开发环境双击即用。

```mermaid
flowchart TB
    L1["1. GUI 表现层 (Qt 6 Widgets)<br/>gui/MainWindow.{hpp,cpp} · gui/Dialogs.{hpp,cpp} · gui/main_gui.cpp<br/>现代化简体中文桌面界面 · 高 DPI (PerMonitorV2) · 实时输入校验"]
    L2["2. 业务控制层 (任务调度与状态管理)<br/>gui/SearchController.{hpp,cpp}<br/>独立后台线程 · 协作暂停/恢复/停止 · Qt 队列信号 · 仅持有公开公钥 P0"]
    L3["3. 核心计算层 (现有 C++17 引擎)<br/>Mode · Secp256k1 · TronAddress · CpuSearcher · SpeedSample"]
    L4["4. GPU 计算层 (OpenCL)<br/>Dispatcher · OpenCLUtils (含 Windows /DELAYLOAD:OpenCL.dll 探测) · CLMemory · OpenCL Kernels"]
    L5["5. 安全与密钥层<br/>CryptoSecure (BCryptGenRandom / getrandom / SecRandomCopyBytes) · KeyWorkflow (三阶段分离与 0600/ACL 独占写盘)"]
    L6["6. 独立验证层<br/>主机 CPU 强制全链路复核 · SelfTest (29 项密码学与 GPU/CPU 交叉自检)"]

    L1 --> L2
    L2 --> L3
    L2 --> L4
    L2 --> L5
    L2 --> L6
    L4 --> L6
```

### 安全与生命周期隔离保证

1. **GUI 不接触搜索期基础私钥**：`SearchController` 在运行期仅保留公开的 `PublicKeyFileData`（`P0` 与基础地址 `A0`）。阶段 1 生成密钥后通过 `tron::generateBaseKeypairToFiles` 立即将 `k0` 独占落盘并执行 `SecretKey32::wipe()` 清零；阶段 3 离线还原在局部作用域内瞬时读取 `k0`、完成双路径验证（`k*G == P0 + s*G` 且地址一致）与独占导出后立即清零；**全程不通过命令行参数传递私钥，不向任何日志或配置文件写入私钥**。
2. **非阻塞界面与可靠资源释放**：所有 OpenCL/CPU 计算、自动调优与内置自检均运行在后台工作线程，通过 `Qt::QueuedConnection` 刷新 UI；暂停操作采用协作式 `externalPause`（进入暂停前调用 `clFinish` 让 GPU 真正休眠，保留上下文无泄漏）；停止与关闭窗口（`closeEvent`）统一等待工作线程退出并触发 OpenCL RAII 析构，严禁强杀仍在执行的 GPU 任务。
3. **Windows 缺驱动防崩溃机制**：CMake 在 MSVC 下对 `OpenCL.dll` 启用 `/DELAYLOAD:OpenCL.dll` + `delayimp.lib`，并在 `ocl::probeRuntimeStatus()` 中先通过 `LoadLibraryW(L"OpenCL.dll")` 安全探测。即使全新 Windows 未安装显卡驱动，双击 `TronAddressGen.exe` 仍可正常打开并明确给出红色/橙色 OpenCL 缺失诊断提示，绝不崩溃，也不伪装 GPU 正常工作。
4. **双入口兼容**：
   - `TronAddressGen.exe`（Windows `WIN32` 子系统，带应用图标与 PerMonitorV2 高 DPI 清单）：普通用户默认双击启动入口；
   - `TronAddressGen-cli.exe`（控制台子系统）：完整保留全部 CLI 参数与管道能力，供自动化测试与高级用户使用。

---

## 2. 主界面 7 大功能模块与 v2.2.0 Apple HIG 体验升级对照

| 功能模块 | 对应实现文件与组件 | 已实现能力 |
| --- | --- | --- |
| **1. 首页合一工作台** | `MainWindow::buildDashboardPage` | 采用 `dickwu/apple-design-skill` 语义色板（`#F2F2F7` 分组画布、通透浅灰侧栏、`14px` 卡片、WCAG 4.5:1+ `#0071EC` 主按钮与 `#DE332A` 警示色）；**首页集成快速前/后缀输入、34 位波场地址实时视觉预览与校验、一键引导建密钥并启动、4 项 KPI、紧凑硬件条与带行内「复制地址 / 获取私钥」按钮的实时命中列表** |
| **2. 高级多规则设置** | `MainWindow::buildRulesPage` | 与首页单规则双向同步；支持前缀/后缀/组合 (AND)/34 位完整地址模板、多规则列表（上限 256 条）、`.txt` 导入与命中数量限制 |
| **3. GPU 设备管理** | `MainWindow::buildDevicesPage` | 启动自动检测 GPU 型号、显存（MiB）、计算单元（CU）、OpenCL 平台、驱动/OpenCL 版本与状态；支持自动全选 GPU、手动逐卡启用/禁用、多 GPU 并发、逐卡实时速度显示及无可用 GPU 明确告警 |
| **4. 搜索控制与菜单栏** | `MainWindow::buildTopControlBar` + `setupMenuBar` | 精简 Apple 风格顶栏（状态胶囊 + 可点击密钥胶囊 + 开始/暂停/恢复/停止）配合标准桌面菜单栏（支持 `Ctrl+R` / `Ctrl+S` / `Ctrl+O` 快捷键、清空结果与仅公开配置 JSON 保存/加载） |
| **5. 命中结果与安全取钥** | `MainWindow::buildResultsPage` + `HitDetailDialog` + `OfflineRecoverDialog` | 6 列表格默认隐藏私钥且绝不进日志；阶段 3 弹窗自动回填本次会话 `base_key_*.json` 路径（仅记路径不存私钥）与带时间戳不重名导出路径，离线双路径校验后支持**一键复制 64 位纯私钥（30 秒后按 SHA-256 自动清剪贴板）**、临时显示/隐藏、独占导出 JSON 与一键打开文件夹 |
| **6. 参数与运行日志** | `MainWindow::buildSettingsPage` | 普通模式隐藏复杂参数；高级模式展开 GPU 工作组 (`work`)、Kernel 批次 (`inverse-multiple`)、`inverse-size`、`work-max`、缓存配置、CPU 线程数与一键实测自动调优；附带分级脱敏实时日志 |
| **7. 安全中心与自检** | `MainWindow::buildSecurityPage` + `KeygenDialog` | 全部状态由运行期真实数据实时驱动（实际 OS CSPRNG、当前 `P0` 指纹、离线还原与独立验证计数、编译期零网络状态），提供一键准备本地密钥（存放在可写用户文档目录 `TronAddressGen_Keys`）与内置自检运行器 |

---

## 3. Windows 依赖打包与自动化发布流程

### 3.1 依赖收集与合规策略

| 依赖项 | 处理方式 | 合规与可靠性验证 |
| --- | --- | --- |
| **Qt 6 运行库与插件** | 使用官方 `windeployqt.exe --release --no-compiler-runtime` 自动收集 `Qt6Core.dll`、`Qt6Gui.dll`、`Qt6Widgets.dll` 与 `platforms/qwindows.dll` 等必要插件，并移除未使用的任何 `*Network*.dll` | CMake 仅链接 `Qt6::Widgets`，严禁链接 `Qt6::Network` |
| **Visual C++ 运行库** | **严禁复制开发机任意运行时 DLL**；CI 自动下载微软官方 `vc_redist.x64.exe`（`aka.ms/vs/17/release/vc_redist.x64.exe`）：安装版（`Setup.exe`）通过 Inno Setup 注册表检测自动静默安装，便携版附带官方安装程序及中文说明 | 符合微软官方可再发行许可规范 |
| **OpenCL 运行时** | 使用 MSVC `/DELAYLOAD:OpenCL.dll` 延迟加载 + 运行期 `LoadLibraryW(L"OpenCL.dll")` 探测；由用户显卡驱动提供系统级 `OpenCL.dll`（不捆绑特定厂商 ICD） | CI 通过 `dumpbin /DEPENDENTS` 强制校验 `OpenCL.dll` 位于延迟加载段 |
| **零网络库审计** | `tests/audit_no_network.py` 同时检查源码与编译产物 PE/ELF 依赖，拦截 `Qt6Network` / `WINHTTP` / `WININET` / `WS2_32` / `libcurl` | GUI 与 CLI 双产物均强制通过 |

### 3.2 GitHub Actions 工作流与交付产物

工作流文件：`.github/workflows/windows-release.yml`（配合 `packaging/windows/TronAddressGen.iss` 与 `packaging/windows/PORTABLE_README.txt`）。

1. **构建与打包作业 (`build-and-package-windows-x64`)**：在 `windows-latest` 上自动配置 MSVC x64 + Qt 6.7.3 + CMake，编译 Release x64，运行全部测试（`tron_tests.exe`、`TronAddressGen-cli.exe --self-test`、`tron_gui_tests.exe`、`audit_no_network.py`、`test_cli_e2e.py`），执行 `windeployqt` 与 `dumpbin` 依赖检查，生成：
   - `TronAddressGen-Windows-x64-Portable.zip`（绿色便携版）
   - `TronAddressGen-Windows-x64-Setup.exe`（Inno Setup 6 安装版，含桌面/开始菜单快捷方式与干净卸载器）
   - `SHA256SUMS.txt`、构建日志、测试报告与 PE 依赖审计报告
2. **全新洁净 Windows 部署验证作业 (`verify-clean-windows-deployment`)**：在独立干净的 `windows-latest` 运行器上（不安装 Qt SDK，且将 `PATH` 剥离为仅剩 `C:\Windows\System32;C:\Windows`）：
   - 解压便携版 ZIP 并执行 `TronAddressGen.exe --gui-smoke-test` 与 `TronAddressGen-cli.exe --self-test`；
   - 静默安装 `TronAddressGen-Windows-x64-Setup.exe`，在精简 `PATH` 下运行已安装的 `TronAddressGen.exe --gui-smoke-test`；
   - 执行 `unins000.exe /VERYSILENT` 并校验卸载干净。

---

## 4. 实测验证结果与环境说明

### 4.1 本地 Linux Qt 6.4.2 + PoCL 5.0 实测结果（已完成）

测试环境：Ubuntu 24.04 x86_64，GCC 13.3.0，Qt 6.4.2 Widgets，PoCL 5.0 OpenCL 3.0（单设备与 `POCL_DEVICES="cpu cpu"` 双设备），`QT_QPA_PLATFORM=offscreen`。

| 测试项 | 执行命令 | 结果 |
| --- | --- | :---: |
| CMake + Qt 6 GUI + CLI 零警告编译 | `cmake -B build -DCMAKE_BUILD_TYPE=Release -DTRON_BUILD_GUI=ON && cmake --build build -j4` | **PASS**（0 警告） |
| CTest 全量回归（核心 + CLI 自检 + GUI 自动化测试） | `ctest --test-dir build --output-on-failure` | **PASS (3/3)** |
| Qt 6 GUI 自动化套件（双设备 PoCL + CPU + 暂停/恢复/停止 + 离线还原 + 异步自检） | `QT_QPA_PLATFORM=offscreen POCL_DEVICES="cpu cpu" ./build/tron_gui_tests -v2` | **PASS (8/8, 0 fail, 0 skip)** |
| 桌面 GUI 端到端冒烟测试 | `QT_QPA_PLATFORM=offscreen ./build/TronAddressGen --gui-smoke-test` | **PASS** |
| C++ 核心与第三方 `libsecp256k1` / OpenSSL 3 交叉验证 | `POCL_DEVICES="cpu cpu" ./build/tron_tests` | **PASS (43/43)** |
| CLI 全流程端到端测试 | `python3 tests/test_cli_e2e.py --binary build/TronAddressGen-cli` | **PASS (31/31)** |
| 无联网与动态库依赖审计（同时检查 GUI 与 CLI 产物） | `python3 tests/audit_no_network.py --binary build/TronAddressGen --binary build/TronAddressGen-cli` | **PASS**（39 个源码文件，0 网络库，无 `libQt6Network`） |
| 纯 CLI 构建回归 (`-DTRON_BUILD_GUI=OFF`) | `cmake -B /tmp/tron_cli_only_verify -DTRON_BUILD_GUI=OFF && ctest` | **PASS (2/2)** |

### 4.2 全新 Windows x64 环境自动化构建、打包与洁净部署实测结果（已完成）

通过 GitHub Actions 工作流 `.github/workflows/windows-release.yml` 在真实 Windows Server x64 托管环境中执行验证：

- **验证 Run**：[`#53057100242`](https://github.com/alnawei/Tronnn/actions/runs/53057100242)（源自 `feat/windows-gui-desktop` 提交 `43fee6a`，已合并至 `main` 主线）
- **构建环境**：Windows x64 (`windows-latest`)，MSVC `14.52.37025` (Visual Studio 18)，Windows SDK `10.0.26100.0`，Qt `6.7.3` (`msvc2019_64`)，Ninja，Inno Setup 6，微软官方 `vc_redist.x64.exe` (`14.44.35211.0`)

#### A. 构建与自动化测试作业（`Build Windows x64 GUI+CLI, Test & Package`，耗时 `2m36s`，PASS）

| 验证步骤 | 实测结果 | 关键证据 |
| --- | :---: | --- |
| Release x64 编译（`TronAddressGen.exe` GUI + `TronAddressGen-cli.exe` + 测试） | **PASS** | MSVC x64 全量编链成功，嵌入图标与 `PerMonitorV2` 清单 |
| `tron_tests.exe` C++ 核心与密码学测试 | **PASS** | `通过=33, 失败=0, 跳过=2`（Windows Runner 无物理 GPU/无外部 `libsecp256k1`） |
| `TronAddressGen-cli.exe --self-test --device-type all` | **PASS** | `通过=27, 失败=0, 跳过=1`（CSPRNG = `Windows BCryptGenRandom`，无物理 GPU 跳过 OpenCL 核交叉项） |
| `tron_gui_tests.exe` Qt 6 GUI 自动化套件 | **PASS** | 在真实 Windows 图形子系统执行 4.3 秒，退出码 `0` |
| `tests/audit_no_network.py` 源码 + 双产物 PE 依赖审计 | **PASS** | 扫描 39 个核心+GUI 源码文件；GUI 与 CLI 双产物 0 网络库依赖 |
| `tests/test_cli_e2e.py` Windows 端到端 CLI 测试 | **PASS** | `通过=27, 失败=0`（覆盖 `--keygen`、三阶段搜索、`--recover`、拒绝覆盖、地址不匹配拦截、参数校验） |
| `windeployqt --release --no-compiler-runtime` + 清理 `*Network*.dll` | **PASS** | 直接依赖仅为 `Qt6Core` / `Qt6Gui` / `Qt6Widgets`，未复制开发机 VC++ DLL，未分发 `Qt6Network.dll` |
| `dumpbin /DEPENDENTS` PE 延迟加载合规校验 | **PASS** | `TronAddressGen.exe` 与 `TronAddressGen-cli.exe` 均确认 `OpenCL.dll` 位于 `delay load dependencies` |

#### B. 生成的 Windows x64 发布包与校验和

| 发布产物 | 大小 | SHA-256 校验和 | 说明 |
| --- | ---: | --- | --- |
| `TronAddressGen-Windows-x64-Portable.zip` | `47,133,900` 字节 (`44.95 MiB`) | `9e39c524649183288565518f1afaabf2d4ffb1e572b8a38cbbb46c35bee72756` | 解压即用，含 GUI、CLI、Qt 6 DLL/插件、微软官方 `vc_redist.x64.exe`、使用说明与文档 |
| `TronAddressGen-Windows-x64-Setup.exe` | `38,899,818` 字节 (`37.10 MiB`) | `721b01bf73231925a694aa0c852e1aabf1b23b2dcc3ee7c8c2bc7610f8760669` | Inno Setup 6 安装包，内置微软官方 `vc_redist.x64.exe` 自动检测安装、快捷方式与卸载器 |

#### C. 全新洁净 Windows 部署验收作业（`Verify Portable & Installer on Clean Windows`，耗时 `18s`，PASS）

在**独立的新 Windows Runner** 上运行（未安装 Qt 开发环境，且执行前将 `PATH` 强制剥离为仅剩 `C:\Windows\System32;C:\Windows`）：

| 洁净环境验收项 | 实测结果 | 实测输出摘要 |
| --- | :---: | --- |
| 便携版 ZIP 解压后免开发环境启动 `TronAddressGen.exe` | **PASS** | `[GUI-SMOKE PASS] Window, hardware probe (CPU=4, GPU=0, CSPRNG=Windows BCryptGenRandom (BCRYPT_USE_SYSTEM_PREFERRED_RNG), OpenCL=OpenCL 运行时存在，但未检测到可用平台), search+pause+resume+stop (2 hits), and offline recovery verified.` |
| 便携版 `TronAddressGen-cli.exe --self-test` | **PASS** | `自检完成: 通过=27, 失败=0, 跳过=1` |
| 安装版 `Setup.exe /VERYSILENT` 静默安装 + 精简 `PATH` 下启动 GUI | **PASS** | 成功安装至 `C:\CleanTest\Installed` 并通过 `TronAddressGen.exe --gui-smoke-test`（退出码 `0`） |
| 安装版 `unins000.exe /VERYSILENT` 静默卸载 | **PASS** | 退出码 `0`，确认 `TronAddressGen.exe` 已彻底移除 |

### 4.3 物理离散 GPU 实机测试未完成声明（诚实披露）

> **重要说明：物理 GPU 实机测试尚未完成，绝不以模拟结果冒充！**
>
> 当前本地验证容器（Ubuntu 24.04）与 GitHub Actions `windows-latest` 标准托管节点**均未配备真实物理离散 GPU（NVIDIA / AMD 显卡）**。
> - 在 Linux 侧，我们已通过 PoCL 5.0 OpenCL 3.0（单设备与 `POCL_DEVICES="cpu cpu"` 双设备）验证了 OpenCL 内核编译、二进制缓存命中与损坏回退、10 位前后缀精确植入匹配、协作暂停/恢复与多设备 RAII 释放；
> - 在全新 Windows 侧，我们已验证 `/DELAYLOAD:OpenCL.dll` 探测逻辑能够准确识别缺失可用 OpenCL 平台而不崩溃、不伪装 GPU 工作，并在无 GPU 环境下完整跑通 GUI 启动、Windows `BCryptGenRandom`、CPU 搜索、暂停/恢复、停止与离线还原；
> - **真实 NVIDIA / AMD 物理显卡驱动下的实机 GPU 检测、单卡/多卡满载算力、长时间稳定性与显卡温度/显存占用仍需在配备物理独立显卡的 Windows 10/11 主机上下载上述发布包补充实测**。

