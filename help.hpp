#ifndef HPP_HELP
#define HPP_HELP

#include <string>

const std::string g_strHelp = R"(
TronAddressGen - TRON (波场) 安全高性能靓号地址生成器 (OpenCL GPU / 多线程 CPU)

用法: ./TronAddressGen [模式与选项]

一、推荐三阶段安全流程（私钥不出本地、GPU 仅接触公钥）:
  阶段 1（离线生成基础密钥对 k0 / P0）:
    --keygen                    使用操作系统 CSPRNG 生成基础密钥对
    --key-out <file>            保存基础私钥文件 (权限 0600，禁止覆盖已有文件)
    --pub-out <file>            保存基础公钥文件 (无私钥，可安全拷贝到 GPU 机器)

  阶段 2（GPU / CPU 公钥搜索，仅输出命中地址与公开偏移量 s）:
    --public-key <hex>          基础公钥 P0 (128位未压缩 / 130位04前缀 / 66位压缩)
    --pub-file <file>           从 --pub-out 生成的公钥文件加载 P0
    --output <file>             将命中记录（仅公钥/地址/偏移量）追加保存为 JSONL 文件

  阶段 3（可信离线环境还原并独立复核最终私钥 k = (k0 + s) mod n）:
    --recover                   离线还原最终私钥并独立派生验证 TRON 地址一致性
    --key-file <file>           基础私钥文件 (由 --keygen --key-out 生成)
    --key-stdin                 从标准输入读取基础私钥（避免出现在命令行历史与进程列表）
    --offset <hex>              单条命中偏移量 (64位十六进制)
    --expected-address <T...>   预期命中的 TRON 地址（不一致时拒绝导出）
    --results-file <file>       批量还原阶段 2 输出的 JSONL 结果文件
    --export-key <file>         显式导出复核通过的最终私钥 (0600 权限，禁止覆盖)
    --show-private-key          显式在终端显示私钥（默认隐藏，请谨慎使用）

二、匹配规则配置（单规则内 前缀 AND 后缀；多规则间 OR）:
    -m, --matching <arg>        匹配单个 34 位 TRON 地址、模板、PREFIX:SUFFIX 或规则文件
    --prefix <Base58>           指定地址前缀 (须以 'T' 开头，最长 10 位)
    --suffix <Base58>           指定地址后缀 (合法 Base58 字符，最长 10 位)
    --rule <PREFIX:SUFFIX>      可重复指定多条规则，如 --rule TA8:8888 --rule :MrMiHa
    -b, --prefix-count <0..10>  对 --matching 生效的最小前缀长度，默认 0
    -e, --suffix-count <0..10>  对 --matching 生效的最小后缀长度，默认 6
    --case-insensitive          启用字母不区分大小写匹配（默认严格区分大小写）
    --strict-address            对 --matching 中的 34 位地址强制校验 Base58Check 校验和
    -q, --quit-count <N>        命中并复核通过 N 条后退出 (0 = 持续运行，默认 0)

三、设备、后端与性能调优:
    --backend <auto|opencl|cpu> 计算后端选择，默认 auto（有 GPU 用 OpenCL，否则回退 CPU）
    --device-type <gpu|cpu|all> OpenCL 枚举设备类型，默认 gpu
    --list-devices              列出所有检测到的 OpenCL 硬件设备与 CPU 核心信息
    -s, --skip <index>          跳过指定索引的 OpenCL 设备（可重复）
    --threads <N>               CPU 后端工作线程数（默认自动检测逻辑核心数）
    -w, --work <size>           OpenCL 本地工作组大小（0 = 由驱动自动决定，默认 64）
    -W, --work-max <size>       单次内核分派最大工作项数（0 = 自动）
    -i, --inverse-size <1..1024> 批量模逆宽度，默认 255
    -I, --inverse-multiple <N>  批量模逆并发组数，默认 16384
    -n, --no-cache              禁用 OpenCL 二进制内核缓存
    --cache-dir <dir>           OpenCL 内核缓存目录（默认 .tronaddressgen_cache）
    --auto-tune                 实测候选工作组与批次参数，为每张设备自动选优
    --benchmark                 运行独立性能基准测试（展示初始化耗时、核函数耗时与吞吐量）
    --bench-sweep               在基准测试中对比多组批次/工作组参数性能
    --duration <seconds>        限制运行/基准测试时长（秒）

四、自检与兼容模式:
    --self-test                 运行内置密码学、匹配规则与 CPU/GPU 交叉验证自检
    --unsafe-direct-key         显式启用旧版单阶段直接私钥搜索兼容模式（仍强制 OS CSPRNG
                                与 CPU 复核，默认隐藏私钥；不建议在不可信 GPU 机器使用）
    -h, --help                  显示本帮助信息

示例:
  1) 内置自检:
     ./TronAddressGen --self-test
  2) 三阶段安全搜索（推荐）:
     ./TronAddressGen --keygen --key-out base_key.json --pub-out base_pub.json
     ./TronAddressGen --pub-file base_pub.json --suffix 888888 --quit-count 1 --output hits.jsonl
     ./TronAddressGen --recover --key-file base_key.json --results-file hits.jsonl --export-key final_keys.json
  3) 多规则前缀+后缀组合搜索:
     ./TronAddressGen --pub-file base_pub.json --rule TA8:888888 --rule TM9:999999 --quit-count 5
  4) 性能基准测试与自动调优:
     ./TronAddressGen --benchmark --bench-sweep --duration 5
     ./TronAddressGen --pub-file base_pub.json --suffix 888888 --auto-tune

安全声明:
  本程序完全离线本地运行，不包含任何网络请求、遥测或私钥上传逻辑（旧版 --post 已被禁用）。
  使用生成的地址存储资产前，请务必离线验证私钥与地址一致并配置 TRON 多签权限。
)";

#endif /* HPP_HELP */
