#ifndef HPP_GUI_SEARCH_CONTROLLER
#define HPP_GUI_SEARCH_CONTROLLER

#include "CpuSearcher.hpp"
#include "KeyWorkflow.hpp"
#include "Mode.hpp"
#include "SelfTest.hpp"

#ifndef TRON_NO_OPENCL
#include "Dispatcher.hpp"
#include "OpenCLUtils.hpp"
#endif

#include <QMetaType>
#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

struct GuiRuleSpec {
	QString ruleType = "suffix"; // "prefix", "suffix", "combo", "template"
	QString prefix;
	QString suffix;
	QString templateAddr;
	int prefixCount = 0;
	int suffixCount = 6;
	bool caseInsensitive = false;
	bool strictAddress = false;
	bool enabled = true;

	QString summaryText() const;
};

struct GuiDeviceSnapshot {
	int index = 0;
	QString deviceType; // "GPU", "CPU", etc.
	QString name;
	QString vendor;
	QString platform;
	QString driverVersion;
	QString openclVersion;
	uint32_t computeUnits = 0;
	uint64_t globalMemMiB = 0;
	size_t maxWorkGroupSize = 64;
	bool enabled = true;
	QString runState = "就绪";
	double currentSpeed = 0.0;
	uint64_t totalHashes = 0;
};

struct GuiHardwareOverview {
	int cpuCores = 1;
	QString cpuSummary;
	QString csprngBackend;
	bool openclCompiled = false;
	bool openclDllAvailable = false;
	bool openclHasPlatforms = false;
	size_t openclPlatformCount = 0;
	QString openclStatusText;
	QString openclDiagnostic;
	int gpuCount = 0;
	int openclCpuCount = 0;
	QVector<GuiDeviceSnapshot> devices;
};

struct GuiSearchSettings {
	QString backend = "auto"; // "auto", "opencl", "cpu"
	bool autoSelectGpu = true;
	bool includeOpenclCpu = false;
	QVector<int> enabledDeviceIndices;

	size_t worksizeLocal = 64;
	size_t worksizeMax = 0;
	size_t inverseSize = 255;
	size_t inverseMultiple = 16384;
	bool autoTune = false;
	bool useCache = true;
	QString cacheDir = ".tronaddressgen_cache";

	unsigned int cpuThreads = 0; // 0 = auto
	uint64_t quitCount = 0;      // 0 = continuous
	QString outputDir;
	QString logLevel = "INFO"; // "INFO", "WARN", "ERROR"
	bool advancedMode = false;
};

struct GuiHitItem {
	uint64_t sequence = 0;
	QString address;
	QString hash20Hex;
	QString offsetHex;
	QString basePublicKeyHex;
	QString ruleDesc;
	QString deviceLabel;
	QString hitTimestamp;
	int64_t elapsedSeconds = 0;
	bool cpuVerified = false;
};

struct GuiTelemetrySnapshot {
	QString engineState = "空闲"; // 空闲 / 初始化中 / 自动调优中 / 运行中 / 已暂停 / 正在停止 / 异常
	bool paused = false;
	QString activeBackend;
	double totalSpeed = 0.0;
	uint64_t totalHashes = 0;
	double activeElapsedSeconds = 0.0;
	uint64_t verifiedHits = 0;
	uint64_t verificationFailures = 0;
	uint64_t droppedHits = 0;
	QVector<GuiDeviceSnapshot> deviceUpdates;
};

struct GuiSelfTestSummary {
	int passed = 0;
	int failed = 0;
	int skipped = 0;
	QString csprngBackend;
	QVector<QString> lines;
};

Q_DECLARE_METATYPE(GuiRuleSpec)
Q_DECLARE_METATYPE(GuiDeviceSnapshot)
Q_DECLARE_METATYPE(GuiHardwareOverview)
Q_DECLARE_METATYPE(GuiSearchSettings)
Q_DECLARE_METATYPE(GuiHitItem)
Q_DECLARE_METATYPE(GuiTelemetrySnapshot)
Q_DECLARE_METATYPE(GuiSelfTestSummary)

// Layer 2: Business Control Layer (QObject)
// Coordinates hardware probing, public-key separation state, cooperative pause/resume/stop,
// background worker thread lifecycle, offline key recovery, and config serialization.
// NEVER holds base private key k0 or final private keys in persistent GUI memory.
class SearchController : public QObject {
	Q_OBJECT

public:
	explicit SearchController(QObject *parent = nullptr);
	~SearchController() override;

	static QString formatSpeed(double hashesPerSecond);
	static QString formatDuration(double seconds);

	// Validates a single rule specification in real time for immediate GUI feedback.
	static bool validateRuleSpec(const GuiRuleSpec &spec, QString &messageOut, bool *isWarningOut = nullptr);

	// Builds a core Mode object from enabled GUI rules.
	static bool buildCoreMode(const QVector<GuiRuleSpec> &rules, Mode &outMode, QString &errorOut, QStringList *warningsOut = nullptr);

	// Probes CPU, OS CSPRNG, OpenCL runtime/DLL, and all OpenCL devices safely.
	GuiHardwareOverview refreshHardware(bool includeOpenclCpu = true);
	GuiHardwareOverview hardwareOverview() const { return m_hardware; }

	// Public-key separation state (ONLY public key P0 is retained in GUI memory; NEVER k0!)
	bool hasPublicKey() const { return m_hasPublicKey; }
	QString publicKeyHex() const { return QString::fromStdString(m_publicKeyData.publicKeyHex); }
	QString baseAddress() const { return QString::fromStdString(m_publicKeyData.baseAddress); }
	QString publicKeySourcePath() const { return m_publicKeySourcePath; }
	// Remembers ONLY the file path (NEVER key bytes) of a base_key file created in this session for convenient Stage 3 prefill.
	QString lastGeneratedKeyPath() const { return m_lastGeneratedKeyPath; }
	QString lastRecoveryStatus() const { return m_lastRecoveryStatus; }
	uint64_t totalSessionVerifiedHits() const { return m_totalSessionVerifiedHits; }
	uint64_t totalSessionVerificationFailures() const { return m_totalSessionVerificationFailures; }

	// Writable default directory for offline key files (avoids read-only Program Files directories on Windows).
	static QString defaultKeyWorkspaceDir();
	static QString makeUniqueJsonFilePath(const QString &directory, const QString &filePrefix);

	// Stage 1: generates (k0, P0) via OS CSPRNG, writes k0 to keyOutPath (0600, no overwrite) and P0 to pubOutPath,
	// wipes k0 immediately, and loads ONLY P0 into controller memory.
	bool generateBaseKeypair(const QString &keyOutPath, const QString &pubOutPath, QString &errorOut);

	// One-click Stage 1 helper: creates timestamped non-colliding base_key/base_pub files in `directory` and loads ONLY P0.
	bool quickGenerateBaseKeypairInDir(
		const QString &directory,
		QString &outKeyPath,
		QString &outPubPath,
		QString &errorOut);

	// Loads P0 from base_pub.json (rejects files containing private_key_hex) or raw public key hex.
	bool loadPublicKeyFromFile(const QString &pubFilePath, QString &errorOut);
	bool setPublicKeyFromHex(const QString &pubHex, QString &errorOut);

	// Stage 3: transient offline recovery (caller owns RAII RecoveredKeyRecord vector whose SecretKey32 wipes on destruction).
	bool recoverKeysTransient(
		const QString &keyFilePath,
		const QByteArray &inlinePrivateKeyHexUtf8,
		const QVector<GuiHitItem> &hitsToRecover,
		std::vector<tron::RecoveredKeyRecord> &outRecovered,
		QString &errorOut);

	// Stage 3: exports already-verified recovered records exclusively (0600 / CREATE_NEW, never overwrites).
	bool exportRecoveredRecordsExclusive(
		const QString &exportPath,
		const std::vector<tron::RecoveredKeyRecord> &records,
		QString &summaryOut,
		QString &errorOut);

	// Stage 3: offline recovery & authorized export in one call (loads/wipes baseKey strictly inside call scope).
	bool recoverAndExportKeys(
		const QString &keyFilePath,
		const QByteArray &inlinePrivateKeyHexUtf8,
		const QVector<GuiHitItem> &hitsToRecover,
		const QString &exportPath,
		QString &summaryOut,
		QString &errorOut);

	// Export public-only search hits (JSONL, ZERO private keys).
	bool exportPublicHitsJsonl(const QString &path, const QVector<GuiHitItem> &hits, QString &errorOut) const;

	// Save / load search profile JSON (rules + settings + optional public key path; NEVER private keys).
	bool saveConfigProfile(
		const QString &path,
		const QVector<GuiRuleSpec> &rules,
		const GuiSearchSettings &settings,
		QString &errorOut) const;
	bool loadConfigProfile(
		const QString &path,
		QVector<GuiRuleSpec> &outRules,
		GuiSearchSettings &outSettings,
		QString &outPubFilePath,
		QString &errorOut) const;

	// Search lifecycle controls (non-blocking for GUI thread; cooperative pause/resume/stop).
	bool isRunning() const { return m_running.load(std::memory_order_acquire); }
	bool isPaused() const { return m_pauseFlag.load(std::memory_order_acquire); }
	QString currentStateText() const { return m_currentStateText; }

	bool startSearch(const QVector<GuiRuleSpec> &rules, const GuiSearchSettings &settings, QString &errorOut);
	void pauseSearch();
	void resumeSearch();
	void stopSearchAsync();
	void waitForStop(); // Safe blocking wait for window close / destructor (guarantees full OpenCL RAII teardown)

	// Background tasks for Security & Settings pages
	bool runSelfTestAsync(bool includeOpenclCpu, QString &errorOut);
	bool runAutoTuneAsync(const QVector<GuiRuleSpec> &rules, const GuiSearchSettings &settings, QString &errorOut);

signals:
	void hardwareRefreshed(const GuiHardwareOverview &overview);
	void publicKeyChanged(bool loaded, const QString &pubHex, const QString &baseAddr, const QString &sourcePath);
	void stateChanged(const QString &stateText, bool running, bool paused);
	void telemetryUpdated(const GuiTelemetrySnapshot &snapshot);
	void hitVerified(const GuiHitItem &hit);
	void logEmitted(const QString &level, const QString &message);
	void searchFinished(bool hadErrors, const QString &summaryMessage);
	void selfTestFinished(const GuiSelfTestSummary &summary);
	void autoTuneFinished(bool success, size_t bestWork, size_t bestInverseSize, size_t bestInverseMultiple, const QString &report);
	void recoveryStatusUpdated(const QString &statusText);

private:
	void emitLogSafe(const QString &level, const QString &message);
	void setStateSafe(const QString &stateText, bool running, bool paused);
	void joinWorkerIfNeeded();
	void joinAuxThreadIfNeeded();

	GuiHardwareOverview m_hardware;
#ifndef TRON_NO_OPENCL
	std::vector<ocl::DeviceInfo> m_cachedOpenclDevices;
#endif

	bool m_hasPublicKey = false;
	tron::PublicKeyFileData m_publicKeyData;
	QString m_publicKeySourcePath;
	QString m_lastGeneratedKeyPath; // Path string ONLY (never holds key material)
	QString m_lastRecoveryStatus = "尚未执行离线还原（就绪）";

	std::atomic<bool> m_running{false};
	std::atomic<bool> m_stopFlag{false};
	std::atomic<bool> m_pauseFlag{false};
	std::atomic<bool> m_auxRunning{false};
	std::atomic<uint64_t> m_hitSequence{0};
	uint64_t m_totalSessionVerifiedHits = 0;
	uint64_t m_totalSessionVerificationFailures = 0;
	QString m_currentStateText = "空闲";

	std::thread m_workerThread;
	std::thread m_auxThread;
	mutable std::mutex m_stateMutex;
};

#endif /* HPP_GUI_SEARCH_CONTROLLER */
