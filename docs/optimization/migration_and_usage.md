# TronAddressGen 迁移与使用指南 (`migration_and_usage.md`)

## 1. 新版本核心变化与参数兼容性

新版本完整保留了原有主要命令行参数与 TRON 靓号搜索能力，并将默认安全基线升级为**三阶段公私钥分离模式**。

### 新旧参数对照表

| 旧版参数 | 新版兼容性与行为说明 |
| --- | --- |
| `-h, --help` | 完整保留，输出更新后的中文完整用法说明 |
| `-m, --matching <arg>` | 完整保留（支持单条 34 位 TRON 地址、34 位模板、20 位模板、规则文件），新增 CRLF/LF/BOM/注释/空行/去重/Base58 检验与 `PREFIX:SUFFIX` 行格式 |
| `-b, --prefix-count <0..10>` | 完整保留，严格校验 `[0, 10]` 且拒绝负数与非法字符 |
| `-e, --suffix-count <0..10>` | 完整保留，**修复原版 10 位后缀漏检第 10 位的缺陷**，现 1–10 位全准确 |
| `-q, --quit-count <N>` | 完整保留，**修复原版最多 120 条即退出的限制**，`0` 为真正无限持续运行，支持任意正整数 |
| `-s, --skip <idx>` | 完整保留（可重复），增加越界索引严格检查 |
| `-w, --work <size>` | 完整保留，支持 `0` 自动交由驱动决定；无效值自动回退 |
| `-W, --work-max <size>` | 完整保留 |
| `-i, --inverse-size <1..1024>` | 完整保留，增加 `[1, 1024]` 范围校验防止私有栈溢出或除零 |
| `-I, --inverse-multiple <N>` | 完整保留，增加总批次 `<= 2^32` 与显存容量安全检查 |
| `-n, --no-cache` | 完整保留，缓存已升级为内容寻址并支持损坏自动回退 |
| `-o, --output <file>` | 在公私钥分离模式下写入安全公开 JSONL（仅地址/偏移量/基础公钥，不含私钥）；不再默认写入明文私钥 |
| `-p, --post <url>` | **已永久禁用**：出于离线安全原则，传入该参数会直接报错退出 |
| *(无公钥参数直接搜索)* | **安全变更**：默认拒绝静默进入直接私钥搜索并提示三阶段流程；如确需旧版单阶段模式须显式加 `--unsafe-direct-key` |

### 新增核心参数

- **三阶段密钥分离**：`--keygen`、`--key-out`、`--pub-out`、`--public-key` (`-z`)、`--pub-file`、`--recover`、`--key-file`、`--key-stdin`、`--offset`、`--expected-address`、`--results-file`、`--export-key`、`--show-private-key`、`--unsafe-direct-key`
- **灵活规则匹配**：`--prefix`、`--suffix`、`--rule` (`-r`，可重复)、`--case-insensitive`、`--strict-address`
- **硬件/后端/调优/测试**：`--backend <auto|opencl|cpu>`、`--device-type <gpu|cpu|all>`、`--list-devices`、`--threads` (`-t`)、`--cache-dir`、`--auto-tune`、`--benchmark`、`--bench-sweep`、`--profile`、`--duration` (`-d`)、`--self-test`、`--quiet`

---

## 2. 推荐三阶段安全使用流程

### 第一阶段：在可信离线本地生成基础密钥 (`--keygen`)

```bash
./build/TronAddressGen --keygen --key-out base_key.json --pub-out base_pub.json
```

- `base_key.json`：包含基础私钥 `k0`、对应公钥 `P0` 与基础地址 `A0`。POSIX 下自动设置 `0600` 权限，若文件已存在会直接报错拒绝覆盖。**请仅保存在离线可信环境，切勿上传或拷贝至 GPU 服务器。**
- `base_pub.json`：仅包含 `public_key` (`P0`) 与 `base_address` (`A0`)，**不含任何私钥**，可安全传输至 GPU 算力机。
- 终端默认隐藏完整私钥（显示 `<REDACTED:64 chars>`）；仅当显式附加 `--show-private-key` 时才会打印。

### 第二阶段：在 GPU（或 CPU）机器上执行公钥搜索

仅使用 `base_pub.json` 或 128 位十六进制公钥 `P0`：

```bash
# 示例 A：搜索 6 位后缀 "888888"，命中 1 条后自动停止并写入 hits.jsonl
./build/TronAddressGen --pub-file base_pub.json --suffix 888888 --quit-count 1 --output hits.jsonl

# 示例 B：单规则前缀 AND 后缀组合（前缀长度与后缀长度均支持最高 10 位）
./build/TronAddressGen --pub-file base_pub.json --prefix TAAA --suffix 888888 --quit-count 1 --output hits.jsonl

# 示例 C：多规则并行（多规则间为 OR，单规则内为前缀 AND 后缀）
./build/TronAddressGen --pub-file base_pub.json --rule TA8:888888 --rule TM9:999999 --quit-count 5 --output hits.jsonl

# 示例 D：兼容旧版 --matching 规则文件（支持 CRLF/LF、# 注释、空行、自动去重）
./build/TronAddressGen --pub-file base_pub.json --matching rules.txt --prefix-count 2 --suffix-count 6 --quit-count 3 --output hits.jsonl

# 示例 E：多 GPU 控制（跳过 1 号卡）+ 自动实测调优
./build/TronAddressGen --pub-file base_pub.json --suffix 888888 --skip 1 --auto-tune --output hits.jsonl

# 示例 F：无 GPU 环境使用多线程 CPU 后端
./build/TronAddressGen --pub-file base_pub.json --backend cpu --threads 4 --suffix 8888 --quit-count 1 --output hits.jsonl
```

每条命中在输出前均自动通过 CPU 独立复核（`P0 + offset × G`），`hits.jsonl` 每行记录一条公开 JSON：
```json
{"version":1,"address":"T...888888","hash20":"...","offset_hex":"0000...","base_public_key":"...","rule_index":0,"rule":"suffix=888888","device":"GPU-0","elapsed_s":12,"cpu_verified":true}
```

### 第三阶段：在可信离线环境还原并独立验证最终私钥 (`--recover`)

将 `hits.jsonl` 拷回离线机器：

```bash
# 先仅做离线校验（默认不输出、不落盘明文私钥）
./build/TronAddressGen --recover --key-file base_key.json --results-file hits.jsonl

# 确认地址无误后，显式导出最终私钥文件（0600 权限，禁止覆盖已有文件）
./build/TronAddressGen --recover --key-file base_key.json --results-file hits.jsonl --export-key final_keys.json
```

单条偏移量还原（支持 `--key-stdin` 从管道读入基础私钥，避免出现在 `ps` 进程列表和 shell 历史中）：

```bash
./build/TronAddressGen --recover \
  --key-file base_key.json \
  --offset 0000000000000000... \
  --expected-address T...888888 \
  --export-key single_final_key.json
```

> 若 `--expected-address` 与 `(k0 + offset) mod n` 独立派生出的 TRON 地址存在任何差异，程序会立即报错退出且**拒绝生成导出文件**。

---

## 3. 旧版单阶段兼容模式（仅限完全可信离线本机）

```bash
./build/TronAddressGen --unsafe-direct-key \
  --matching TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D \
  --prefix-count 2 --suffix-count 6 --quit-count 1 \
  --export-key direct_keys.json
```

- 仍强制使用操作系统级 CSPRNG 与 CPU 独立复核。
- 终端默认脱敏隐藏私钥；必须显式指定 `--export-key` 才会安全落盘（`0600`、禁止覆盖）。

---

## 4. 规则文件格式说明 (`--matching <file>`)

支持以下行格式混排（自动兼容 UTF-8 BOM、Windows CRLF `\r\n`、Unix LF `\n`，自动忽略空行与 `#` / `//` 注释，自动去除重复规则，最多 256 条）：

```text
# 1) 真实 34 位 TRON 地址（配合 --prefix-count 与 --suffix-count 提取前后缀）
TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D

# 2) 34 位靓号模板（默认警告校验和并按模板解析；传 --strict-address 时严格拒收）
TUvvo588wF97jjiBb1Hsqao2ZfhdMrMiHa

# 3) 明确 PREFIX:SUFFIX 格式（独立于 --prefix-count/--suffix-count）
TA8:888888
:MrMiHa
TAAA:

# 4) 旧版 20 位紧凑格式（前 10 位前缀 + 后 10 位后缀）
TMVQGm1qAQYrLXuHK2HC
```

> **注意**：波场主网地址范围为 `T9yD14Nj9j7xAB4dbGeiX9h8unkKHxuWwb` 至 `TYsbWxNnyTgsZaTFaue9hqpxkU3Fkco94a`。超出该区间的数学不可达前缀（如 `T111`、`T999`、`TZaa`）以及非 Base58 字符（`0`、`O`、`I`、`l`）会在启动时立即报错提示，避免白白消耗 GPU 算力。

---

## 5. 编译、自检与部署方式

### Linux (GCC 13 / Clang 18)
```bash
sudo apt-get install -y cmake g++ opencl-headers ocl-icd-opencl-dev
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/TronAddressGen --self-test
```

### 纯 CPU 无 OpenCL 环境编译
```bash
cmake -B build-cpu -DTRON_ENABLE_OPENCL=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-cpu -j
./build-cpu/TronAddressGen --self-test
```

### macOS
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/TronAddressGen --self-test
```

### Windows (Visual Studio 2022 / CMake)
- 打开 `TronAddressGen.sln` 选择 `Release | x64` 生成，或执行 `cmake -B build -A x64 && cmake --build build --config Release`。
- 无需额外安装 OpenSSL 或 libcurl；随机源直接调用 Windows 系统 `bcrypt.lib` (`BCryptGenRandom`)。
