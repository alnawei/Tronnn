#ifndef HPP_DISPATCHER
#define HPP_DISPATCHER

#ifndef TRON_NO_OPENCL

#include "CLMemory.hpp"
#include "KeyWorkflow.hpp"
#include "Mode.hpp"
#include "OpenCLUtils.hpp"
#include "Secp256k1.hpp"
#include "SpeedSample.hpp"
#include "types.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#define PROFANITY_SPEEDSAMPLES 20

struct DeviceTuning {
	size_t worksizeLocal = 64;
	size_t worksizeMax = 0;      // 0 means inverseSize * inverseMultiple
	size_t inverseSize = 255;
	size_t inverseMultiple = 16384;

	size_t roundSize() const noexcept { return inverseSize * inverseMultiple; }
};

enum class DeviceRunState {
	Idle = 0,
	Initializing = 1,
	Running = 2,
	Paused = 3,
	Stopped = 4,
	Error = 5
};

struct DeviceLiveStatus {
	size_t deviceIndex = 0;
	std::string deviceName;
	std::string deviceType;
	DeviceRunState state = DeviceRunState::Idle;
	double hashesPerSecond = 0.0;
	uint64_t totalHashes = 0;
	double initSeconds = 0.0;
	bool usedCache = false;
};

struct LiveStatsSnapshot {
	bool paused = false;
	double totalHashesPerSecond = 0.0;
	uint64_t totalHashes = 0;
	double activeElapsedSeconds = 0.0;
	uint64_t verifiedHits = 0;
	uint64_t verificationFailures = 0;
	uint64_t droppedHits = 0;
	std::vector<DeviceLiveStatus> perDevice;
};

struct DispatchConfig {
	Mode mode;

	// Key architecture mode:
	//   - Default (unsafeDirectKeyMode == false): ONLY basePublicKey is sent to GPU; NO private key touches GPU.
	//   - Explicit legacy compatibility (unsafeDirectKeyMode == true): GPU searches from OS-CSPRNG private seeds.
	bool unsafeDirectKeyMode = false;
	tron::SecpPoint basePublicKey;
	std::string basePublicKeyHex;

	// Stop & run controls
	uint64_t quitCount = 0;      // 0 = continuous unlimited run
	double durationSeconds = 0.0; // > 0 = stop after durationSeconds (useful for benchmarks / tests)
	bool benchmarkMode = false;
	bool enableProfiling = false;
	bool quiet = false;

	// Cache controls
	bool useCache = true;
	std::string cacheDir;

	// Output controls
	std::string outputFile;      // Safe JSONL public results (public-key mode) or redacted report
	std::string exportKeyFile;   // Explicit sensitive key export (only for --unsafe-direct-key when user requests)
	bool showPrivateKey = false; // Default false: never print plaintext private key unless explicitly requested

	// Optional deterministic test seed override (used ONLY by built-in self-test with generator G, never in production!)
	std::optional<std::array<uint64_t, 4>> selfTestSeedOverride;

	// Optional live telemetry & hit callbacks for GUI / controller layer (all public data only, NEVER private keys)
	std::function<void(const LiveStatsSnapshot &)> onStats;
	std::function<void(const tron::SearchHitRecord &)> onVerifiedHit;
	std::function<void(const std::string &level, const std::string &message)> onLog;
};

struct DeviceBenchmarkMetrics {
	size_t deviceIndex = 0;
	std::string deviceName;
	std::string deviceType;
	cl_uint computeUnits = 0;
	cl_ulong globalMemBytes = 0;
	DeviceTuning tuning;
	double initSeconds = 0.0;
	double elapsedSeconds = 0.0;
	uint64_t totalHashes = 0;
	double hashesPerSecond = 0.0;
	double avgInverseKernelMs = 0.0;
	double avgIterateKernelMs = 0.0;
	uint64_t roundsCompleted = 0;
	bool usedCache = false;
};

struct DispatchRunSummary {
	uint64_t verifiedHits = 0;
	uint64_t verificationFailures = 0;
	uint64_t droppedHits = 0;
	uint64_t totalHashes = 0;
	double elapsedSeconds = 0.0;
	double totalHashesPerSecond = 0.0;
	std::vector<DeviceBenchmarkMetrics> perDevice;
	std::vector<tron::SearchHitRecord> hits;
	std::vector<std::string> errors;
};

class Dispatcher {
public:
	Dispatcher(const std::vector<ocl::DeviceInfo> &devices, const std::vector<DeviceTuning> &tunings, DispatchConfig config);
	~Dispatcher() = default;

	Dispatcher(const Dispatcher &) = delete;
	Dispatcher &operator=(const Dispatcher &) = delete;

	// Executes the search or benchmark across all configured OpenCL devices (one dedicated worker thread per device).
	// Pass external atomic stop/pause flags for cooperative pause/resume and graceful shutdown with full RAII cleanup.
	DispatchRunSummary run(std::atomic<bool> *externalStop = nullptr, std::atomic<bool> *externalPause = nullptr);

	// Auto-tunes (worksizeLocal, inverseSize, inverseMultiple) by measuring actual H/s on each device.
	static std::vector<DeviceTuning> autoTuneDevices(
		const std::vector<ocl::DeviceInfo> &devices,
		const Mode &mode,
		bool useCache,
		const std::string &cacheDir,
		double probeSecondsPerConfig = 1.5,
		bool quiet = false);

	// Formats hash rate nicely (e.g. "164.891 MH/s").
	static std::string formatSpeed(double hashesPerSecond);

	// Returns the full concatenated OpenCL kernel source string.
	static std::string fullKernelSource();

private:
	void runDeviceWorker(
		size_t slot,
		const ocl::DeviceInfo &devInfo,
		const DeviceTuning &tuning,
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
		std::chrono::steady_clock::time_point globalStart);

	std::vector<ocl::DeviceInfo> m_devices;
	std::vector<DeviceTuning> m_tunings;
	DispatchConfig m_config;
};

#endif /* TRON_NO_OPENCL */
#endif /* HPP_DISPATCHER */
