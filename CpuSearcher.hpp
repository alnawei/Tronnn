#ifndef HPP_CPU_SEARCHER
#define HPP_CPU_SEARCHER

#include "KeyWorkflow.hpp"
#include "Mode.hpp"
#include "Secp256k1.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct CpuLiveStats {
	bool paused = false;
	unsigned int threadsUsed = 0;
	double hashesPerSecond = 0.0;
	uint64_t totalHashes = 0;
	double activeElapsedSeconds = 0.0;
	uint64_t verifiedHits = 0;
};

struct CpuSearchConfig {
	Mode mode;
	bool unsafeDirectKeyMode = false;
	tron::SecpPoint basePublicKey;
	std::string basePublicKeyHex;

	unsigned int threads = 0;     // 0 = hardware_concurrency
	size_t batchSize = 256;       // Montgomery batch inversion width per thread
	uint64_t quitCount = 0;       // 0 = continuous
	double durationSeconds = 0.0; // > 0 = stop after durationSeconds
	bool benchmarkMode = false;
	bool quiet = false;

	std::string outputFile;
	std::string exportKeyFile;
	bool showPrivateKey = false;

	// Optional live telemetry & hit callbacks for GUI / controller layer (all public data only)
	std::function<void(const CpuLiveStats &)> onStats;
	std::function<void(const tron::SearchHitRecord &)> onVerifiedHit;
	std::function<void(const std::string &level, const std::string &message)> onLog;
};

struct CpuSearchSummary {
	unsigned int threadsUsed = 0;
	uint64_t verifiedHits = 0;
	uint64_t totalHashes = 0;
	double elapsedSeconds = 0.0;
	double hashesPerSecond = 0.0;
	std::vector<tron::SearchHitRecord> hits;
	std::vector<std::string> errors;
};

class CpuSearcher {
public:
	explicit CpuSearcher(CpuSearchConfig config);

	CpuSearchSummary run(std::atomic<bool> *externalStop = nullptr, std::atomic<bool> *externalPause = nullptr);

private:
	CpuSearchConfig m_config;
};

#endif /* HPP_CPU_SEARCHER */
