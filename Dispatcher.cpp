#ifndef TRON_NO_OPENCL

#include "Dispatcher.hpp"
#include "CryptoSecure.hpp"
#include "TronAddress.hpp"
#include "kernel_keccak.hpp"
#include "kernel_profanity.hpp"
#include "kernel_sha256.hpp"
#include "precomp.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace {

cl_ulong4 toClUlong4(const std::array<uint64_t, 4> &lanes) noexcept {
	cl_ulong4 r{};
	r.s[0] = lanes[0];
	r.s[1] = lanes[1];
	r.s[2] = lanes[2];
	r.s[3] = lanes[3];
	return r;
}

cl_ulong4 uint256ToClUlong4(const tron::Uint256 &v) noexcept {
	cl_ulong4 r{};
	r.s[0] = v.d[0];
	r.s[1] = v.d[1];
	r.s[2] = v.d[2];
	r.s[3] = v.d[3];
	return r;
}

void enqueueChunked(
	cl_command_queue queue,
	cl_kernel kernel,
	size_t totalGlobal,
	size_t worksizeMax,
	size_t &worksizeLocal,
	size_t deviceIndex,
	bool quiet,
	cl_event *lastEventOut = nullptr) {
	const size_t maxChunk = (worksizeMax == 0) ? totalGlobal : worksizeMax;
	size_t offset = 0;
	while (offset < totalGlobal) {
		const size_t runSize = std::min(totalGlobal - offset, maxChunk);
		const bool isLast = (offset + runSize >= totalGlobal);
		cl_event *evPtr = (isLast ? lastEventOut : nullptr);

		size_t localUse = worksizeLocal;
		if (localUse > 0 && (runSize % localUse) != 0) {
			localUse = 0;
		}
		const size_t *pLocal = (localUse == 0) ? nullptr : &localUse;
		const size_t *pOffset = (offset == 0) ? nullptr : &offset;

		cl_int res = clEnqueueNDRangeKernel(queue, kernel, 1, pOffset, &runSize, pLocal, 0, nullptr, evPtr);
		if ((res == CL_INVALID_WORK_GROUP_SIZE || res == CL_INVALID_WORK_ITEM_SIZE) && worksizeLocal != 0) {
			if (!quiet) {
				std::cerr << "\n[WARN] 设备 #" << deviceIndex << " 不支持 local work size=" << worksizeLocal
				          << "，已自动回退为驱动默认工作组大小。\n";
			}
			worksizeLocal = 0;
			res = clEnqueueNDRangeKernel(queue, kernel, 1, pOffset, &runSize, nullptr, 0, nullptr, evPtr);
		}
		ocl::OpenCLException::throwIfError("clEnqueueNDRangeKernel failed", res);
		offset += runSize;
	}
}

std::string buildOptionsForTuning(const DeviceTuning &tuning) {
	std::ostringstream ss;
	ss << "-D PROFANITY_INVERSE_SIZE=" << tuning.inverseSize
	   << " -D PROFANITY_HIT_CAPACITY=" << PROFANITY_HIT_CAPACITY;
	return ss.str();
}

// Validates that the 3 large scratch buffers fit safely inside device global memory and max alloc size.
bool tuningFitsDevice(const ocl::DeviceInfo &dev, const DeviceTuning &tuning, std::string *reasonOut = nullptr) {
	if (tuning.inverseSize == 0 || tuning.inverseSize > 1024) {
		if (reasonOut) *reasonOut = "inverse-size must be in [1, 1024]";
		return false;
	}
	if (tuning.inverseMultiple == 0) {
		if (reasonOut) *reasonOut = "inverse-multiple must be >= 1";
		return false;
	}
	const uint64_t roundSize = static_cast<uint64_t>(tuning.inverseSize) * static_cast<uint64_t>(tuning.inverseMultiple);
	if (roundSize > tron::OFFSET_MAX_ROUND_SIZE) {
		if (reasonOut) *reasonOut = "inverse-size * inverse-multiple exceeds 2^32 offset addressing range";
		return false;
	}
	const uint64_t singleBufBytes = roundSize * sizeof(mp_number);
	const uint64_t totalScratchBytes = singleBufBytes * 3ULL + sizeof(g_precomp) + 64ULL * 1024ULL;

	if (dev.maxMemAllocBytes > 0 && singleBufBytes > dev.maxMemAllocBytes) {
		if (reasonOut) *reasonOut = "single scratch buffer exceeds CL_DEVICE_MAX_MEM_ALLOC_SIZE";
		return false;
	}
	if (dev.globalMemBytes > 0 && totalScratchBytes > (dev.globalMemBytes * 85ULL) / 100ULL) {
		if (reasonOut) *reasonOut = "total scratch buffers exceed 85% of device global memory";
		return false;
	}
	return true;
}

} // namespace

std::string Dispatcher::fullKernelSource() {
	return kernel_keccak + "\n" + kernel_sha256 + "\n" + kernel_profanity;
}

std::string Dispatcher::formatSpeed(double f) {
	static const char *units[] = {"H/s", "KH/s", "MH/s", "GH/s", "TH/s"};
	size_t index = 0;
	while (f >= 1000.0 && index < 4) {
		f /= 1000.0;
		++index;
	}
	std::ostringstream ss;
	ss << std::fixed << std::setprecision(3) << f << " " << units[index];
	return ss.str();
}

Dispatcher::Dispatcher(
	const std::vector<ocl::DeviceInfo> &devices,
	const std::vector<DeviceTuning> &tunings,
	DispatchConfig config)
	: m_devices(devices),
	  m_tunings(tunings),
	  m_config(std::move(config)) {
	if (m_devices.empty()) {
		throw std::invalid_argument("Dispatcher requires at least one OpenCL device");
	}
	if (m_tunings.size() != m_devices.size()) {
		throw std::invalid_argument("Dispatcher device tuning count must match device count");
	}
	if (!m_config.unsafeDirectKeyMode && !tron::isOnCurve(m_config.basePublicKey)) {
		throw std::invalid_argument("Dispatcher public-key mode requires a valid secp256k1 point P0");
	}
	if (m_config.mode.empty()) {
		throw std::invalid_argument("Dispatcher requires at least one matching rule");
	}
	for (size_t i = 0; i < m_devices.size(); ++i) {
		if (m_devices[i].index >= tron::OFFSET_MAX_DEVICES) {
			throw std::invalid_argument("Device index exceeds maximum offset partition slots");
		}
		std::string reason;
		if (!tuningFitsDevice(m_devices[i], m_tunings[i], &reason)) {
			throw std::invalid_argument(
				"Invalid tuning for device #" + std::to_string(m_devices[i].index) + ": " + reason);
		}
	}
}

void Dispatcher::runDeviceWorker(
	size_t slot,
	const ocl::DeviceInfo &devInfo,
	const DeviceTuning &tuningIn,
	std::atomic<bool> &stopFlag,
	std::atomic<bool> *externalPause,
	std::atomic<uint64_t> &totalVerifiedHits,
	std::atomic<uint64_t> &totalVerificationFailures,
	std::atomic<uint64_t> &totalDroppedHits,
	std::vector<std::atomic<uint64_t>> &deviceCounters,
	std::vector<std::atomic<int>> &deviceStates,
	std::vector<DeviceBenchmarkMetrics> &deviceMetrics,
	std::atomic<size_t> &readyWorkers,
	std::atomic<size_t> &finishedWorkers,
	std::condition_variable &readyCv,
	std::mutex &sharedMutex,
	std::vector<tron::SearchHitRecord> &collectedHits,
	std::vector<tron::RecoveredKeyRecord> &directModeKeys,
	std::vector<std::string> &errors,
	std::chrono::steady_clock::time_point globalStart) {
	deviceStates[slot].store(static_cast<int>(DeviceRunState::Initializing), std::memory_order_relaxed);
	DeviceTuning tuning = tuningIn;
	DeviceBenchmarkMetrics metrics;
	metrics.deviceIndex = devInfo.index;
	metrics.deviceName = devInfo.deviceName;
	metrics.deviceType = ocl::deviceTypeToString(devInfo.deviceType);
	metrics.computeUnits = devInfo.computeUnits;
	metrics.globalMemBytes = devInfo.globalMemBytes;
	metrics.tuning = tuning;

	// Hold private seed securely in legacy direct mode so it is wiped on scope exit
	tron::SecretKey32 legacyPrivateSeed;
	std::array<uint64_t, 4> seedLanes{{0, 0, 0, 0}};

	try {
		const auto initStart = std::chrono::steady_clock::now();

		// 1. Create per-device RAII context, queue, and program.
		//    Serialize OpenCL program compilation & release across worker threads:
		//    - Identical GPUs reuse the freshly written cache immediately instead of compiling N times in parallel.
		//    - Avoids OpenCL runtime/driver compiler & dlhandle cache races (e.g. PoCL 5.0 multi-device).
		static std::mutex s_oclLifecycleMutex;
		ocl::ContextHandle ctx;
		ocl::CommandQueueHandle queue;
		ocl::ProgramHandle program;
		ocl::KernelHandle kernelInit;
		ocl::KernelHandle kernelInverse;
		ocl::KernelHandle kernelIterate;

		// Ensure RAII teardown of program/kernels/queue/context also runs serialized when exiting scope
		struct ScopedLifecycleTeardown {
			std::mutex &mtx;
			ocl::KernelHandle &k1, &k2, &k3;
			ocl::ProgramHandle &prog;
			ocl::CommandQueueHandle &q;
			ocl::ContextHandle &c;
			~ScopedLifecycleTeardown() noexcept {
				std::lock_guard<std::mutex> lk(mtx);
				k3.reset();
				k2.reset();
				k1.reset();
				prog.reset();
				q.reset();
				c.reset();
			}
		} lifecycleGuard{s_oclLifecycleMutex, kernelInit, kernelInverse, kernelIterate, program, queue, ctx};

		bool usedCache = false;
		std::string cacheWarn;
		{
			std::lock_guard<std::mutex> lk(s_oclLifecycleMutex);
			ctx = ocl::createDeviceContext(devInfo.deviceId);
			const bool profiling = m_config.enableProfiling || m_config.benchmarkMode;
			queue = ocl::createCommandQueue(ctx.get(), devInfo.deviceId, profiling);

			const std::string source = fullKernelSource();
			const std::string buildOpts = buildOptionsForTuning(tuning);
			program = ocl::buildProgramWithCache(
				ctx.get(),
				devInfo,
				KERNEL_PROFANITY_VERSION,
				source,
				buildOpts,
				m_config.useCache,
				m_config.cacheDir,
				&usedCache,
				&cacheWarn);

			// 2. Create RAII kernels
			kernelInit = ocl::createKernel(
				program.get(),
				m_config.unsafeDirectKeyMode ? "profanity_init_direct" : "profanity_init_pubkey");
			kernelInverse = ocl::createKernel(program.get(), "profanity_inverse");
			kernelIterate = ocl::createKernel(program.get(), "profanity_iterate_tron");
		}
		const bool profiling = m_config.enableProfiling || m_config.benchmarkMode;
		metrics.usedCache = usedCache;
		if (!cacheWarn.empty() && !m_config.quiet) {
			std::lock_guard<std::mutex> lk(sharedMutex);
			std::cerr << "[WARN] " << cacheWarn << "\n";
		}

		// 3. Allocate RAII GPU buffers
		const size_t size = tuning.roundSize();
		const size_t worksizeMax = (tuning.worksizeMax == 0) ? size : tuning.worksizeMax;
		const std::vector<tron_rule_gpu> gpuRules = m_config.mode.toGpuRules();
		constexpr size_t RESULT_SLOTS = PROFANITY_HIT_CAPACITY + 1;

		CLMemory<point> memPrecomp(
			ctx.get(), queue.get(), CL_MEM_READ_ONLY | CL_MEM_HOST_WRITE_ONLY,
			sizeof(g_precomp), g_precomp, "precomp");
		CLMemory<mp_number> memPointsDeltaX(
			ctx.get(), queue.get(), CL_MEM_READ_WRITE | CL_MEM_HOST_NO_ACCESS,
			size, true, "pointsDeltaX");
		CLMemory<mp_number> memInverse(
			ctx.get(), queue.get(), CL_MEM_READ_WRITE | CL_MEM_HOST_NO_ACCESS,
			size, true, "inversed");
		CLMemory<mp_number> memPrevLambda(
			ctx.get(), queue.get(), CL_MEM_READ_WRITE | CL_MEM_HOST_NO_ACCESS,
			size, true, "prevLambda");
		CLMemory<result> memResult(
			ctx.get(), queue.get(), CL_MEM_READ_WRITE,
			RESULT_SLOTS, false, "result");
		CLMemory<tron_rule_gpu> memRules(
			ctx.get(), queue.get(), CL_MEM_READ_ONLY | CL_MEM_HOST_WRITE_ONLY,
			gpuRules.size(), false, "rules");

		for (size_t i = 0; i < gpuRules.size(); ++i) {
			memRules[i] = gpuRules[i];
		}
		std::memset(memResult.data(), 0, memResult.size());

		memPrecomp.write(true);
		memRules.write(true);
		memResult.write(true);

		// 4. Generate collision-free seed
		if (m_config.selfTestSeedOverride.has_value()) {
			seedLanes = *m_config.selfTestSeedOverride;
			seedLanes[3] = (static_cast<uint64_t>(devInfo.index) << tron::OFFSET_ID_BITS);
		} else if (m_config.unsafeDirectKeyMode) {
			// Legacy compatibility mode: still uses OS CSPRNG + rejection sampling + disjoint device slot!
			// Top 16 bits zeroed so seed + round + (id << 192) < 2^240 < n and devices never collide.
			seedLanes = tron::generateDeviceOffsetSeed(static_cast<uint32_t>(devInfo.index));
			tron::Uint256 seedU256{{seedLanes[0], seedLanes[1], seedLanes[2], seedLanes[3]}};
			legacyPrivateSeed.bytes = seedU256.toBeBytes();
			tron::secureZero(&seedU256, sizeof(seedU256));
		} else {
			// Secure default mode: public offset seed (base private key NEVER exists in this process!)
			seedLanes = tron::generateDeviceOffsetSeed(static_cast<uint32_t>(devInfo.index));
		}

		const cl_ulong4 clSeed = toClUlong4(seedLanes);

		// Bind init kernel args
		memPrecomp.setKernelArg(kernelInit.get(), 0);
		memPointsDeltaX.setKernelArg(kernelInit.get(), 1);
		memPrevLambda.setKernelArg(kernelInit.get(), 2);
		memResult.setKernelArg(kernelInit.get(), 3);
		CLMemory<cl_ulong4>::setKernelArg(kernelInit.get(), 4, clSeed);
		if (!m_config.unsafeDirectKeyMode) {
			const cl_ulong4 pubX = uint256ToClUlong4(m_config.basePublicKey.x);
			const cl_ulong4 pubY = uint256ToClUlong4(m_config.basePublicKey.y);
			CLMemory<cl_ulong4>::setKernelArg(kernelInit.get(), 5, pubX);
			CLMemory<cl_ulong4>::setKernelArg(kernelInit.get(), 6, pubY);
		}

		// Bind inverse kernel args
		memPointsDeltaX.setKernelArg(kernelInverse.get(), 0);
		memInverse.setKernelArg(kernelInverse.get(), 1);

		// Bind fused iterate+TRON scoring kernel args
		const cl_uint ruleCount = static_cast<cl_uint>(gpuRules.size());
		const cl_uint enablePrefixPre = m_config.mode.enablePrefixTop64Prefilter ? 1U : 0U;
		const cl_uint suffixPreDepth = static_cast<cl_uint>(m_config.mode.suffixPrefilterDepth);
		memPointsDeltaX.setKernelArg(kernelIterate.get(), 0);
		memInverse.setKernelArg(kernelIterate.get(), 1);
		memPrevLambda.setKernelArg(kernelIterate.get(), 2);
		memResult.setKernelArg(kernelIterate.get(), 3);
		memRules.setKernelArg(kernelIterate.get(), 4);
		CLMemory<cl_uint>::setKernelArg(kernelIterate.get(), 5, ruleCount);
		CLMemory<cl_uint>::setKernelArg(kernelIterate.get(), 6, enablePrefixPre);
		CLMemory<cl_uint>::setKernelArg(kernelIterate.get(), 7, suffixPreDepth);

		// 5. Chunked initialization (keeps GPU watchdog happy on multi-million batches while
		//    avoiding tiny multi-launch overhead on smaller batches and checking stopFlag between chunks)
		const size_t initChunkSize = std::max<size_t>(1, std::min(std::max<size_t>(65536, size / 20), worksizeMax));
		size_t initialized = 0;
		while (initialized < size && !stopFlag.load(std::memory_order_relaxed)) {
			const size_t runSize = std::min(size - initialized, initChunkSize);
			const size_t *pOffset = (initialized == 0) ? nullptr : &initialized;
			ocl::OpenCLException::throwIfError(
				"profanity_init enqueue failed",
				clEnqueueNDRangeKernel(queue.get(), kernelInit.get(), 1, pOffset, &runSize, nullptr, 0, nullptr, nullptr));
			ocl::OpenCLException::throwIfError("clFlush(init) failed", clFlush(queue.get()));
			initialized += runSize;
		}
		ocl::OpenCLException::throwIfError("clFinish(init) failed", clFinish(queue.get()));

		const auto initEnd = std::chrono::steady_clock::now();
		metrics.initSeconds = std::chrono::duration<double>(initEnd - initStart).count();

		if (!m_config.quiet) {
			std::lock_guard<std::mutex> lk(sharedMutex);
			std::cout << "  " << metrics.deviceType << "-" << devInfo.index << " (" << devInfo.deviceName
			          << ") 初始化完成 (" << std::fixed << std::setprecision(2) << metrics.initSeconds
			          << "s, 缓存=" << (usedCache ? "命中" : "重新编译") << ")\n"
			          << std::flush;
		}
		if (m_config.onLog) {
			std::ostringstream lss;
			lss << metrics.deviceType << "-" << devInfo.index << " (" << devInfo.deviceName
			    << ") 初始化完成 (" << std::fixed << std::setprecision(2) << metrics.initSeconds
			    << "s, 缓存=" << (usedCache ? "命中" : "重新编译") << ")";
			m_config.onLog("INFO", lss.str());
		}

		// Synchronize all devices after initialization so timed searches/benchmarks start simultaneously
		// without one device contending against another device's kernel compilation or init phase.
		{
			std::unique_lock<std::mutex> lk(sharedMutex);
			readyWorkers.fetch_add(1, std::memory_order_acq_rel);
			readyCv.notify_all();
			readyCv.wait(lk, [&]() {
				return readyWorkers.load(std::memory_order_acquire) >= m_devices.size() ||
				       stopFlag.load(std::memory_order_relaxed);
			});
		}

		// 6. Pipelined main search loop (one host thread per device; ZERO callbacks -> ZERO driver deadlocks!)
		// Round semantics:
		//   - Iteration 1: reads initial zeros -> round becomes 1; enqueues inverse+iterate (#1, computes seed+2)
		//   - Iteration 2: reads #1 results -> round becomes 2 (matches seed+2!); enqueues #2 (seed+3)
		//   - Iteration k: reads #(k-1) results -> round becomes k (matches seed+k!)
		const auto loopStart = std::chrono::steady_clock::now();
		double pausedSecondsTotal = 0.0;
		uint64_t round = 0;
		uint64_t inverseMicrosTotal = 0;
		uint64_t iterateMicrosTotal = 0;
		uint64_t profiledRounds = 0;
		const cl_uint zeroCounter = 0U;

		deviceStates[slot].store(static_cast<int>(DeviceRunState::Running), std::memory_order_relaxed);

		auto processCompletedRoundHits = [&](uint64_t completedRound) {
			const uint32_t rawFoundCount = memResult[0].found;
			if (rawFoundCount == 0 || m_config.benchmarkMode) {
				return;
			}
			const uint32_t stored = std::min<uint32_t>(rawFoundCount, PROFANITY_HIT_CAPACITY);
			if (rawFoundCount > stored) {
				totalDroppedHits.fetch_add(rawFoundCount - stored, std::memory_order_relaxed);
			}

			for (uint32_t h = 1; h <= stored; ++h) {
				if (stopFlag.load(std::memory_order_relaxed)) {
					break;
				}

				const result &r = memResult[h];
				const uint32_t ruleIdx = (r.found > 0) ? (r.found - 1U) : 0U;

				// Reconstruct exact 256-bit offset / scalar with full overflow check
				bool overflow256 = false;
				tron::Uint256 scalarVal = tron::computeOffsetScalar(seedLanes, completedRound, r.foundId, &overflow256);

				// MANDATORY INDEPENDENT CPU RE-DERIVATION AND VERIFICATION
				bool cpuOk = false;
				std::string derivedAddr;
				std::array<uint8_t, 20> derivedHash20{};

				if (!overflow256) {
					std::optional<tron::SecpPoint> derivedPub;
					if (m_config.unsafeDirectKeyMode) {
						derivedPub = tron::derivePublicKey(scalarVal);
					} else {
						derivedPub = tron::deriveOffsetPublicKey(m_config.basePublicKey, scalarVal);
					}

					if (derivedPub) {
						derivedHash20 = tron::publicKeyToHash20(*derivedPub);
						derivedAddr = tron::hash20ToTronAddress(derivedHash20);
						const bool hashMatches = (std::memcmp(derivedHash20.data(), r.foundHash, 20) == 0);
						const bool ruleMatches = m_config.mode.matchesAddress(derivedAddr);
						const auto addrCheck = tron::validateTronAddress(derivedAddr);
						cpuOk = hashMatches && ruleMatches && addrCheck.formatValid && addrCheck.checksumValid;
					}
				}

				if (!cpuOk) {
					totalVerificationFailures.fetch_add(1, std::memory_order_relaxed);
					std::string msg;
					{
						std::lock_guard<std::mutex> lk(sharedMutex);
						const std::string gpuAddr = tron::hash20ToTronAddress(r.foundHash);
						msg =
							"CRITICAL: GPU/CPU 独立复核不一致！(device #" + std::to_string(devInfo.index) +
							", round=" + std::to_string(completedRound) + ", id=" + std::to_string(r.foundId) +
							", GPU=" + gpuAddr + ", CPU=" + (derivedAddr.empty() ? "<invalid>" : derivedAddr) +
							")，已中止输出以保护资产安全！";
						errors.push_back(msg);
						std::cerr << "\n[ERROR] " << msg << "\n" << std::flush;
					}
					if (m_config.onLog) {
						m_config.onLog("ERROR", msg);
					}
					tron::secureZero(&scalarVal, sizeof(scalarVal));
					deviceStates[slot].store(static_cast<int>(DeviceRunState::Error), std::memory_order_relaxed);
					stopFlag.store(true, std::memory_order_relaxed);
					break;
				}

				// Verified hit! Check quit-count atomically under lock so exact quitCount is respected.
				const auto elapsedSec = std::chrono::duration_cast<std::chrono::seconds>(
					std::chrono::steady_clock::now() - globalStart).count();
				tron::SearchHitRecord hitCopyForCallback;
				bool notifyHit = false;
				{
					std::lock_guard<std::mutex> lk(sharedMutex);
					if (m_config.quitCount > 0 && totalVerifiedHits.load(std::memory_order_relaxed) >= m_config.quitCount) {
						tron::secureZero(&scalarVal, sizeof(scalarVal));
						stopFlag.store(true, std::memory_order_relaxed);
						break;
					}

					const uint64_t hitNum = totalVerifiedHits.fetch_add(1, std::memory_order_relaxed) + 1;
					tron::SearchHitRecord rec;
					rec.address = derivedAddr;
					rec.hash20Hex = tron::bytesToHexLower(derivedHash20.data(), 20);
					rec.offsetHex = m_config.unsafeDirectKeyMode ? "" : scalarVal.toHexLower();
					rec.basePublicKeyHex = m_config.unsafeDirectKeyMode ? "" : m_config.basePublicKeyHex;
					rec.ruleIndex = ruleIdx;
					rec.ruleDesc = (ruleIdx < m_config.mode.rules.size()) ? m_config.mode.rules[ruleIdx].description : "";
					rec.deviceLabel = metrics.deviceType + "-" + std::to_string(devInfo.index);
					rec.elapsedSeconds = elapsedSec;
					rec.hitTimestamp = tron::currentLocalTimestamp();
					rec.cpuVerified = true;

					if (m_config.unsafeDirectKeyMode) {
						tron::RecoveredKeyRecord krec;
						krec.address = derivedAddr;
						krec.offsetHex = "";
						krec.privateKey.bytes = scalarVal.toBeBytes();
						krec.verified = true;

						if (!m_config.quiet) {
							std::cout << "\33[2K\r  [#" << hitNum << " | " << std::setw(4) << elapsedSec << "s | "
							          << rec.deviceLabel << " | CPU复核:PASS] Address: " << rec.address
							          << "  Rule: " << rec.ruleDesc;
							if (m_config.showPrivateKey) {
								tron::ScopedSecretString phex(scalarVal.toHexLower());
								std::cout << "  Private: " << phex.str();
								phex.wipe();
							} else {
								std::cout << "  Private: " << tron::redactSecretForLog(std::string(64, '*'));
							}
							std::cout << "\n" << std::flush;
						}
						directModeKeys.push_back(std::move(krec));
					} else {
						if (!m_config.quiet) {
							std::cout << "\33[2K\r  [#" << hitNum << " | " << std::setw(4) << elapsedSec << "s | "
							          << rec.deviceLabel << " | CPU复核:PASS] Address: " << rec.address
							          << "  Offset: " << rec.offsetHex
							          << "  Rule: " << rec.ruleDesc << "\n"
							          << std::flush;
						}
						if (!m_config.outputFile.empty()) {
							tron::appendPublicSearchResultJsonl(m_config.outputFile, rec);
						}
					}

					if (m_config.onVerifiedHit) {
						hitCopyForCallback = rec;
						notifyHit = true;
					}
					collectedHits.push_back(std::move(rec));
					tron::secureZero(&scalarVal, sizeof(scalarVal));

					if (m_config.quitCount > 0 && hitNum >= m_config.quitCount) {
						stopFlag.store(true, std::memory_order_relaxed);
					}
				}
				if (notifyHit) {
					m_config.onVerifiedHit(hitCopyForCallback);
				}
				if (stopFlag.load(std::memory_order_relaxed)) {
					break;
				}
			}
		};

		while (!stopFlag.load(std::memory_order_relaxed)) {
			// Cooperative pause: finish in-flight GPU work cleanly so GPU rests with zero resource leak
			if (externalPause != nullptr && externalPause->load(std::memory_order_relaxed)) {
				clFinish(queue.get());
				deviceStates[slot].store(static_cast<int>(DeviceRunState::Paused), std::memory_order_relaxed);
				const auto pauseStart = std::chrono::steady_clock::now();
				while (externalPause->load(std::memory_order_relaxed) && !stopFlag.load(std::memory_order_relaxed)) {
					std::this_thread::sleep_for(std::chrono::milliseconds(50));
				}
				pausedSecondsTotal += std::chrono::duration<double>(std::chrono::steady_clock::now() - pauseStart).count();
				if (stopFlag.load(std::memory_order_relaxed)) {
					break;
				}
				deviceStates[slot].store(static_cast<int>(DeviceRunState::Running), std::memory_order_relaxed);
			}

			if (m_config.durationSeconds > 0.0) {
				const double elapsed =
					std::chrono::duration<double>(std::chrono::steady_clock::now() - loopStart).count() - pausedSecondsTotal;
				if (elapsed >= m_config.durationSeconds) {
					break;
				}
			}

			// Enqueue async read of previous round's results
			ocl::EventHandle readEvent;
			memResult.read(false, readEvent.ptr());

			// Reset GPU hit counter slot 0 BEFORE next round's kernels execute (in-order queue guarantees ordering)
			memResult.writePartial(&zeroCounter, 0, sizeof(cl_uint), false);

			ocl::EventHandle evInverse;
			ocl::EventHandle evIterate;
			enqueueChunked(
				queue.get(), kernelInverse.get(), size / tuning.inverseSize, worksizeMax,
				tuning.worksizeLocal, devInfo.index, m_config.quiet, profiling ? evInverse.ptr() : nullptr);
			enqueueChunked(
				queue.get(), kernelIterate.get(), size, worksizeMax,
				tuning.worksizeLocal, devInfo.index, m_config.quiet, profiling ? evIterate.ptr() : nullptr);

			ocl::OpenCLException::throwIfError("clFlush(loop) failed", clFlush(queue.get()));

			// Wait for the read of previous round's results while GPU runs the newly enqueued round
			cl_event rawRead = readEvent.get();
			ocl::OpenCLException::throwIfError("clWaitForEvents(read) failed", clWaitForEvents(1, &rawRead));

			++round;
			if (round >= 2) {
				// Results from execution #(round - 1) have now completed and been read!
				deviceCounters[slot].fetch_add(size, std::memory_order_relaxed);
				++metrics.roundsCompleted;
				processCompletedRoundHits(round);
			}

			if (profiling && evInverse && evIterate) {
				cl_event profEvs[2] = {evInverse.get(), evIterate.get()};
				if (clWaitForEvents(2, profEvs) == CL_SUCCESS) {
					inverseMicrosTotal += ocl::getEventDurationMicros(evInverse.get());
					iterateMicrosTotal += ocl::getEventDurationMicros(evIterate.get());
					++profiledRounds;
				}
			}
		}

		// Drain queue cleanly so the final enqueued round completes before teardown
		clFinish(queue.get());
		if (round >= 1) {
			deviceCounters[slot].fetch_add(size, std::memory_order_relaxed);
			++metrics.roundsCompleted;
			if (!m_config.benchmarkMode && !stopFlag.load(std::memory_order_relaxed)) {
				memResult.read(true);
				processCompletedRoundHits(round + 1);
			}
		}

		const auto loopEnd = std::chrono::steady_clock::now();
		metrics.elapsedSeconds = std::max(
			0.0, std::chrono::duration<double>(loopEnd - loopStart).count() - pausedSecondsTotal);
		metrics.totalHashes = deviceCounters[slot].load(std::memory_order_relaxed);
		if (metrics.elapsedSeconds > 0.0) {
			metrics.hashesPerSecond = static_cast<double>(metrics.totalHashes) / metrics.elapsedSeconds;
		}
		if (profiledRounds > 0) {
			metrics.avgInverseKernelMs = static_cast<double>(inverseMicrosTotal) / (static_cast<double>(profiledRounds) * 1000.0);
			metrics.avgIterateKernelMs = static_cast<double>(iterateMicrosTotal) / (static_cast<double>(profiledRounds) * 1000.0);
		}
		metrics.tuning = tuning;
		if (deviceStates[slot].load(std::memory_order_relaxed) != static_cast<int>(DeviceRunState::Error)) {
			deviceStates[slot].store(static_cast<int>(DeviceRunState::Stopped), std::memory_order_relaxed);
		}
	} catch (const std::exception &e) {
		const std::string errMsg = "Device #" + std::to_string(devInfo.index) + " (" + devInfo.deviceName + "): " + e.what();
		{
			std::lock_guard<std::mutex> lk(sharedMutex);
			errors.push_back(errMsg);
			stopFlag.store(true, std::memory_order_relaxed);
			readyCv.notify_all();
		}
		deviceStates[slot].store(static_cast<int>(DeviceRunState::Error), std::memory_order_relaxed);
		if (m_config.onLog) {
			m_config.onLog("ERROR", errMsg);
		}
	} catch (...) {
		const std::string errMsg = "Device #" + std::to_string(devInfo.index) + ": unknown exception";
		{
			std::lock_guard<std::mutex> lk(sharedMutex);
			errors.push_back(errMsg);
			stopFlag.store(true, std::memory_order_relaxed);
			readyCv.notify_all();
		}
		deviceStates[slot].store(static_cast<int>(DeviceRunState::Error), std::memory_order_relaxed);
		if (m_config.onLog) {
			m_config.onLog("ERROR", errMsg);
		}
	}

	// Wipe legacy seed memory unconditionally
	tron::secureZero(seedLanes.data(), seedLanes.size() * sizeof(uint64_t));
	legacyPrivateSeed.wipe();

	deviceMetrics[slot] = metrics;
	finishedWorkers.fetch_add(1, std::memory_order_release);
}

DispatchRunSummary Dispatcher::run(std::atomic<bool> *externalStop, std::atomic<bool> *externalPause) {
	DispatchRunSummary summary;
	const size_t nDev = m_devices.size();
	summary.perDevice.resize(nDev);

	std::atomic<bool> internalStop{false};
	std::atomic<uint64_t> totalVerifiedHits{0};
	std::atomic<uint64_t> totalVerificationFailures{0};
	std::atomic<uint64_t> totalDroppedHits{0};
	std::atomic<size_t> readyWorkers{0};
	std::atomic<size_t> finishedWorkers{0};
	std::vector<std::atomic<uint64_t>> deviceCounters(nDev);
	std::vector<std::atomic<int>> deviceStates(nDev);
	for (auto &c : deviceCounters) c.store(0, std::memory_order_relaxed);
	for (auto &s : deviceStates) s.store(static_cast<int>(DeviceRunState::Initializing), std::memory_order_relaxed);

	std::mutex sharedMutex;
	std::condition_variable readyCv;
	std::vector<tron::RecoveredKeyRecord> directModeKeys;
	const auto globalStart = std::chrono::steady_clock::now();

	if (!m_config.quiet) {
		std::cout << (m_config.benchmarkMode ? "OpenCL 性能基准测试启动..." : "OpenCL 搜索启动...") << "\n";
		if (m_config.unsafeDirectKeyMode) {
			std::cout << "  [兼容模式 --unsafe-direct-key] 已启用 OS CSPRNG + GPU/CPU 独立复核。\n";
		} else {
			std::cout << "  [安全模式] 公钥搜索与私钥分离（基础私钥不进入 GPU 内存），基础公钥: "
			          << m_config.basePublicKeyHex.substr(0, 16) << "..." << m_config.basePublicKeyHex.substr(112) << "\n";
		}
		std::cout << "  匹配规则数: " << m_config.mode.ruleCount()
		          << " (单规则内前缀 AND 后缀；多规则间 OR)"
		          << " | 前缀预过滤=" << (m_config.mode.enablePrefixTop64Prefilter ? "ON" : "OFF")
		          << " | 后缀预过滤深度=" << m_config.mode.suffixPrefilterDepth << "\n"
		          << std::flush;
	}

	std::vector<std::thread> workers;
	workers.reserve(nDev);
	for (size_t i = 0; i < nDev; ++i) {
		workers.emplace_back([&, i]() {
			runDeviceWorker(
				i, m_devices[i], m_tunings[i], internalStop, externalPause,
				totalVerifiedHits, totalVerificationFailures, totalDroppedHits,
				deviceCounters, deviceStates, summary.perDevice, readyWorkers, finishedWorkers, readyCv, sharedMutex,
				summary.hits, directModeKeys, summary.errors, globalStart);
		});
	}

	// Monitor thread in main caller: propagates external stop/pause, prints live speed, and emits GUI telemetry
	std::vector<SpeedSample> meters;
	std::vector<uint64_t> prevCounts(nDev, 0);
	for (size_t i = 0; i < nDev; ++i) {
		meters.emplace_back(PROFANITY_SPEEDSAMPLES);
	}

	auto lastPrint = std::chrono::steady_clock::now();
	auto lastTick = lastPrint;
	double activeMonitorSeconds = 0.0;

	while (true) {
		if (externalStop != nullptr && externalStop->load(std::memory_order_relaxed)) {
			internalStop.store(true, std::memory_order_relaxed);
			readyCv.notify_all();
		}
		if (internalStop.load(std::memory_order_relaxed)) {
			readyCv.notify_all();
			break;
		}
		if (finishedWorkers.load(std::memory_order_acquire) >= nDev) {
			break;
		}
		if (m_config.durationSeconds > 0.0) {
			const double wallElapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - globalStart).count();
			if (wallElapsed > m_config.durationSeconds + 600.0) {
				internalStop.store(true, std::memory_order_relaxed);
				readyCv.notify_all();
				break;
			}
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(150));

		if (finishedWorkers.load(std::memory_order_acquire) >= nDev) {
			break;
		}

		const auto now = std::chrono::steady_clock::now();
		const bool isPaused = (externalPause != nullptr && externalPause->load(std::memory_order_relaxed));
		if (!isPaused && readyWorkers.load(std::memory_order_acquire) >= nDev) {
			activeMonitorSeconds += std::chrono::duration<double>(now - lastTick).count();
		}
		lastTick = now;

		const auto sincePrintMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastPrint).count();
		const int64_t intervalMs = m_config.onStats ? 300 : 500;
		if ((!m_config.quiet || m_config.onStats) && sincePrintMs >= intervalMs) {
			lastPrint = now;
			double totalSpeed = 0.0;
			uint64_t totalHashAcc = 0;
			std::ostringstream line;
			LiveStatsSnapshot snap;
			snap.paused = isPaused;
			snap.activeElapsedSeconds = activeMonitorSeconds;
			snap.verifiedHits = totalVerifiedHits.load(std::memory_order_relaxed);
			snap.verificationFailures = totalVerificationFailures.load(std::memory_order_relaxed);
			snap.droppedHits = totalDroppedHits.load(std::memory_order_relaxed);
			snap.perDevice.reserve(nDev);

			for (size_t i = 0; i < nDev; ++i) {
				const uint64_t cur = deviceCounters[i].load(std::memory_order_relaxed);
				const uint64_t delta = cur - prevCounts[i];
				prevCounts[i] = cur;
				totalHashAcc += cur;
				if (!isPaused && delta > 0) {
					meters[i].sample(static_cast<double>(delta));
				}
				const double spd = isPaused ? 0.0 : meters[i].getSpeed();
				totalSpeed += spd;
				line << " " << ocl::deviceTypeToString(m_devices[i].deviceType) << m_devices[i].index
				     << ": " << formatSpeed(spd);

				DeviceLiveStatus ds;
				ds.deviceIndex = m_devices[i].index;
				ds.deviceName = m_devices[i].deviceName;
				ds.deviceType = ocl::deviceTypeToString(m_devices[i].deviceType);
				ds.state = static_cast<DeviceRunState>(deviceStates[i].load(std::memory_order_relaxed));
				ds.hashesPerSecond = spd;
				ds.totalHashes = cur;
				snap.perDevice.push_back(std::move(ds));
			}
			snap.totalHashesPerSecond = totalSpeed;
			snap.totalHashes = totalHashAcc;

			if (m_config.onStats) {
				m_config.onStats(snap);
			}
			if (!m_config.quiet) {
				std::lock_guard<std::mutex> lk(sharedMutex);
				std::cerr << "\33[2K\r总速: " << formatSpeed(totalSpeed) << " -" << line.str()
				          << " | 命中: " << snap.verifiedHits << "\r" << std::flush;
			}
		}
	}

	for (auto &t : workers) {
		if (t.joinable()) {
			t.join();
		}
	}

	if (!m_config.quiet) {
		std::cerr << "\33[2K\r" << std::flush;
	}

	const auto globalEnd = std::chrono::steady_clock::now();
	summary.verifiedHits = totalVerifiedHits.load(std::memory_order_relaxed);
	summary.verificationFailures = totalVerificationFailures.load(std::memory_order_relaxed);
	summary.droppedHits = totalDroppedHits.load(std::memory_order_relaxed);
	summary.elapsedSeconds = std::chrono::duration<double>(globalEnd - globalStart).count();

	uint64_t sumHashes = 0;
	double sumRate = 0.0;
	for (const auto &m : summary.perDevice) {
		sumHashes += m.totalHashes;
		sumRate += m.hashesPerSecond;
	}
	summary.totalHashes = sumHashes;
	summary.totalHashesPerSecond = sumRate;

	if (m_config.onStats) {
		LiveStatsSnapshot finalSnap;
		finalSnap.paused = false;
		finalSnap.totalHashesPerSecond = 0.0;
		finalSnap.totalHashes = summary.totalHashes;
		finalSnap.activeElapsedSeconds = activeMonitorSeconds;
		finalSnap.verifiedHits = summary.verifiedHits;
		finalSnap.verificationFailures = summary.verificationFailures;
		finalSnap.droppedHits = summary.droppedHits;
		for (size_t i = 0; i < nDev; ++i) {
			DeviceLiveStatus ds;
			ds.deviceIndex = m_devices[i].index;
			ds.deviceName = m_devices[i].deviceName;
			ds.deviceType = ocl::deviceTypeToString(m_devices[i].deviceType);
			ds.state = static_cast<DeviceRunState>(deviceStates[i].load(std::memory_order_relaxed));
			ds.hashesPerSecond = 0.0;
			ds.totalHashes = summary.perDevice[i].totalHashes;
			ds.initSeconds = summary.perDevice[i].initSeconds;
			ds.usedCache = summary.perDevice[i].usedCache;
			finalSnap.perDevice.push_back(std::move(ds));
		}
		m_config.onStats(finalSnap);
	}

	// In explicit legacy direct-key mode, export verified keys ONLY if user explicitly passed --export-key
	if (m_config.unsafeDirectKeyMode && !m_config.exportKeyFile.empty() && !directModeKeys.empty() &&
	    summary.verificationFailures == 0) {
		tron::exportRecoveredKeysExclusive(m_config.exportKeyFile, directModeKeys);
		if (!m_config.quiet) {
			std::cout << "已安全导出 " << directModeKeys.size() << " 条已复核私钥至: "
			          << m_config.exportKeyFile << " (权限 0600，未覆盖已有文件)\n";
		}
	}

	return summary;
}

std::vector<DeviceTuning> Dispatcher::autoTuneDevices(
	const std::vector<ocl::DeviceInfo> &devices,
	const Mode &mode,
	bool useCache,
	const std::string &cacheDir,
	double probeSecondsPerConfig,
	bool quiet) {
	std::vector<DeviceTuning> bestTunings;
	bestTunings.reserve(devices.size());

	for (const auto &dev : devices) {
		const bool isCpuDev = (dev.deviceType & CL_DEVICE_TYPE_CPU) != 0;

		// Candidate (worksizeLocal, inverseSize, inverseMultiple) tailored to device type & memory
		std::vector<DeviceTuning> candidates;
		if (isCpuDev) {
			candidates = {
				{0, 0, 64, 64},
				{0, 0, 128, 64},
				{0, 0, 255, 64},
				{64, 0, 255, 128},
			};
		} else {
			candidates = {
				{64, 0, 128, 4096},
				{64, 0, 255, 4096},
				{128, 0, 255, 8192},
				{64, 0, 255, 16384},
				{128, 0, 255, 16384},
				{256, 0, 255, 16384},
			};
		}

		DeviceTuning best{};
		best.worksizeLocal = isCpuDev ? 0 : 64;
		best.inverseSize = 255;
		best.inverseMultiple = isCpuDev ? 64 : 4096;
		double bestSpeed = -1.0;

		if (!quiet) {
			std::cout << "自动调优设备 #" << dev.index << " (" << dev.deviceName << ", CU=" << dev.computeUnits
			          << ", Mem=" << (dev.globalMemBytes / (1024ULL * 1024ULL)) << " MiB):\n";
		}

		for (auto cand : candidates) {
			if (cand.worksizeLocal > dev.maxWorkGroupSize) {
				continue;
			}
			if (!tuningFitsDevice(dev, cand)) {
				continue;
			}

			DispatchConfig cfg;
			cfg.mode = mode;
			cfg.unsafeDirectKeyMode = false;
			cfg.basePublicKey = tron::SECP256K1_G;
			cfg.basePublicKeyHex = tron::SECP256K1_G.toHexUncompressed();
			cfg.benchmarkMode = true;
			cfg.enableProfiling = false;
			cfg.durationSeconds = probeSecondsPerConfig;
			cfg.useCache = useCache;
			cfg.cacheDir = cacheDir;
			cfg.quiet = true;

			try {
				Dispatcher probe({dev}, {cand}, cfg);
				const auto res = probe.run();
				if (res.errors.empty() && !res.perDevice.empty()) {
					const double spd = res.perDevice[0].hashesPerSecond;
					if (!quiet) {
						std::cout << "  测试 work=" << cand.worksizeLocal
						          << " inverse-size=" << cand.inverseSize
						          << " inverse-multiple=" << cand.inverseMultiple
						          << " (batch=" << cand.roundSize() << ") => "
						          << formatSpeed(spd)
						          << " (init=" << std::fixed << std::setprecision(2) << res.perDevice[0].initSeconds << "s)\n";
					}
					if (spd > bestSpeed) {
						bestSpeed = spd;
						best = res.perDevice[0].tuning;
					}
				}
			} catch (const std::exception &e) {
				if (!quiet) {
					std::cout << "  跳过不可用组合 work=" << cand.worksizeLocal
					          << " i=" << cand.inverseSize << " I=" << cand.inverseMultiple
					          << " (" << e.what() << ")\n";
				}
			}
		}

		if (!quiet) {
			std::cout << "  => 最优配置: work=" << best.worksizeLocal
			          << ", inverse-size=" << best.inverseSize
			          << ", inverse-multiple=" << best.inverseMultiple
			          << " (实测 " << (bestSpeed > 0.0 ? formatSpeed(bestSpeed) : "fallback") << ")\n";
		}
		bestTunings.push_back(best);
	}

	return bestTunings;
}

#endif /* TRON_NO_OPENCL */
