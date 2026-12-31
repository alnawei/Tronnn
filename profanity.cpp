#include "ArgParser.hpp"
#include "CpuSearcher.hpp"
#include "CryptoSecure.hpp"
#include "KeyWorkflow.hpp"
#include "Mode.hpp"
#include "Secp256k1.hpp"
#include "SelfTest.hpp"
#include "TronAddress.hpp"
#include "help.hpp"

#ifndef TRON_NO_OPENCL
#include "Dispatcher.hpp"
#include "OpenCLUtils.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <csignal>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> g_signalStop{false};

void handleSignal(int) {
	g_signalStop.store(true, std::memory_order_relaxed);
}

#ifndef TRON_NO_OPENCL
cl_device_type parseDeviceTypeFilter(const std::string &s) {
	if (s == "gpu" || s == "GPU") return CL_DEVICE_TYPE_GPU;
	if (s == "cpu" || s == "CPU") return CL_DEVICE_TYPE_CPU;
	if (s == "all" || s == "ALL") return CL_DEVICE_TYPE_ALL;
	throw std::invalid_argument("Invalid --device-type '" + s + "' (expected gpu, cpu, or all)");
}

void printOpenCLDeviceList(const std::vector<ocl::DeviceInfo> &devices) {
	std::cout << "检测到的 OpenCL 计算设备 (" << devices.size() << "):\n";
	if (devices.empty()) {
		std::cout << "  (未发现匹配的 OpenCL 设备)\n";
		return;
	}
	for (const auto &d : devices) {
		std::cout << "  [" << d.index << "] " << ocl::deviceTypeToString(d.deviceType) << ": " << d.deviceName
		          << "\n      厂商=" << d.deviceVendor
		          << " | 平台=" << d.platformName
		          << "\n      驱动=" << d.driverVersion
		          << " | OpenCL=" << d.deviceVersion
		          << "\n      计算单元=" << d.computeUnits
		          << " | 显存/内存=" << (d.globalMemBytes / (1024ULL * 1024ULL)) << " MiB"
		          << " (单块上限=" << (d.maxMemAllocBytes / (1024ULL * 1024ULL)) << " MiB)"
		          << " | 最大工作组=" << d.maxWorkGroupSize;
		if (d.maxClockFreqMHz > 0) {
			std::cout << " | 频率=" << d.maxClockFreqMHz << " MHz";
		}
		if (d.hasPciTopology) {
			std::cout << " | PCI=" << d.pciBusId << ":" << d.pciSlotId;
		}
		std::cout << "\n";
	}
}

void printBenchmarkReport(const DispatchRunSummary &summary, const std::string &label) {
	std::cout << "\n=== OpenCL 基准测试结果" << (label.empty() ? "" : " (" + label + ")") << " ===\n";
	for (const auto &m : summary.perDevice) {
		std::cout << "  " << m.deviceType << "-" << m.deviceIndex << " (" << m.deviceName << "):\n"
		          << "    参数: work=" << m.tuning.worksizeLocal
		          << ", inverse-size=" << m.tuning.inverseSize
		          << ", inverse-multiple=" << m.tuning.inverseMultiple
		          << " (单轮批次=" << m.tuning.roundSize() << ", 缓存=" << (m.usedCache ? "命中" : "源码编译") << ")\n"
		          << "    初始化耗时 : " << std::fixed << std::setprecision(3) << m.initSeconds << " s\n"
		          << "    运行耗时   : " << m.elapsedSeconds << " s (完成 " << m.roundsCompleted << " 轮, 总计 " << m.totalHashes << " 次)\n"
		          << "    搜索速度   : " << Dispatcher::formatSpeed(m.hashesPerSecond) << "\n";
		if (m.avgInverseKernelMs > 0.0 || m.avgIterateKernelMs > 0.0) {
			std::cout << "    内核平均耗时: profanity_inverse=" << std::setprecision(3) << m.avgInverseKernelMs
			          << " ms, profanity_iterate_tron=" << m.avgIterateKernelMs << " ms\n";
		}
	}
	std::cout << "  总计吞吐量 : " << Dispatcher::formatSpeed(summary.totalHashesPerSecond)
	          << " (总计算量 " << summary.totalHashes << " 次, 总墙钟 " << std::fixed << std::setprecision(2)
	          << summary.elapsedSeconds << " s)\n";
}
#endif

} // namespace

int main(int argc, char **argv) {
	std::signal(SIGINT, handleSignal);
	std::signal(SIGTERM, handleSignal);

	try {
		ArgParser argp(argc, argv);

		// General / help / info / test
		bool bHelp = false;
		bool bSelfTest = false;
		bool bListDevices = false;

		// Stage 1: --keygen
		bool bKeygen = false;
		std::string keyOutPath;
		std::string pubOutPath;

		// Stage 2: public-key separated search (default) or explicit --unsafe-direct-key
		std::string publicKeyHex;
		std::string pubFilePath;
		bool bUnsafeDirectKey = false;

		// Stage 3: --recover
		bool bRecover = false;
		std::string keyFilePath;
		bool bKeyStdin = false;
		std::string recoverOffsetHex;
		std::string expectedAddress;
		std::string resultsFilePath;
		std::string exportKeyPath;
		bool bShowPrivateKey = false;

		// Matching options (preserving original flags!)
		std::string matchingInput;
		std::string directPrefix;
		std::string directSuffix;
		std::vector<std::string> directRules;
		uint32_t prefixCount = 0;
		uint32_t suffixCount = 6;
		bool bCaseInsensitive = false;
		bool bStrictAddress = false;
		uint64_t quitCount = 0;

		// Output & deprecated --post
		std::string outputFile;
		std::string deprecatedPostUrl;

		// Backend & device tuning options
		std::string backend = "auto";
		std::string deviceTypeStr = "gpu";
		std::vector<size_t> vDeviceSkipIndex;
		unsigned int cpuThreads = 0;
		size_t worksizeLocal = 64;
		size_t worksizeMax = 0;
		bool bNoCache = false;
		std::string cacheDir;
		size_t inverseSize = 255;
		size_t inverseMultiple = 16384;
		bool bAutoTune = false;
		bool bBenchmark = false;
		bool bBenchSweep = false;
		bool bProfile = false;
		double durationSeconds = 0.0;
		bool bQuiet = false;

		// Register switches (keeping exact short/long compatibility with original TronAddressGen)
		argp.addSwitch('h', "help", bHelp);
		argp.addSwitch('\0', "self-test", bSelfTest);
		argp.addSwitch('\0', "list-devices", bListDevices);

		argp.addSwitch('\0', "keygen", bKeygen);
		argp.addSwitch('\0', "key-out", keyOutPath);
		argp.addSwitch('\0', "pub-out", pubOutPath);

		argp.addSwitch('z', "public-key", publicKeyHex);
		argp.addSwitch('\0', "pub-file", pubFilePath);
		argp.addSwitch('\0', "unsafe-direct-key", bUnsafeDirectKey);

		argp.addSwitch('\0', "recover", bRecover);
		argp.addSwitch('\0', "key-file", keyFilePath);
		argp.addSwitch('\0', "key-stdin", bKeyStdin);
		argp.addSwitch('\0', "offset", recoverOffsetHex);
		argp.addSwitch('\0', "expected-address", expectedAddress);
		argp.addSwitch('\0', "results-file", resultsFilePath);
		argp.addSwitch('\0', "export-key", exportKeyPath);
		argp.addSwitch('\0', "show-private-key", bShowPrivateKey);

		argp.addSwitch('m', "matching", matchingInput);
		argp.addSwitch('\0', "prefix", directPrefix);
		argp.addSwitch('\0', "suffix", directSuffix);
		argp.addMultiSwitch('r', "rule", directRules);
		argp.addSwitch('b', "prefix-count", prefixCount);
		argp.addSwitch('e', "suffix-count", suffixCount);
		argp.addSwitch('\0', "case-insensitive", bCaseInsensitive);
		argp.addSwitch('\0', "strict-address", bStrictAddress);
		argp.addSwitch('q', "quit-count", quitCount);

		argp.addSwitch('o', "output", outputFile);
		argp.addSwitch('p', "post", deprecatedPostUrl);

		argp.addSwitch('\0', "backend", backend);
		argp.addSwitch('\0', "device-type", deviceTypeStr);
		argp.addMultiSwitch('s', "skip", vDeviceSkipIndex);
		argp.addSwitch('t', "threads", cpuThreads);
		argp.addSwitch('w', "work", worksizeLocal);
		argp.addSwitch('W', "work-max", worksizeMax);
		argp.addSwitch('n', "no-cache", bNoCache);
		argp.addSwitch('\0', "cache-dir", cacheDir);
		argp.addSwitch('i', "inverse-size", inverseSize);
		argp.addSwitch('I', "inverse-multiple", inverseMultiple);
		argp.addSwitch('\0', "auto-tune", bAutoTune);
		argp.addSwitch('\0', "benchmark", bBenchmark);
		argp.addSwitch('\0', "bench-sweep", bBenchSweep);
		argp.addSwitch('\0', "profile", bProfile);
		argp.addSwitch('d', "duration", durationSeconds);
		argp.addSwitch('\0', "quiet", bQuiet);

		if (!argp.parse()) {
			std::cerr << "Error: " << argp.lastError() << "\n"
			          << "Run with --help to view valid usage.\n";
			return 1;
		}

		if (argc <= 1 || bHelp) {
			std::cout << g_strHelp << "\n";
			return 0;
		}

		// Explicitly block legacy --post network exfiltration surface
		if (argp.wasProvided("post")) {
			std::cerr << "Security Error: --post 网络上报功能已被永久禁用！\n"
			          << "TronAddressGen 强制离线本地运行，禁止任何网络传输私钥或搜索结果。\n";
			return 1;
		}

		// Validate backend value
		if (backend != "auto" && backend != "opencl" && backend != "cpu") {
			std::cerr << "Error: invalid --backend '" << backend << "' (expected auto, opencl, or cpu).\n";
			return 1;
		}

		// Check mutually exclusive primary commands
		const int primaryCommands = (bKeygen ? 1 : 0) + (bRecover ? 1 : 0) + (bSelfTest ? 1 : 0) + (bListDevices ? 1 : 0);
		if (primaryCommands > 1) {
			std::cerr << "Error: --keygen, --recover, --self-test, and --list-devices are mutually exclusive.\n";
			return 1;
		}

		// Command: --list-devices
		if (bListDevices) {
			std::cout << "主机 CPU 逻辑核心数: " << std::max(1U, std::thread::hardware_concurrency()) << "\n";
			std::cout << "操作系统 CSPRNG    : " << tron::csprngBackendName() << "\n\n";
#ifndef TRON_NO_OPENCL
			const cl_device_type filter = argp.wasProvided("device-type")
				? parseDeviceTypeFilter(deviceTypeStr)
				: CL_DEVICE_TYPE_ALL;
			const auto devs = ocl::enumerateDevices(filter);
			printOpenCLDeviceList(devs);
#else
			std::cout << "OpenCL 支持: 未编译 (TRON_NO_OPENCL CPU-only build)\n";
#endif
			return 0;
		}

		// Command: --self-test
		if (bSelfTest) {
			tron::SelfTestOptions opts;
			opts.runOpenCL = (backend != "cpu");
			opts.allowCpuOpenCL = (deviceTypeStr == "all" || deviceTypeStr == "cpu");
			opts.verbose = !bQuiet;
			return tron::runSelfTest(opts);
		}

		// Command: --keygen (Stage 1)
		if (bKeygen) {
			return tron::runKeygenWorkflow(keyOutPath, pubOutPath, bShowPrivateKey);
		}

		// Command: --recover (Stage 3)
		if (bRecover) {
			return tron::runRecoverWorkflow(
				keyFilePath, bKeyStdin, recoverOffsetHex, expectedAddress,
				resultsFilePath, exportKeyPath, bShowPrivateKey);
		}

		// Validate numeric bounds for search / benchmark parameters
		if (inverseSize == 0 || inverseSize > 1024) {
			std::cerr << "Error: --inverse-size must be in [1, 1024].\n";
			return 1;
		}
		if (inverseMultiple == 0) {
			std::cerr << "Error: --inverse-multiple must be >= 1.\n";
			return 1;
		}
		if (static_cast<uint64_t>(inverseSize) * static_cast<uint64_t>(inverseMultiple) > tron::OFFSET_MAX_ROUND_SIZE) {
			std::cerr << "Error: --inverse-size * --inverse-multiple exceeds 2^32 addressing limit.\n";
			return 1;
		}
		if (durationSeconds < 0.0) {
			std::cerr << "Error: --duration cannot be negative.\n";
			return 1;
		}
		if (prefixCount > Mode::MAX_PREFIX_LEN) {
			std::cerr << "Error: --prefix-count cannot exceed " << Mode::MAX_PREFIX_LEN << ".\n";
			return 1;
		}
		if (suffixCount > Mode::MAX_SUFFIX_LEN) {
			std::cerr << "Error: --suffix-count cannot exceed " << Mode::MAX_SUFFIX_LEN << ".\n";
			return 1;
		}

		// Validate conflicting key-mode flags
		const bool hasPublicKeyArg = !publicKeyHex.empty() || !pubFilePath.empty();
		if (!publicKeyHex.empty() && !pubFilePath.empty()) {
			std::cerr << "Error: specify only one of --public-key or --pub-file.\n";
			return 1;
		}
		if (bUnsafeDirectKey && hasPublicKeyArg) {
			std::cerr << "Error: --unsafe-direct-key cannot be combined with --public-key / --pub-file.\n";
			return 1;
		}
		if (!bUnsafeDirectKey && !exportKeyPath.empty()) {
			std::cerr << "Error: --export-key is only for --recover or --unsafe-direct-key. "
			          << "In public-key search mode, use --output <hits.jsonl> and recover keys offline with --recover.\n";
			return 1;
		}

		// Build matching rules (benchmark mode defaults to a realistic 6-char suffix rule if none specified)
		Mode mode;
		std::vector<std::string> modeWarnings;
		const bool hasAnyRule = !matchingInput.empty() || !directPrefix.empty() || !directSuffix.empty() || !directRules.empty();
		if (!hasAnyRule) {
			if (bBenchmark) {
				ModeBuildOptions bo;
				bo.directSuffix = "888888";
				mode = Mode::build(bo);
			} else {
				std::cerr << "Error: no matching rules specified. Use --matching, --prefix, --suffix, or --rule.\n";
				return 1;
			}
		} else {
			ModeBuildOptions bo;
			bo.matchingInput = matchingInput;
			bo.directPrefix = directPrefix;
			bo.directSuffix = directSuffix;
			bo.directRules = directRules;
			bo.prefixCount = prefixCount;
			bo.suffixCount = suffixCount;
			bo.prefixCountSpecified = argp.wasProvided("prefix-count");
			bo.suffixCountSpecified = argp.wasProvided("suffix-count");
			bo.caseInsensitive = bCaseInsensitive;
			bo.strictAddressChecksum = bStrictAddress;
			mode = Mode::build(bo, &modeWarnings);
		}

		if (!bQuiet) {
			for (const auto &w : modeWarnings) {
				std::cerr << "[WARN] " << w << "\n";
			}
			if (mode.duplicatesRemoved > 0) {
				std::cout << "[INFO] 已自动去重 " << mode.duplicatesRemoved << " 条重复匹配规则。\n";
			}
		}

		// Resolve key separation mode (NON-BENCHMARK search requires explicit public-key OR explicit --unsafe-direct-key!)
		tron::SecpPoint basePub = tron::SECP256K1_G;
		std::string basePubHex = basePub.toHexUncompressed();
		if (!bBenchmark) {
			if (!bUnsafeDirectKey) {
				if (!hasPublicKeyArg) {
					std::cerr << "Security Notice: 默认已升级为【公钥搜索与私钥分离架构】，拒绝静默进入旧版直接私钥搜索流程！\n\n"
					          << "推荐安全用法（3 步，基础私钥永不进入 GPU）：\n"
					          << "  1. 离线生成基础密钥对：\n"
					          << "     ./TronAddressGen --keygen --key-out base_key.json --pub-out base_pub.json\n"
					          << "  2. 仅传公钥执行 GPU 搜索：\n"
					          << "     ./TronAddressGen --pub-file base_pub.json --suffix 888888 --quit-count 1 --output hits.jsonl\n"
					          << "  3. 本地离线还原并复核最终私钥：\n"
					          << "     ./TronAddressGen --recover --key-file base_key.json --results-file hits.jsonl --export-key final_keys.json\n\n"
					          << "若您确认处于完全可信的离线本机并希望使用旧版单阶段直接搜索兼容模式，请显式附加：\n"
					          << "     --unsafe-direct-key\n";
					return 2;
				}
				if (!pubFilePath.empty()) {
					const auto data = tron::loadPublicKeyFile(pubFilePath);
					basePub = data.publicKey;
					basePubHex = data.publicKeyHex;
				} else {
					std::string err;
					const auto pt = tron::parsePublicKeyHex(publicKeyHex, &err);
					if (!pt) {
						std::cerr << "Error: invalid --public-key: " << err << "\n";
						return 1;
					}
					basePub = *pt;
					basePubHex = pt->toHexUncompressed();
				}
			} else if (!bQuiet) {
				std::cerr << "[安全警告] 正在以显式兼容模式 (--unsafe-direct-key) 运行。\n"
				          << "           该模式虽已升级为 OS CSPRNG 且启用 CPU 独立复核，但仍建议生产大额资产使用 --keygen / --public-key / --recover 分离流程。\n";
			}
		}

		// Select compute backend & enumerate OpenCL devices
		bool useOpenCL = (backend == "opencl" || backend == "auto");
#ifdef TRON_NO_OPENCL
		if (backend == "opencl") {
			std::cerr << "Error: this binary was compiled without OpenCL support (TRON_NO_OPENCL).\n";
			return 1;
		}
		useOpenCL = false;
#else
		std::vector<ocl::DeviceInfo> activeDevices;
		if (useOpenCL) {
			const cl_device_type devFilter = parseDeviceTypeFilter(deviceTypeStr);
			const auto foundDevices = ocl::enumerateDevices(devFilter);

			for (size_t skipIdx : vDeviceSkipIndex) {
				if (skipIdx >= foundDevices.size()) {
					std::cerr << "Error: --skip " << skipIdx << " is out of range (found "
					          << foundDevices.size() << " OpenCL device(s)).\n";
					return 1;
				}
			}

			for (const auto &d : foundDevices) {
				if (std::find(vDeviceSkipIndex.begin(), vDeviceSkipIndex.end(), d.index) == vDeviceSkipIndex.end()) {
					activeDevices.push_back(d);
				}
			}

			if (activeDevices.empty()) {
				if (backend == "opencl") {
					std::cerr << "Error: no available OpenCL device found for --device-type " << deviceTypeStr
					          << " (use --list-devices to inspect or --backend cpu to run on CPU).\n";
					return 1;
				}
				if (!bQuiet) {
					std::cout << "[INFO] 未检测到可用 OpenCL GPU，自动回退至多线程 CPU 后端。\n";
				}
				useOpenCL = false;
			}
		}
#endif

		// Default benchmark duration if not specified
		if (bBenchmark && durationSeconds <= 0.0) {
			durationSeconds = 5.0;
		}

		// Execute on CPU backend
		if (!useOpenCL) {
			CpuSearchConfig cpuCfg;
			cpuCfg.mode = mode;
			cpuCfg.unsafeDirectKeyMode = bUnsafeDirectKey;
			cpuCfg.basePublicKey = basePub;
			cpuCfg.basePublicKeyHex = basePubHex;
			cpuCfg.threads = cpuThreads;
			cpuCfg.quitCount = bBenchmark ? 0 : quitCount;
			cpuCfg.durationSeconds = durationSeconds;
			cpuCfg.benchmarkMode = bBenchmark;
			cpuCfg.quiet = bQuiet;
			cpuCfg.outputFile = outputFile;
			cpuCfg.exportKeyFile = exportKeyPath;
			cpuCfg.showPrivateKey = bShowPrivateKey;

			CpuSearcher searcher(cpuCfg);
			const auto res = searcher.run(&g_signalStop);
			if (!res.errors.empty()) {
				for (const auto &e : res.errors) std::cerr << "Error: " << e << "\n";
				return 1;
			}
			if (bBenchmark || !bQuiet) {
				std::cout << "\n=== CPU 运行摘要 ===\n"
				          << "  线程数     : " << res.threadsUsed << "\n"
				          << "  总计算量   : " << res.totalHashes << " 次\n"
				          << "  运行耗时   : " << std::fixed << std::setprecision(2) << res.elapsedSeconds << " s\n"
				          << "  平均吞吐量 : " << std::setprecision(3) << (res.hashesPerSecond / 1000.0) << " KH/s\n";
				if (!bBenchmark) {
					std::cout << "  复核命中数 : " << res.verifiedHits << "\n";
				}
			}
			return 0;
		}

#ifndef TRON_NO_OPENCL
		if (!bQuiet) {
			printOpenCLDeviceList(activeDevices);
			std::cout << "\n";
		}

		// Benchmark sweep mode: compare multiple batch/workgroup configurations on the same hardware
		if (bBenchmark && bBenchSweep) {
			const bool hasCpuDev = (activeDevices[0].deviceType & CL_DEVICE_TYPE_CPU) != 0;
			std::vector<DeviceTuning> sweepConfigs;
			if (hasCpuDev) {
				sweepConfigs = {
					{0, 0, 64, 64},
					{0, 0, 128, 64},
					{0, 0, 255, 64},
					{64, 0, 255, 128},
				};
			} else {
				sweepConfigs = {
					{64, 0, 128, 4096},
					{64, 0, 255, 8192},
					{64, 0, 255, 16384},
					{128, 0, 255, 16384},
					{256, 0, 255, 16384},
				};
			}

			for (const auto &t : sweepConfigs) {
				std::vector<DeviceTuning> perDev(activeDevices.size(), t);
				DispatchConfig cfg;
				cfg.mode = mode;
				cfg.unsafeDirectKeyMode = false;
				cfg.basePublicKey = basePub;
				cfg.basePublicKeyHex = basePubHex;
				cfg.benchmarkMode = true;
				cfg.enableProfiling = true;
				cfg.durationSeconds = durationSeconds;
				cfg.useCache = !bNoCache;
				cfg.cacheDir = cacheDir;
				cfg.quiet = bQuiet;

				Dispatcher disp(activeDevices, perDev, cfg);
				const auto sum = disp.run(&g_signalStop);
				if (!sum.errors.empty()) {
					for (const auto &e : sum.errors) std::cerr << "[WARN] " << e << "\n";
					continue;
				}
				std::ostringstream lbl;
				lbl << "work=" << t.worksizeLocal << ", i=" << t.inverseSize << ", I=" << t.inverseMultiple;
				printBenchmarkReport(sum, lbl.str());
				if (g_signalStop.load()) break;
			}
			return 0;
		}

		// Determine per-device tuning (auto-tune or CLI defaults)
		std::vector<DeviceTuning> tunings;
		if (bAutoTune) {
			tunings = Dispatcher::autoTuneDevices(activeDevices, mode, !bNoCache, cacheDir, 1.5, bQuiet);
		} else {
			for (const auto &d : activeDevices) {
				DeviceTuning t;
				t.worksizeLocal = worksizeLocal;
				t.worksizeMax = worksizeMax;
				t.inverseSize = inverseSize;
				// If user didn't explicitly pass -I and we're running on an OpenCL CPU device, pick a safe default batch
				if (!argp.wasProvided("inverse-multiple") && (d.deviceType & CL_DEVICE_TYPE_CPU)) {
					t.inverseMultiple = 64;
					if (!argp.wasProvided("work")) t.worksizeLocal = 0;
				} else {
					t.inverseMultiple = inverseMultiple;
				}
				tunings.push_back(t);
			}
		}

		DispatchConfig dcfg;
		dcfg.mode = mode;
		dcfg.unsafeDirectKeyMode = bUnsafeDirectKey;
		dcfg.basePublicKey = basePub;
		dcfg.basePublicKeyHex = basePubHex;
		dcfg.quitCount = bBenchmark ? 0 : quitCount;
		dcfg.durationSeconds = durationSeconds;
		dcfg.benchmarkMode = bBenchmark;
		dcfg.enableProfiling = bProfile || bBenchmark;
		dcfg.quiet = bQuiet;
		dcfg.useCache = !bNoCache;
		dcfg.cacheDir = cacheDir;
		dcfg.outputFile = outputFile;
		dcfg.exportKeyFile = exportKeyPath;
		dcfg.showPrivateKey = bShowPrivateKey;

		Dispatcher dispatcher(activeDevices, tunings, dcfg);
		const auto summary = dispatcher.run(&g_signalStop);

		if (!summary.errors.empty() || summary.verificationFailures > 0) {
			for (const auto &e : summary.errors) {
				std::cerr << "Error: " << e << "\n";
			}
			return 1;
		}

		if (bBenchmark) {
			printBenchmarkReport(summary, "");
		} else if (!bQuiet) {
			std::cout << "\n搜索结束: 复核命中=" << summary.verifiedHits
			          << ", 总计算量=" << summary.totalHashes
			          << ", 平均总速=" << Dispatcher::formatSpeed(summary.totalHashesPerSecond)
			          << ", 耗时=" << std::fixed << std::setprecision(2) << summary.elapsedSeconds << "s\n";
			if (summary.droppedHits > 0) {
				std::cout << "  提示: 单轮缓冲区溢出未记录命中数=" << summary.droppedHits << "\n";
			}
			if (!bUnsafeDirectKey && summary.verifiedHits > 0) {
				std::cout << "  下一步（本地离线还原最终私钥）：\n"
				          << "    ./TronAddressGen --recover --key-file <base_key.json> "
				          << (outputFile.empty() ? "--offset <OFFSET> --expected-address <ADDR>" : ("--results-file " + outputFile))
				          << " --export-key final_keys.json\n";
			}
		}
		return 0;
#endif
	} catch (const std::exception &e) {
		std::cerr << "Error: " << e.what() << "\n";
		return 1;
	} catch (...) {
		std::cerr << "Error: unknown fatal exception occurred.\n";
		return 1;
	}
}
