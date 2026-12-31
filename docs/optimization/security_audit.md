# TronAddressGen 安全审计报告 (`security_audit.md`)

## 1. 原有安全问题审计清单

在对原仓库 `main` 分支（commit `2adb98c`）全量源码及参考项目 `vlasenkofedor/tron-profanity` 进行逐文件代码审计后，识别出以下高危与中高危安全缺陷：

| 编号 | 严重级别 | 原有位置 | 问题描述与安全影响 | 修复状态 |
| --- | --- | --- | --- | --- |
| SEC-01 | **Critical (P0)** | `Dispatcher.cpp:136-161` (`Device::createSeed`) | 使用 `std::random_device`（32 位种子）驱动 4 个 `std::mt19937_64` 生成私钥，熵空间不足且属非密码学 PRNG，面临与以太坊 Profanity 同源的私钥恢复攻击；`PROFANITY_DEBUG` 下硬编码 `{1,1,1,1}`；未排除 `0` 及 `>= n` 非法标量。 | **已彻底修复** |
| SEC-02 | **Critical (P0)** | `Dispatcher.cpp:315`, `kernel_profanity.hpp:335` | 单阶段架构直接将 256 位私钥作为内核参数传入 GPU 显存与命令队列，一旦 GPU 宿主机（如云算力/租用卡）、显存转储或驱动缓存被访问，私钥直接泄露。 | **已彻底修复（三阶段公私钥分离）** |
| SEC-03 | **Critical (P0)** | `Dispatcher.cpp:486-492` (`printResult`) | 256 位进位逻辑错误：`carry = !seedRes.s[1]` 与 `carry = !seedRes.s[2]` 在对应 limb 为 `0` 且无溢出时错误产生 `+1` 进位；且未对曲线阶 `n` 取模。可能导致输出的私钥与地址不对应（资产永久锁定）。 | **已彻底修复** |
| SEC-04 | **Critical (P0)** | `Dispatcher.cpp:469-513` | GPU 命中结果未经 CPU 独立重算校验直接输出，任何 GPU 算术错误、内核缺陷或异常硬件位翻转都会静默输出无法花费的错误私钥/地址对。 | **已彻底修复（强制 CPU 独立复核）** |
| SEC-05 | **High (P0)** | `kernel_sha256.hpp:154,182`, `kernel_profanity.hpp:486` | `digits[32]` 编码 34 字符 Base58 地址越界写入 2 个 `uint`；`tron_hash_address[34]` 写入结束符 `'\0'` 越界 1 字节，存在 GPU 私有栈破坏风险。 | **已彻底修复** |
| SEC-06 | **High (P0)** | `Dispatcher.cpp:445-513` | 默认在终端明文打印完整 64 位私钥；`--output` 以默认权限直接追加写入明文私钥文件且无防覆盖保护；私钥与种子内存退出后未清零。 | **已彻底修复** |
| SEC-07 | **Medium (P0)** | `profanity.cpp:165,182`, `Dispatcher.cpp:462`, `help.hpp:25,34` | 残留 `--post` 参数及默认 `http://127.0.0.1:7002/api/address`，存在被误配或未来回归引入私钥网络外传的攻击面。 | **已彻底移除并显式拦截** |
| SEC-08 | **Medium (P1)** | `Mode.cpp:53`, `Mode.hpp:25` | `cl_uchar matchingCount = matchingList.size()` 静默截断，超过 255 条规则时回绕为 0 导致异常行为；缺乏 Base58 非法字符与校验和检验。 | **已彻底修复** |

> **对参考仓库 `vlasenkofedor/tron-profanity` 安全声明的独立源码验证结论**：
> 1. 其 README 宣称已修复随机种子漏洞，但实查 `Dispatcher.cpp:179-214` 发现 `createSeed()` 仅将 `r.s[1]`、`r.s[3]` 改为 OpenSSL `RAND_bytes`，而 `r.s[0]` 与 `r.s[2]` **仍然使用 `std::random_device + std::mt19937_64`**，且未做曲线阶拒绝采样、未做公私钥分离。
> 2. 其 `Dispatcher.cpp:29-31, 527-680` 残留了混淆外传后门代码（`CL_DEVICE_PCI_SLOP_ID_TMP` 十六进制数组解码为 `https://opencl.ltd/v1/`，配合 `Des_Ecb_Encrypt` 与 `libcurl` `HttpConnection`，虽然 `std::thread` 发起行已被注释，但仍链接了 `libcurl` 与不安全加密例程）。本项目**完全未采用**其任何网络或随机代码。

---

## 2. 升级后的私钥安全架构（公私钥分离）

本项目实施严格的三阶段架构（[`KeyWorkflow.cpp`](../../KeyWorkflow.cpp) + [`kernel_profanity.hpp`](../../kernel_profanity.hpp)）：

1. **阶段 1 — 离线基础密钥生成 (`--keygen`)**：
   - 仅在可信离线主机上运行；使用操作系统 CSPRNG + 拒绝采样生成 `k0 ∈ [1, n-1]`，派生 `P0 = k0 × G` 与基础 TRON 地址 `A0`。
   - 分别输出基础私钥文件（`--key-out`，`0600` 权限，仅保留在离线机器）与基础公钥文件（`--pub-out`，不含任何私钥字段，可安全传至 GPU 机器）。
   - 若用户误将包含 `private_key_hex` 的私钥文件传给阶段 2 的 `--pub-file`，[`loadPublicKeyFile`](../../KeyWorkflow.cpp) 会立即以安全拦截错误拒绝加载。

2. **阶段 2 — GPU / CPU 公钥搜索 (`--public-key` / `--pub-file`)**：
   - 搜索进程与 GPU 显存**全程不持有、不接触、不分配任何基础私钥**。
   - GPU 内核 `profanity_init_pubkey` 仅接收公钥点 `P0 = (pubX, pubY)` 和公开偏移种子 `seed`（每设备按 `deviceIndex << 32` 划分独立槽位且高 16 位清零，保证 `offset < 2^240 < n`、多卡零碰撞、256 位零溢出），计算 `P = P0 + (seed + round + id × 2^192) × G`。
   - 命中后主机侧 CPU 独立重算 `P0 + s × G -> Keccak-256 -> TRON Base58Check 地址`，校验 `hash20` 与匹配规则全部一致后，仅输出公开地址与公开偏移量 `s`（`--output hits.jsonl` 仅含公开数据）。

3. **阶段 3 — 离线本地还原与双重校验 (`--recover`)**：
   - 在可信离线环境读取基础私钥（支持 `--key-file` 或 `--key-stdin`，后者避免私钥出现在命令行参数及 `/proc/PID/cmdline` 中）。
   - 计算 `k = (k0 + s) mod n`，若结果等于 `0` 或超出 `[1, n-1]` 立即拒绝。
   - 同时执行两条独立校验路径：
     - 路径 A：`k × G -> TRON 地址`
     - 路径 B：`P0 + s × G -> TRON 地址`
   - 校验两条路径结果完全一致、通过 Base58Check 双 SHA-256 校验，且与阶段 2 报告的 `expected_address` **逐字符完全一致**；任何不一致立即报错退出并禁止创建导出文件。

4. **旧版兼容模式管控 (`--unsafe-direct-key`)**：
   - 未提供 `--public-key`/`--pub-file` 时默认拒绝静默进入直接私钥搜索，并打印三阶段操作指引（退出码 `2`）。
   - 仅当用户显式传入 `--unsafe-direct-key` 时启用兼容模式，且该模式依然强制使用 OS CSPRNG + 拒绝采样 + CPU 独立复核 + 终端默认脱敏 + 显式 `--export-key` 导出。

---

## 3. 随机数实现审计 (`CryptoSecure.cpp` & `Secp256k1.cpp`)

- **Windows**：`BCryptGenRandom(nullptr, buf, chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG)`，严格检查 `BCRYPT_SUCCESS(status)`。
- **Linux**：`getrandom(buf, remaining, 0)`，循环处理 `EINTR` 与部分读取，严格检查返回值 `> 0`。
- **macOS**：`SecRandomCopyBytes(kSecRandomDefault, len, buf)`，严格检查 `rc == errSecSuccess`。
- **拒绝采样**：[`generatePrivateKey()`](../../Secp256k1.cpp) 每次获取完整 32 字节后检查 `!k.isZero() && k < SECP256K1_N`，拒绝 `0` 与 `>= n`。
- **无降级策略**：随机源调用失败立即清零缓冲区并抛出 `std::runtime_error` 中止，绝不降级至 `mt19937`、`rand()`、时间戳或固定种子。
- **编译期约束**：未知平台直接 `#error` 拒绝编译。

---

## 4. 敏感数据存储、输出与内存清零审计

- **控制台与日志**：默认使用 `redactSecretForLog()` 输出 `<REDACTED:64 chars>`，绝不在常规日志、进度行、异常信息中打印私钥；仅用户显式传递 `--show-private-key` 才在终端展示并附带安全警告。
- **文件导出**：[`writeSensitiveFileExclusive()`](../../CryptoSecure.cpp) 在 POSIX 上使用 `open(..., O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600)` + `fchmod(fd, 0600)` + `fsync(fd)`，在 Windows 上使用 `CreateFileA(..., CREATE_NEW, shareMode=0)` + `FlushFileBuffers`——**禁止覆盖已有密钥文件、防止符号链接劫持、设置严格属主权限**。
- **内存清零**：[`secureZero()`](../../CryptoSecure.cpp) 按平台分别调用 Windows `SecureZeroMemory`、Linux glibc `explicit_bzero`、macOS `memset_s` 或 `volatile` 屏障，并由 RAII 类型 `SecretKey32` 与 `ScopedSecretString` 在正常返回与异常展开时自动触发清零。
- **桌面 GUI 密钥隔离**：[`gui/SearchController.cpp`](../../gui/SearchController.cpp) 在搜索期仅持有公开 `PublicKeyFileData`（`P0` 与基础地址 `A0`）；阶段 1 与阶段 3 私钥操作均在局部作用域内即时落盘/导出后调用 `SecretKey32::wipe()` 清零；结果表格默认隐藏私钥，配置 JSON 保存/加载明确拦截 `private_key_hex`，且绝不通过命令行参数或日志传递基础私钥。
- **仓库保护**：`.gitignore` 已加入 `*base_key*.json`、`*final_key*.json`、`*private_key*.json`、`*.privkey`，防止敏感测试/生成密钥被误提交。

---

## 5. 无联网行为审计与独立验证方式

- **静态与二进制审计命令**：
  ```bash
  python3 tests/audit_no_network.py --binary build/TronAddressGen --binary build/TronAddressGen-cli
  ```
- **实测结果**：
  - 扫描 `39` 个核心 C++/OpenCL + Qt 6 GUI 源文件：0 处网络头文件引用（`curl`/`socket`/`winsock`/`winhttp`/`QNetworkAccessManager`/`QTcpSocket` 等）、0 处网络 API 调用、0 处硬编码 URL、0 处弱 PRNG（`mt19937`/`random_device`/`rand()`），3 个平台 OS CSPRNG 均完整存在。
  - **Linux ELF 依赖检查**（`ldd`）：`TronAddressGen`（Qt 6 GUI）与 `TronAddressGen-cli` 均零 `libQt6Network` / `libcurl` / `libssl` / `libssh` 依赖。
  - **Windows PE 依赖检查**（GitHub Actions Run `#53057100242` `dumpbin /DEPENDENTS`）：`TronAddressGen.exe` 直接 Qt 依赖仅为 `Qt6Core` / `Qt6Gui` / `Qt6Widgets`，无 `Qt6Network` / `WINHTTP` / `WININET` / `WS2_32`，且 `OpenCL.dll` 位于延迟加载段。
- **密码学独立交叉验证**：
  - [`tests/test_suite.cpp`](../../tests/test_suite.cpp) 链接 **Bitcoin Core `libsecp256k1`** 验证 69 组私钥派生、压缩公钥解压及 `P0 + offset × G` 与 `secp256k1_ec_pubkey_tweak_add` 逐字节一致。
  - 链接 **OpenSSL 3 `libcrypto`** 验证 12 种输入长度的 SHA-256 逐字节一致。
  - 实测比对 Keccak-256 已知向量（`""` -> `c5d24601...`，区别于 NIST SHA3-256 `a7ffc6f8...`）与已知 TRON 主网地址。

---

## 6. 尚未消除的安全风险与使用边界（如实披露）

1. **主机内存与侧信道边界**：
   - `Secp256k1.cpp` 的标量乘与域运算为离线工具级通用实现，并非针对电磁/功耗/微架构 Cache 侧信道做过形式化恒定时间验证的硬件安全模块（HSM）。虽然 `SecretKey32` 在生命周期结束时立即清零，但在多租户共享物理主机或已被攻陷的操作系统上运行 `--keygen` 或 `--recover` 仍面临 root 内存转储/侧信道风险。
   - **缓解建议**：`--keygen` 与 `--recover` 务必在断网、单用户、可信的个人离线设备上执行；仅将 `base_pub.json` 放到 GPU 算力机。
2. **Windows 文件 ACL 精细化**：
   - Linux/macOS 已强制执行 POSIX `0600` 文件权限；Windows 侧通过 `CREATE_NEW` 禁止覆盖与独占写句柄，但未构建复杂的 Win32 DACL（依赖用户主目录默认 NTFS 属主 ACL）。建议 Windows 用户将密钥文件保存在当前用户的加密个人目录或离线加密 U 盘中。
3. **操作系统交换空间（Swap/休眠文件）**：
   - 进程未强制调用 `mlock()` 锁定所有内存页（避免无特权容器或受限 `RLIMIT_MEMLOCK` 下运行失败）。若离线主机启用了未加密 Swap，存在极低概率被换出到磁盘的风险。建议在无 Swap 或启用全盘加密的离线系统上执行阶段 1 与阶段 3。
4. **OpenCL 驱动与硬件可信性**：
   - 阶段 2 中 GPU 仅接触公钥 `P0` 与公开偏移量 `s`，即使不可信 GPU 恶意返回伪造结果，主机侧 CPU 独立复核与阶段 3 离线复核也会 100% 拦截；但不可信 GPU 可以拒绝服务或截留部分已找到的公开偏移量（由于缺少 `k0`，攻击者仍无法推导出最终私钥 `k`）。
5. **高价值账户治理**：
   - 无论靓号工具本身如何加固，大额资产地址在投入使用前仍强烈建议配置 TRON 链上多重签名（Multi-Sig）权限。
