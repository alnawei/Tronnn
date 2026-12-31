#include "CpuSearcher.hpp"
#include "CryptoSecure.hpp"
#include "TronAddress.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace {

constexpr uint32_t B58_W3364_HOST[25] = {
	1064U, 924U, 1068U, 1016U, 3184U, 2588U, 2336U, 3268U, 1156U,
	3040U, 2640U, 168U, 500U, 1408U, 2108U, 1388U, 1648U, 900U,
	516U, 1776U, 480U, 948U, 1620U, 256U, 1U
};

uint32_t computeTron25Mod3364(const uint8_t tron25[25]) noexcept {
	uint32_t sum = 0;
	for (int i = 0; i < 25; ++i) {
		sum += static_cast<uint32_t>(tron25[i]) * B58_W3364_HOST[i];
	}
	return sum % 3364U;
}

std::string formatCpuSpeed(double f) {
	static const char *units[] = {"H/s", "KH/s", "MH/s", "GH/s"};
	size_t idx = 0;
	while (f >= 1000.0 && idx < 3) {
		f /= 1000.0;
		++idx;
	}
	std::ostringstream ss;
	ss << std::fixed << std::setprecision(3) << f << " " << units[idx];
	return ss.str();
}

} // namespace

CpuSearcher::CpuSearcher(CpuSearchConfig config) : m_config(std::move(config)) {
	if (m_config.mode.empty()) {
		throw std::invalid_argument("CpuSearcher requires at least one matching rule");
	}
	if (!m_config.unsafeDirectKeyMode && !tron::isOnCurve(m_config.basePublicKey)) {
		throw std::invalid_argument("CpuSearcher public-key mode requires a valid secp256k1 point P0");
	}
	if (m_config.batchSize < 16) {
		m_config.batchSize = 16;
	}
	if (m_config.batchSize > 4096) {
		m_config.batchSize = 4096;
	}
}

CpuSearchSummary CpuSearcher::run(std::atomic<bool> *externalStop, std::atomic<bool> *externalPause) {
	CpuSearchSummary summary;
	unsigned int numThreads = m_config.threads;
	if (numThreads == 0) {
		numThreads = std::thread::hardware_concurrency();
		if (numThreads == 0) numThreads = 1;
	}
	summary.threadsUsed = numThreads;

	// Precompute multiples [1*G, 2*G, ..., batchSize*G] for fast batched affine additions
	const size_t batch = m_config.batchSize;
	std::vector<tron::SecpPoint> stepTable(batch);
	stepTable[0] = tron::SECP256K1_G;
	for (size_t i = 1; i < batch; ++i) {
		stepTable[i] = tron::pointAdd(stepTable[i - 1], tron::SECP256K1_G);
	}

	std::atomic<bool> stopFlag{false};
	std::atomic<uint64_t> totalHashes{0};
	std::atomic<uint64_t> totalHits{0};
	std::mutex sharedMutex;
	std::vector<tron::RecoveredKeyRecord> directKeys;

	const auto start = std::chrono::steady_clock::now();

	if (!m_config.quiet) {
		std::cout << (m_config.benchmarkMode ? "CPU 性能基准测试启动..." : "CPU 多线程搜索启动...")
		          << " (线程数=" << numThreads << ", 批量逆元=" << batch << ")\n";
		if (m_config.unsafeDirectKeyMode) {
			std::cout << "  [兼容模式 --unsafe-direct-key] OS CSPRNG + 独立校验。\n";
		} else {
			std::cout << "  [安全模式] 公钥搜索与私钥分离，基础公钥: "
			          << m_config.basePublicKeyHex.substr(0, 16) << "..." << m_config.basePublicKeyHex.substr(112) << "\n";
		}
		std::cout << std::flush;
	}
	if (m_config.onLog) {
		m_config.onLog("INFO", "CPU 多线程搜索已启动 (" + std::to_string(numThreads) + " 线程，批量逆元=" + std::to_string(batch) + ")");
	}

	std::vector<std::thread> workers;
	workers.reserve(numThreads);

	for (unsigned int tid = 0; tid < numThreads; ++tid) {
		workers.emplace_back([&, tid]() {
			std::array<uint64_t, 4> seedLanes{{0, 0, 0, 0}};
			try {
				seedLanes = tron::generateDeviceOffsetSeed(tid);
				tron::Uint256 baseOffset = {{seedLanes[0], seedLanes[1], seedLanes[2], seedLanes[3]}};

				tron::SecpPoint curPoint;
				if (m_config.unsafeDirectKeyMode) {
					auto p = tron::derivePublicKey(baseOffset);
					if (!p) throw std::runtime_error("Invalid initial direct key on CPU worker");
					curPoint = *p;
				} else {
					auto p = tron::deriveOffsetPublicKey(m_config.basePublicKey, baseOffset);
					if (!p) throw std::runtime_error("Invalid initial offset point on CPU worker");
					curPoint = *p;
				}

				std::vector<tron::Uint256> dx(batch);
				std::vector<tron::Uint256> invDx(batch);
				uint64_t stepOffset = 0;
				double workerPausedSeconds = 0.0;

				while (!stopFlag.load(std::memory_order_relaxed)) {
					if (externalStop != nullptr && externalStop->load(std::memory_order_relaxed)) {
						stopFlag.store(true, std::memory_order_relaxed);
						break;
					}
					if (externalPause != nullptr && externalPause->load(std::memory_order_relaxed)) {
						const auto pauseBegin = std::chrono::steady_clock::now();
						while (externalPause->load(std::memory_order_relaxed) &&
						       !stopFlag.load(std::memory_order_relaxed) &&
						       (externalStop == nullptr || !externalStop->load(std::memory_order_relaxed))) {
							std::this_thread::sleep_for(std::chrono::milliseconds(50));
						}
						workerPausedSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - pauseBegin).count();
						continue;
					}
					if (m_config.durationSeconds > 0.0) {
						const double elapsed =
							std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() - workerPausedSeconds;
						if (elapsed >= m_config.durationSeconds) {
							stopFlag.store(true, std::memory_order_relaxed);
							break;
						}
					}

					// Compute batch affine points: curPoint + (i + 1) * G for i = 0..batch-1
					// using a single Montgomery batch field inversion!
					bool anyZeroDx = false;
					for (size_t i = 0; i < batch; ++i) {
						dx[i] = tron::feSub(stepTable[i].x, curPoint.x);
						if (dx[i].isZero()) {
							anyZeroDx = true;
							break;
						}
					}

					if (anyZeroDx) {
						// Extremely rare fallback: step by 1*G safely
						curPoint = tron::pointAdd(curPoint, tron::SECP256K1_G);
						stepOffset += 1;
						continue;
					}

					if (!tron::feBatchInv(dx.data(), invDx.data(), batch)) {
						curPoint = tron::pointAdd(curPoint, tron::SECP256K1_G);
						stepOffset += 1;
						continue;
					}

					tron::SecpPoint lastPoint = curPoint;
					for (size_t i = 0; i < batch; ++i) {
						const tron::Uint256 dy = tron::feSub(stepTable[i].y, curPoint.y);
						const tron::Uint256 lam = tron::feMul(dy, invDx[i]);
						const tron::Uint256 x3 = tron::feSub(tron::feSub(tron::feSqr(lam), curPoint.x), stepTable[i].x);
						const tron::Uint256 y3 = tron::feSub(tron::feMul(lam, tron::feSub(curPoint.x, x3)), curPoint.y);
						const tron::SecpPoint pt{x3, y3, false};
						if (i + 1 == batch) {
							lastPoint = pt;
						}

						// Hash64 -> Keccak-256 -> hash20
						const auto hash20 = tron::publicKeyToHash20(pt);

						// Fast prefilter #1 (before double-SHA256)
						if (m_config.mode.enablePrefixTop64Prefilter) {
							const uint64_t top64 =
								(static_cast<uint64_t>(tron::TRON_MAINNET_PREFIX) << 56) |
								(static_cast<uint64_t>(hash20[0]) << 48) |
								(static_cast<uint64_t>(hash20[1]) << 40) |
								(static_cast<uint64_t>(hash20[2]) << 32) |
								(static_cast<uint64_t>(hash20[3]) << 24) |
								(static_cast<uint64_t>(hash20[4]) << 16) |
								(static_cast<uint64_t>(hash20[5]) << 8) |
								static_cast<uint64_t>(hash20[6]);
							if (!m_config.mode.passesPrefixTop64Prefilter(top64)) {
								continue;
							}
						}

						// Double SHA-256 checksum
						uint8_t tron25[25];
						tron25[0] = tron::TRON_MAINNET_PREFIX;
						std::memcpy(tron25 + 1, hash20.data(), 20);
						const auto chk = tron::doubleSha256(tron25, 21);
						std::memcpy(tron25 + 21, chk.data(), 4);

						// Fast prefilter #2 (before full Base58)
						if (m_config.mode.suffixPrefilterDepth > 0) {
							const uint32_t rem3364 = computeTron25Mod3364(tron25);
							if (!m_config.mode.passesSuffixModPrefilter(rem3364)) {
								continue;
							}
						}

						if (m_config.benchmarkMode) {
							continue;
						}

						const std::string addr = tron::base58Encode(tron25, 25);
						uint32_t matchedRule = 0;
						if (m_config.mode.matchesAddress(addr, &matchedRule)) {
							const uint64_t hitDelta = stepOffset + static_cast<uint64_t>(i + 1);
							bool overflow256 = false;
							tron::Uint256 hitScalar = tron::computeOffsetScalar(seedLanes, hitDelta, 0, &overflow256);

							// Independent re-derivation from scratch to verify batching arithmetic
							std::optional<tron::SecpPoint> checkPub = m_config.unsafeDirectKeyMode
								? tron::derivePublicKey(hitScalar)
								: tron::deriveOffsetPublicKey(m_config.basePublicKey, hitScalar);
							if (overflow256 || !checkPub || tron::publicKeyToTronAddress(*checkPub) != addr) {
								std::lock_guard<std::mutex> lk(sharedMutex);
								summary.errors.push_back("CRITICAL: CPU batch vs direct re-derivation mismatch for " + addr);
								tron::secureZero(&hitScalar, sizeof(hitScalar));
								stopFlag.store(true, std::memory_order_relaxed);
								break;
							}

							const auto elapsedSec = std::chrono::duration_cast<std::chrono::seconds>(
								std::chrono::steady_clock::now() - start).count();
							tron::SearchHitRecord hitCopy;
							bool notifyHit = false;
							{
								std::lock_guard<std::mutex> lk(sharedMutex);
								if (m_config.quitCount > 0 && totalHits.load(std::memory_order_relaxed) >= m_config.quitCount) {
									tron::secureZero(&hitScalar, sizeof(hitScalar));
									stopFlag.store(true, std::memory_order_relaxed);
									break;
								}

								const uint64_t hitNum = totalHits.fetch_add(1, std::memory_order_relaxed) + 1;
								tron::SearchHitRecord rec;
								rec.address = addr;
								rec.hash20Hex = tron::bytesToHexLower(hash20.data(), 20);
								rec.offsetHex = m_config.unsafeDirectKeyMode ? "" : hitScalar.toHexLower();
								rec.basePublicKeyHex = m_config.unsafeDirectKeyMode ? "" : m_config.basePublicKeyHex;
								rec.ruleIndex = matchedRule;
								rec.ruleDesc = m_config.mode.rules[matchedRule].description;
								rec.deviceLabel = "CPU-T" + std::to_string(tid);
								rec.elapsedSeconds = elapsedSec;
								rec.hitTimestamp = tron::currentLocalTimestamp();
								rec.cpuVerified = true;

								if (m_config.unsafeDirectKeyMode) {
									tron::RecoveredKeyRecord krec;
									krec.address = addr;
									krec.privateKey.bytes = hitScalar.toBeBytes();
									krec.verified = true;
									if (!m_config.quiet) {
										std::cout << "\33[2K\r  [#" << hitNum << " | " << std::setw(4) << elapsedSec
										          << "s | " << rec.deviceLabel << " | 复核:PASS] Address: " << addr
										          << "  Rule: " << rec.ruleDesc;
										if (m_config.showPrivateKey) {
											tron::ScopedSecretString phex(hitScalar.toHexLower());
											std::cout << "  Private: " << phex.str();
											phex.wipe();
										} else {
											std::cout << "  Private: " << tron::redactSecretForLog(std::string(64, '*'));
										}
										std::cout << "\n" << std::flush;
									}
									directKeys.push_back(std::move(krec));
								} else {
									if (!m_config.quiet) {
										std::cout << "\33[2K\r  [#" << hitNum << " | " << std::setw(4) << elapsedSec
										          << "s | " << rec.deviceLabel << " | 复核:PASS] Address: " << addr
										          << "  Offset: " << rec.offsetHex
										          << "  Rule: " << rec.ruleDesc << "\n"
										          << std::flush;
									}
									if (!m_config.outputFile.empty()) {
										tron::appendPublicSearchResultJsonl(m_config.outputFile, rec);
									}
								}

								if (m_config.onVerifiedHit) {
									hitCopy = rec;
									notifyHit = true;
								}
								summary.hits.push_back(std::move(rec));
								tron::secureZero(&hitScalar, sizeof(hitScalar));

								if (m_config.quitCount > 0 && hitNum >= m_config.quitCount) {
									stopFlag.store(true, std::memory_order_relaxed);
								}
							}
							if (notifyHit) {
								m_config.onVerifiedHit(hitCopy);
							}
							if (stopFlag.load(std::memory_order_relaxed)) {
								break;
							}
						}
					}

					curPoint = lastPoint;
					stepOffset += static_cast<uint64_t>(batch);
					totalHashes.fetch_add(batch, std::memory_order_relaxed);
				}
			} catch (const std::exception &e) {
				std::lock_guard<std::mutex> lk(sharedMutex);
				summary.errors.push_back("CPU thread #" + std::to_string(tid) + ": " + e.what());
				stopFlag.store(true, std::memory_order_relaxed);
			}
			tron::secureZero(seedLanes.data(), seedLanes.size() * sizeof(uint64_t));
		});
	}

	// Progress display & live callback loop
	auto lastTick = std::chrono::steady_clock::now();
	uint64_t prevHashes = 0;
	double activeElapsed = 0.0;
	while (!stopFlag.load(std::memory_order_relaxed)) {
		if (externalStop != nullptr && externalStop->load(std::memory_order_relaxed)) {
			stopFlag.store(true, std::memory_order_relaxed);
			break;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(250));
		const auto now = std::chrono::steady_clock::now();
		const double dt = std::chrono::duration<double>(now - lastTick).count();
		lastTick = now;
		const bool isPaused = (externalPause != nullptr && externalPause->load(std::memory_order_relaxed));
		if (!isPaused) {
			activeElapsed += dt;
		}
		if (m_config.durationSeconds > 0.0 && activeElapsed >= m_config.durationSeconds) {
			stopFlag.store(true, std::memory_order_relaxed);
			break;
		}

		const uint64_t h = totalHashes.load(std::memory_order_relaxed);
		const uint64_t deltaH = h - prevHashes;
		prevHashes = h;
		const double instRate = (!isPaused && dt > 0.0) ? (static_cast<double>(deltaH) / dt) : 0.0;

		if (m_config.onStats) {
			CpuLiveStats st;
			st.paused = isPaused;
			st.threadsUsed = numThreads;
			st.hashesPerSecond = instRate;
			st.totalHashes = h;
			st.activeElapsedSeconds = activeElapsed;
			st.verifiedHits = totalHits.load(std::memory_order_relaxed);
			m_config.onStats(st);
		}
		if (!m_config.quiet) {
			const double avgRate = (activeElapsed > 0.0) ? (static_cast<double>(h) / activeElapsed) : 0.0;
			std::lock_guard<std::mutex> lk(sharedMutex);
			std::cerr << "\33[2K\rCPU 总速: " << formatCpuSpeed(avgRate)
			          << " (" << numThreads << " 线程) | 命中: " << totalHits.load(std::memory_order_relaxed)
			          << "\r" << std::flush;
		}
	}

	for (auto &w : workers) {
		if (w.joinable()) w.join();
	}
	if (!m_config.quiet) {
		std::cerr << "\33[2K\r" << std::flush;
	}

	summary.elapsedSeconds = std::max(activeElapsed, 1e-6);
	summary.totalHashes = totalHashes.load(std::memory_order_relaxed);
	summary.verifiedHits = totalHits.load(std::memory_order_relaxed);
	if (summary.elapsedSeconds > 0.0) {
		summary.hashesPerSecond = static_cast<double>(summary.totalHashes) / summary.elapsedSeconds;
	}
	if (m_config.onStats) {
		CpuLiveStats finalSt;
		finalSt.paused = false;
		finalSt.threadsUsed = numThreads;
		finalSt.hashesPerSecond = 0.0;
		finalSt.totalHashes = summary.totalHashes;
		finalSt.activeElapsedSeconds = activeElapsed;
		finalSt.verifiedHits = summary.verifiedHits;
		m_config.onStats(finalSt);
	}

	if (m_config.unsafeDirectKeyMode && !m_config.exportKeyFile.empty() && !directKeys.empty() && summary.errors.empty()) {
		tron::exportRecoveredKeysExclusive(m_config.exportKeyFile, directKeys);
		if (!m_config.quiet) {
			std::cout << "已安全导出 " << directKeys.size() << " 条已复核私钥至: "
			          << m_config.exportKeyFile << " (权限 0600，未覆盖已有文件)\n";
		}
	}

	return summary;
}
