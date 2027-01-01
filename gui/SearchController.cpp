#include "SearchController.hpp"

#include "CryptoSecure.hpp"
#include "TronAddress.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <set>
#include <sstream>
#include <thread>

namespace {

QString deviceRunStateToText(DeviceRunState st) {
	switch (st) {
		case DeviceRunState::Idle: return "空闲";
		case DeviceRunState::Initializing: return "初始化中";
		case DeviceRunState::Running: return "运行中";
		case DeviceRunState::Paused: return "已暂停";
		case DeviceRunState::Stopped: return "已停止";
		case DeviceRunState::Error: return "异常";
		default: return "未知";
	}
}

void recomputeModePrefilters(Mode &m) {
	m.matchingCount = static_cast<cl_uint>(m.rules.size());
	m.enablePrefixTop64Prefilter = !m.rules.empty();
	m.suffixPrefilterDepth = m.rules.empty() ? 0U : 2U;

	for (const auto &r : m.rules) {
		if (r.caseInsensitive || r.prefixCount < 2) {
			m.enablePrefixTop64Prefilter = false;
		}
		if (r.caseInsensitive || r.suffixCount == 0) {
			m.suffixPrefilterDepth = 0U;
		} else if (r.suffixCount == 1) {
			m.suffixPrefilterDepth = std::min<uint32_t>(m.suffixPrefilterDepth, 1U);
		}
	}
}

} // namespace

QString GuiRuleSpec::summaryText() const {
	QString desc;
	if (ruleType == "prefix") {
		desc = QString("前缀: %1").arg(prefix);
	} else if (ruleType == "suffix") {
		desc = QString("后缀: %1").arg(suffix);
	} else if (ruleType == "combo") {
		desc = QString("组合: %1 ... %2").arg(prefix, suffix);
	} else {
		desc = QString("模板: %1 (前%2/后%3)").arg(templateAddr).arg(prefixCount).arg(suffixCount);
	}
	if (caseInsensitive) {
		desc += " [不区分大小写]";
	}
	if (ruleType == "template" && strictAddress) {
		desc += " [严格校验和]";
	}
	return desc;
}

SearchController::SearchController(QObject *parent) : QObject(parent) {
	qRegisterMetaType<GuiRuleSpec>("GuiRuleSpec");
	qRegisterMetaType<GuiDeviceSnapshot>("GuiDeviceSnapshot");
	qRegisterMetaType<GuiHardwareOverview>("GuiHardwareOverview");
	qRegisterMetaType<GuiSearchSettings>("GuiSearchSettings");
	qRegisterMetaType<GuiHitItem>("GuiHitItem");
	qRegisterMetaType<GuiTelemetrySnapshot>("GuiTelemetrySnapshot");
	qRegisterMetaType<GuiSelfTestSummary>("GuiSelfTestSummary");
}

SearchController::~SearchController() {
	waitForStop();
	joinAuxThreadIfNeeded();
}

QString SearchController::formatSpeed(double hashesPerSecond) {
	static const char *units[] = {"H/s", "KH/s", "MH/s", "GH/s", "TH/s"};
	double f = std::max(0.0, hashesPerSecond);
	size_t idx = 0;
	while (f >= 1000.0 && idx < 4) {
		f /= 1000.0;
		++idx;
	}
	return QString("%1 %2").arg(f, 0, 'f', 3).arg(units[idx]);
}

QString SearchController::formatDuration(double seconds) {
	const int64_t totalSec = std::max<int64_t>(0, static_cast<int64_t>(std::llround(seconds)));
	const int64_t h = totalSec / 3600;
	const int64_t m = (totalSec % 3600) / 60;
	const int64_t s = totalSec % 60;
	return QString("%1:%2:%3")
		.arg(h, 2, 10, QLatin1Char('0'))
		.arg(m, 2, 10, QLatin1Char('0'))
		.arg(s, 2, 10, QLatin1Char('0'));
}

bool SearchController::validateRuleSpec(const GuiRuleSpec &spec, QString &messageOut, bool *isWarningOut) {
	if (isWarningOut) *isWarningOut = false;
	try {
		ModeBuildOptions opts;
		opts.caseInsensitive = spec.caseInsensitive;
		opts.strictAddressChecksum = spec.strictAddress;

		if (spec.ruleType == "prefix") {
			const QString p = spec.prefix.trimmed();
			if (p.isEmpty()) {
				messageOut = "请输入以 'T' 开头的 Base58 前缀（1–10 位）。";
				return false;
			}
			opts.directPrefix = p.toStdString();
		} else if (spec.ruleType == "suffix") {
			const QString s = spec.suffix.trimmed();
			if (s.isEmpty()) {
				messageOut = "请输入合法的 Base58 后缀（1–10 位）。";
				return false;
			}
			opts.directSuffix = s.toStdString();
		} else if (spec.ruleType == "combo") {
			const QString p = spec.prefix.trimmed();
			const QString s = spec.suffix.trimmed();
			if (p.isEmpty() || s.isEmpty()) {
				messageOut = "组合匹配需同时填写前缀与后缀。";
				return false;
			}
			opts.directRules.push_back((p + ":" + s).toStdString());
		} else if (spec.ruleType == "template") {
			const QString t = spec.templateAddr.trimmed();
			if (t.isEmpty()) {
				messageOut = "请输入 34 位 TRON 地址或模板。";
				return false;
			}
			if (spec.prefixCount == 0 && spec.suffixCount == 0) {
				messageOut = "前缀长度与后缀长度不能同时为 0。";
				return false;
			}
			opts.matchingInput = t.toStdString();
			opts.prefixCount = static_cast<uint32_t>(std::max(0, spec.prefixCount));
			opts.suffixCount = static_cast<uint32_t>(std::max(0, spec.suffixCount));
			opts.prefixCountSpecified = true;
			opts.suffixCountSpecified = true;
		} else {
			messageOut = "未知的规则类型。";
			return false;
		}

		std::vector<std::string> warnings;
		const Mode m = Mode::build(opts, &warnings);
		if (m.empty()) {
			messageOut = "未生成有效匹配规则。";
			return false;
		}
		if (!warnings.empty()) {
			if (isWarningOut) *isWarningOut = true;
			messageOut = "格式有效（提示：" + QString::fromStdString(warnings[0]) + "）";
		} else {
			messageOut = "格式校验通过：" + QString::fromStdString(m.rules[0].description);
		}
		return true;
	} catch (const std::exception &e) {
		messageOut = QString::fromUtf8(e.what());
		return false;
	}
}

bool SearchController::buildCoreMode(
	const QVector<GuiRuleSpec> &rules,
	Mode &outMode,
	QString &errorOut,
	QStringList *warningsOut) {
	Mode combined;
	std::set<std::string> seen;

	for (int i = 0; i < rules.size(); ++i) {
		const auto &spec = rules[i];
		if (!spec.enabled) {
			continue;
		}
		try {
			ModeBuildOptions opts;
			opts.caseInsensitive = spec.caseInsensitive;
			opts.strictAddressChecksum = spec.strictAddress;
			if (spec.ruleType == "prefix") {
				opts.directPrefix = spec.prefix.trimmed().toStdString();
			} else if (spec.ruleType == "suffix") {
				opts.directSuffix = spec.suffix.trimmed().toStdString();
			} else if (spec.ruleType == "combo") {
				opts.directRules.push_back((spec.prefix.trimmed() + ":" + spec.suffix.trimmed()).toStdString());
			} else if (spec.ruleType == "template") {
				opts.matchingInput = spec.templateAddr.trimmed().toStdString();
				opts.prefixCount = static_cast<uint32_t>(std::max(0, spec.prefixCount));
				opts.suffixCount = static_cast<uint32_t>(std::max(0, spec.suffixCount));
				opts.prefixCountSpecified = true;
				opts.suffixCountSpecified = true;
			}
			std::vector<std::string> warns;
			Mode sub = Mode::build(opts, &warns);
			if (warningsOut) {
				for (const auto &w : warns) {
					warningsOut->push_back(QString::fromStdString(w));
				}
			}
			for (const auto &r : sub.rules) {
				if (seen.insert(r.canonicalKey).second) {
					if (combined.rules.size() >= Mode::MAX_RULES) {
						errorOut = QString("启用的匹配规则总数超过上限 %1 条。").arg(Mode::MAX_RULES);
						return false;
					}
					combined.rules.push_back(r);
				} else {
					++combined.duplicatesRemoved;
				}
			}
		} catch (const std::exception &e) {
			errorOut = QString("第 %1 条规则无效：%2").arg(i + 1).arg(QString::fromUtf8(e.what()));
			return false;
		}
	}

	if (combined.rules.empty()) {
		errorOut = "请至少启用一条有效的地址匹配规则。";
		return false;
	}

	recomputeModePrefilters(combined);
	outMode = std::move(combined);
	return true;
}

GuiHardwareOverview SearchController::refreshHardware(bool includeOpenclCpu) {
	GuiHardwareOverview ov;
	const unsigned int cores = std::max(1U, std::thread::hardware_concurrency());
	ov.cpuCores = static_cast<int>(cores);
	ov.cpuSummary = QString("%1 逻辑核心（支持多线程 Montgomery 批量求逆 CPU 后端）").arg(cores);
	ov.csprngBackend = QString::fromStdString(tron::csprngBackendName());

#ifndef TRON_NO_OPENCL
	ov.openclCompiled = true;
	const ocl::RuntimeStatus rt = ocl::probeRuntimeStatus();
	ov.openclDllAvailable = rt.dllAvailable;
	ov.openclHasPlatforms = rt.hasPlatforms;
	ov.openclPlatformCount = rt.platformCount;
	ov.openclStatusText = QString::fromStdString(rt.summary);
	ov.openclDiagnostic = QString::fromStdString(rt.diagnostic);

	m_cachedOpenclDevices.clear();
	if (rt.dllAvailable && rt.hasPlatforms) {
		try {
			const cl_device_type filter = includeOpenclCpu ? CL_DEVICE_TYPE_ALL : CL_DEVICE_TYPE_GPU;
			m_cachedOpenclDevices = ocl::enumerateDevices(filter);
			for (const auto &d : m_cachedOpenclDevices) {
				GuiDeviceSnapshot snap;
				snap.index = static_cast<int>(d.index);
				snap.deviceType = QString::fromStdString(ocl::deviceTypeToString(d.deviceType));
				snap.name = QString::fromStdString(d.deviceName);
				snap.vendor = QString::fromStdString(d.deviceVendor);
				snap.platform = QString::fromStdString(d.platformName);
				snap.driverVersion = QString::fromStdString(d.driverVersion);
				snap.openclVersion = QString::fromStdString(d.deviceVersion);
				snap.computeUnits = d.computeUnits;
				snap.globalMemMiB = d.globalMemBytes / (1024ULL * 1024ULL);
				snap.maxWorkGroupSize = d.maxWorkGroupSize;
				snap.enabled = (d.deviceType & CL_DEVICE_TYPE_GPU) != 0;
				snap.runState = snap.enabled ? "就绪" : "备用 (OpenCL CPU)";
				if (d.deviceType & CL_DEVICE_TYPE_GPU) {
					++ov.gpuCount;
				} else if (d.deviceType & CL_DEVICE_TYPE_CPU) {
					++ov.openclCpuCount;
				}
				ov.devices.push_back(std::move(snap));
			}
			if (ov.gpuCount == 0 && ov.openclDiagnostic.isEmpty()) {
				ov.openclDiagnostic =
					"当前系统未检测到可用的 OpenCL 物理 GPU（独立显卡）。请确认已安装最新 NVIDIA / AMD / Intel 显卡驱动；如无独立显卡，可使用多线程 CPU 后端或启用 OpenCL CPU 设备进行验证。";
			}
		} catch (const std::exception &e) {
			ov.openclDiagnostic = QString("枚举 OpenCL 设备异常：%1").arg(QString::fromUtf8(e.what()));
		}
	}
#else
	ov.openclCompiled = false;
	ov.openclDllAvailable = false;
	ov.openclHasPlatforms = false;
	ov.openclStatusText = "当前构建未启用 OpenCL（纯 CPU 版本）";
	ov.openclDiagnostic = "此安装包为纯 CPU 版本，未链接 OpenCL 支持。";
#endif

	m_hardware = ov;
	emit hardwareRefreshed(m_hardware);
	return m_hardware;
}

QString SearchController::defaultKeyWorkspaceDir() {
	QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
	if (docs.isEmpty()) {
		docs = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
	}
	if (docs.isEmpty()) {
		docs = QDir::currentPath();
	}
	return QDir(docs).filePath("TronAddressGen_Keys");
}

QString SearchController::makeUniqueJsonFilePath(const QString &directory, const QString &filePrefix) {
	const QString baseDir = directory.trimmed().isEmpty() ? defaultKeyWorkspaceDir() : directory.trimmed();
	const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
	QDir dir(baseDir);
	QString candidate = dir.filePath(QString("%1_%2.json").arg(filePrefix, stamp));
	int suffix = 1;
	while (QFile::exists(candidate)) {
		candidate = dir.filePath(QString("%1_%2_%3.json").arg(filePrefix, stamp).arg(suffix++));
	}
	return candidate;
}

bool SearchController::generateBaseKeypair(const QString &keyOutPath, const QString &pubOutPath, QString &errorOut) {
	if (isRunning()) {
		errorOut = "请先停止当前搜索任务，再更换基础密钥对。";
		return false;
	}
	// Ensure parent directories exist so first-time users never fail on missing folders
	QFileInfo keyInfo(keyOutPath);
	QFileInfo pubInfo(pubOutPath);
	if (!keyInfo.dir().exists()) {
		keyInfo.dir().mkpath(".");
	}
	if (!pubInfo.dir().exists()) {
		pubInfo.dir().mkpath(".");
	}

	std::string err;
	tron::PublicKeyFileData pubData;
	if (!tron::generateBaseKeypairToFiles(keyOutPath.toStdString(), pubOutPath.toStdString(), &pubData, &err)) {
		errorOut = QString::fromStdString(err);
		return false;
	}

	m_publicKeyData = std::move(pubData);
	m_hasPublicKey = true;
	m_publicKeySourcePath = pubOutPath;
	m_lastGeneratedKeyPath = keyOutPath; // Remembers file path ONLY (NEVER key bytes)
	emit publicKeyChanged(true, publicKeyHex(), baseAddress(), m_publicKeySourcePath);
	emitLogSafe("INFO", QString("已使用 %1 离线生成基础密钥对；基础私钥已安全写入独占文件（已从 GUI 内存清零），已加载基础公钥 %2...")
		.arg(QString::fromStdString(tron::csprngBackendName()), publicKeyHex().left(16)));
	return true;
}

bool SearchController::quickGenerateBaseKeypairInDir(
	const QString &directory,
	QString &outKeyPath,
	QString &outPubPath,
	QString &errorOut) {
	const QString targetDir = directory.trimmed().isEmpty() ? defaultKeyWorkspaceDir() : directory.trimmed();
	QDir dir(targetDir);
	if (!dir.exists() && !dir.mkpath(".")) {
		errorOut = QString("无法创建本地密钥目录：%1").arg(targetDir);
		return false;
	}

	const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
	QString keyCandidate = dir.filePath(QString("base_key_%1.json").arg(stamp));
	QString pubCandidate = dir.filePath(QString("base_pub_%1.json").arg(stamp));
	int suffix = 1;
	while (QFile::exists(keyCandidate) || QFile::exists(pubCandidate)) {
		keyCandidate = dir.filePath(QString("base_key_%1_%2.json").arg(stamp).arg(suffix));
		pubCandidate = dir.filePath(QString("base_pub_%1_%2.json").arg(stamp).arg(suffix));
		++suffix;
	}

	if (!generateBaseKeypair(keyCandidate, pubCandidate, errorOut)) {
		return false;
	}
	outKeyPath = keyCandidate;
	outPubPath = pubCandidate;
	return true;
}

bool SearchController::loadPublicKeyFromFile(const QString &pubFilePath, QString &errorOut) {
	if (isRunning()) {
		errorOut = "请先停止当前搜索任务，再更换基础公钥。";
		return false;
	}
	try {
		m_publicKeyData = tron::loadPublicKeyFile(pubFilePath.toStdString());
		m_hasPublicKey = true;
		m_publicKeySourcePath = pubFilePath;
		m_lastGeneratedKeyPath.clear();
		emit publicKeyChanged(true, publicKeyHex(), baseAddress(), m_publicKeySourcePath);
		emitLogSafe("INFO", QString("已加载基础公钥文件（不含私钥）：%1...").arg(publicKeyHex().left(16)));
		return true;
	} catch (const std::exception &e) {
		errorOut = QString::fromUtf8(e.what());
		return false;
	}
}

bool SearchController::setPublicKeyFromHex(const QString &pubHex, QString &errorOut) {
	if (isRunning()) {
		errorOut = "请先停止当前搜索任务，再更换基础公钥。";
		return false;
	}
	std::string err;
	const auto pt = tron::parsePublicKeyHex(pubHex.trimmed().toStdString(), &err);
	if (!pt) {
		errorOut = QString::fromStdString(err);
		return false;
	}
	m_publicKeyData.publicKey = *pt;
	m_publicKeyData.publicKeyHex = pt->toHexUncompressed();
	m_publicKeyData.baseAddress = tron::publicKeyToTronAddress(*pt);
	m_hasPublicKey = true;
	m_publicKeySourcePath = "(手动输入公钥)";
	m_lastGeneratedKeyPath.clear();
	emit publicKeyChanged(true, publicKeyHex(), baseAddress(), m_publicKeySourcePath);
	emitLogSafe("INFO", QString("已加载手动指定的基础公钥：%1...").arg(publicKeyHex().left(16)));
	return true;
}

bool SearchController::recoverKeysTransient(
	const QString &keyFilePath,
	const QByteArray &inlinePrivateKeyHexUtf8,
	const QVector<GuiHitItem> &hitsToRecover,
	std::vector<tron::RecoveredKeyRecord> &outRecovered,
	QString &errorOut) {
	outRecovered.clear();
	if (hitsToRecover.isEmpty()) {
		errorOut = "未选择任何待还原的命中记录。";
		return false;
	}

	// Load base private key transiently into RAII SecretKey32 (automatically wiped on function exit!)
	tron::SecretKey32 baseKey;
	std::string err;
	if (!keyFilePath.trimmed().isEmpty()) {
		if (!tron::loadBasePrivateKeyFile(keyFilePath.toStdString(), baseKey, nullptr, &err)) {
			errorOut = QString("加载基础私钥文件失败：%1").arg(QString::fromStdString(err));
			return false;
		}
	} else if (!inlinePrivateKeyHexUtf8.isEmpty()) {
		tron::ScopedSecretString rawHex(std::string(inlinePrivateKeyHexUtf8.constData(), static_cast<size_t>(inlinePrivateKeyHexUtf8.size())));
		const auto parsed = tron::Uint256::fromHex(rawHex.str(), true);
		rawHex.wipe();
		if (!parsed || !tron::isValidPrivateKey(*parsed)) {
			errorOut = "手动输入的基础私钥格式非法（需为合法 secp256k1 范围 [1, n-1] 内的 64 位十六进制）。";
			return false;
		}
		baseKey.bytes = parsed->toBeBytes();
	} else {
		errorOut = "请选择离线基础私钥文件（base_key.json）或输入基础私钥。";
		return false;
	}

	std::vector<tron::SearchHitRecord> targets;
	targets.reserve(static_cast<size_t>(hitsToRecover.size()));
	for (const auto &h : hitsToRecover) {
		tron::SearchHitRecord rec;
		rec.address = h.address.toStdString();
		rec.hash20Hex = h.hash20Hex.toStdString();
		rec.offsetHex = h.offsetHex.toStdString();
		rec.basePublicKeyHex = h.basePublicKeyHex.toStdString();
		rec.ruleDesc = h.ruleDesc.toStdString();
		rec.deviceLabel = h.deviceLabel.toStdString();
		rec.hitTimestamp = h.hitTimestamp.toStdString();
		rec.elapsedSeconds = h.elapsedSeconds;
		rec.cpuVerified = h.cpuVerified;
		targets.push_back(std::move(rec));
	}

	const bool ok = tron::recoverSearchHitsOffline(baseKey, targets, outRecovered, &err);
	baseKey.wipe();
	if (!ok) {
		outRecovered.clear();
		m_lastRecoveryStatus = QString("最近一次离线还原失败：%1").arg(QString::fromStdString(err));
		emit recoveryStatusUpdated(m_lastRecoveryStatus);
		emitLogSafe("ERROR", m_lastRecoveryStatus);
		errorOut = QString::fromStdString(err);
		return false;
	}

	m_lastRecoveryStatus = QString("最近还原成功：%1 条（%2，双路径校验 PASS）")
		.arg(outRecovered.size())
		.arg(QString::fromStdString(tron::currentLocalTimestamp()));
	emit recoveryStatusUpdated(m_lastRecoveryStatus);
	emitLogSafe("INFO", QString("已完成 %1 条命中记录的本地离线双路径还原复核（私钥未记录于日志）。").arg(outRecovered.size()));
	return true;
}

bool SearchController::exportRecoveredRecordsExclusive(
	const QString &exportPath,
	const std::vector<tron::RecoveredKeyRecord> &records,
	QString &summaryOut,
	QString &errorOut) {
	if (records.empty()) {
		errorOut = "没有可导出的已验证私钥记录。";
		return false;
	}
	if (exportPath.trimmed().isEmpty()) {
		errorOut = "必须明确指定导出私钥的目标文件路径（禁止覆盖已有文件）。";
		return false;
	}

	QFileInfo expInfo(exportPath.trimmed());
	if (!expInfo.dir().exists()) {
		expInfo.dir().mkpath(".");
	}

	try {
		tron::exportRecoveredKeysExclusive(exportPath.trimmed().toStdString(), records);
	} catch (const std::exception &e) {
		errorOut = QString("导出私钥文件失败：%1").arg(QString::fromUtf8(e.what()));
		return false;
	}

	summaryOut = QString("离线还原与双路径独立校验通过（共 %1 条），已安全导出至：%2（独占写入、限权保护，内存中敏感数据将在关闭窗口后清零）。")
		.arg(records.size())
		.arg(exportPath.trimmed());
	emitLogSafe("INFO", QString("已独占导出 %1 条已复核私钥至目标文件（私钥未记录于日志）。").arg(records.size()));
	return true;
}

bool SearchController::recoverAndExportKeys(
	const QString &keyFilePath,
	const QByteArray &inlinePrivateKeyHexUtf8,
	const QVector<GuiHitItem> &hitsToRecover,
	const QString &exportPath,
	QString &summaryOut,
	QString &errorOut) {
	if (exportPath.trimmed().isEmpty()) {
		errorOut = "必须明确指定导出私钥的目标文件路径（禁止覆盖已有文件）。";
		return false;
	}
	std::vector<tron::RecoveredKeyRecord> recovered;
	if (!recoverKeysTransient(keyFilePath, inlinePrivateKeyHexUtf8, hitsToRecover, recovered, errorOut)) {
		return false;
	}
	const bool ok = exportRecoveredRecordsExclusive(exportPath, recovered, summaryOut, errorOut);
	recovered.clear(); // SecretKey32 RAII wipe
	return ok;
}

bool SearchController::exportPublicHitsJsonl(const QString &path, const QVector<GuiHitItem> &hits, QString &errorOut) const {
	if (hits.isEmpty()) {
		errorOut = "当前没有可导出的搜索结果。";
		return false;
	}
	try {
		for (const auto &h : hits) {
			tron::SearchHitRecord rec;
			rec.address = h.address.toStdString();
			rec.hash20Hex = h.hash20Hex.toStdString();
			rec.offsetHex = h.offsetHex.toStdString();
			rec.basePublicKeyHex = h.basePublicKeyHex.toStdString();
			rec.ruleDesc = h.ruleDesc.toStdString();
			rec.deviceLabel = h.deviceLabel.toStdString();
			rec.hitTimestamp = h.hitTimestamp.toStdString();
			rec.elapsedSeconds = h.elapsedSeconds;
			rec.cpuVerified = h.cpuVerified;
			tron::appendPublicSearchResultJsonl(path.toStdString(), rec);
		}
		return true;
	} catch (const std::exception &e) {
		errorOut = QString::fromUtf8(e.what());
		return false;
	}
}

bool SearchController::saveConfigProfile(
	const QString &path,
	const QVector<GuiRuleSpec> &rules,
	const GuiSearchSettings &settings,
	QString &errorOut) const {
	QJsonObject root;
	root["version"] = 1;
	root["type"] = "tronaddressgen_gui_profile";
	root["note"] = "Public search profile only. Never contains private keys.";
	if (m_hasPublicKey && !m_publicKeySourcePath.isEmpty() && !m_publicKeySourcePath.startsWith('(')) {
		root["pub_file"] = m_publicKeySourcePath;
	}

	QJsonArray rulesArr;
	for (const auto &r : rules) {
		QJsonObject ro;
		ro["rule_type"] = r.ruleType;
		ro["prefix"] = r.prefix;
		ro["suffix"] = r.suffix;
		ro["template_addr"] = r.templateAddr;
		ro["prefix_count"] = r.prefixCount;
		ro["suffix_count"] = r.suffixCount;
		ro["case_insensitive"] = r.caseInsensitive;
		ro["strict_address"] = r.strictAddress;
		ro["enabled"] = r.enabled;
		rulesArr.append(ro);
	}
	root["rules"] = rulesArr;

	QJsonObject so;
	so["backend"] = settings.backend;
	so["auto_select_gpu"] = settings.autoSelectGpu;
	so["include_opencl_cpu"] = settings.includeOpenclCpu;
	QJsonArray devIdxArr;
	for (int idx : settings.enabledDeviceIndices) devIdxArr.append(idx);
	so["enabled_devices"] = devIdxArr;
	so["worksize_local"] = static_cast<qint64>(settings.worksizeLocal);
	so["worksize_max"] = static_cast<qint64>(settings.worksizeMax);
	so["inverse_size"] = static_cast<qint64>(settings.inverseSize);
	so["inverse_multiple"] = static_cast<qint64>(settings.inverseMultiple);
	so["auto_tune"] = settings.autoTune;
	so["use_cache"] = settings.useCache;
	so["cache_dir"] = settings.cacheDir;
	so["cpu_threads"] = static_cast<int>(settings.cpuThreads);
	so["quit_count"] = static_cast<qint64>(settings.quitCount);
	so["output_dir"] = settings.outputDir;
	so["log_level"] = settings.logLevel;
	so["advanced_mode"] = settings.advancedMode;
	root["settings"] = so;

	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		errorOut = QString("无法写入配置文件：%1").arg(file.errorString());
		return false;
	}
	const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
	if (file.write(bytes) != bytes.size()) {
		errorOut = "写入配置文件不完整。";
		return false;
	}
	return true;
}

bool SearchController::loadConfigProfile(
	const QString &path,
	QVector<GuiRuleSpec> &outRules,
	GuiSearchSettings &outSettings,
	QString &outPubFilePath,
	QString &errorOut) const {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		errorOut = QString("无法打开配置文件：%1").arg(file.errorString());
		return false;
	}
	QJsonParseError parseErr{};
	const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
	if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
		errorOut = QString("配置文件 JSON 解析失败：%1").arg(parseErr.errorString());
		return false;
	}
	const QJsonObject root = doc.object();
	if (root.contains("private_key_hex")) {
		errorOut = "安全拦截：拒绝将包含 private_key_hex 的私钥文件作为搜索配置加载。";
		return false;
	}

	outPubFilePath = root.value("pub_file").toString();
	outRules.clear();
	for (const auto &v : root.value("rules").toArray()) {
		const QJsonObject ro = v.toObject();
		GuiRuleSpec r;
		r.ruleType = ro.value("rule_type").toString("suffix");
		r.prefix = ro.value("prefix").toString();
		r.suffix = ro.value("suffix").toString();
		r.templateAddr = ro.value("template_addr").toString();
		r.prefixCount = ro.value("prefix_count").toInt(0);
		r.suffixCount = ro.value("suffix_count").toInt(6);
		r.caseInsensitive = ro.value("case_insensitive").toBool(false);
		r.strictAddress = ro.value("strict_address").toBool(false);
		r.enabled = ro.value("enabled").toBool(true);
		outRules.push_back(std::move(r));
	}

	const QJsonObject so = root.value("settings").toObject();
	GuiSearchSettings s;
	s.backend = so.value("backend").toString("auto");
	s.autoSelectGpu = so.value("auto_select_gpu").toBool(true);
	s.includeOpenclCpu = so.value("include_opencl_cpu").toBool(false);
	for (const auto &v : so.value("enabled_devices").toArray()) {
		s.enabledDeviceIndices.push_back(v.toInt());
	}
	s.worksizeLocal = static_cast<size_t>(std::max<qint64>(0, so.value("worksize_local").toInteger(64)));
	s.worksizeMax = static_cast<size_t>(std::max<qint64>(0, so.value("worksize_max").toInteger(0)));
	s.inverseSize = static_cast<size_t>(std::clamp<qint64>(so.value("inverse_size").toInteger(255), 1, 1024));
	s.inverseMultiple = static_cast<size_t>(std::max<qint64>(1, so.value("inverse_multiple").toInteger(16384)));
	s.autoTune = so.value("auto_tune").toBool(false);
	s.useCache = so.value("use_cache").toBool(true);
	s.cacheDir = so.value("cache_dir").toString(".tronaddressgen_cache");
	s.cpuThreads = static_cast<unsigned int>(std::max(0, so.value("cpu_threads").toInt(0)));
	s.quitCount = static_cast<uint64_t>(std::max<qint64>(0, so.value("quit_count").toInteger(0)));
	s.outputDir = so.value("output_dir").toString();
	s.logLevel = so.value("log_level").toString("INFO");
	s.advancedMode = so.value("advanced_mode").toBool(false);
	outSettings = std::move(s);
	return true;
}

bool SearchController::startSearch(const QVector<GuiRuleSpec> &rules, const GuiSearchSettings &settings, QString &errorOut) {
	if (isRunning()) {
		errorOut = "搜索任务已在运行中。";
		return false;
	}
	if (m_auxRunning.load(std::memory_order_acquire)) {
		errorOut = "请等待当前自检或自动调优任务完成后再启动搜索。";
		return false;
	}
	if (!m_hasPublicKey) {
		errorOut = "尚未加载基础公钥（P0）。请先在“安全中心”离线生成基础密钥对或加载 base_pub.json（基础私钥绝不进入 GPU）。";
		return false;
	}

	Mode mode;
	QStringList warnings;
	if (!buildCoreMode(rules, mode, errorOut, &warnings)) {
		return false;
	}
	for (const auto &w : warnings) {
		emitLogSafe("WARN", w);
	}

	// Ensure hardware list is up to date
	if (m_hardware.cpuCores <= 0 || (!m_hardware.openclCompiled && m_hardware.openclStatusText.isEmpty())) {
		refreshHardware(true);
	}

	// Decide execution backend truthfully (NEVER pretend GPU is active when missing!)
	bool useOpenCL = false;
#ifndef TRON_NO_OPENCL
	std::vector<ocl::DeviceInfo> selectedDevs;
	if (settings.backend != "cpu") {
		if (!m_hardware.openclDllAvailable || !m_hardware.openclHasPlatforms) {
			if (settings.backend == "opencl") {
				errorOut = "无法启动 OpenCL GPU 搜索：" + m_hardware.openclDiagnostic;
				return false;
			}
			emitLogSafe("WARN", "未检测到 OpenCL 运行时/平台，已自动回退至多线程 CPU 后端。");
		} else {
			for (const auto &d : m_cachedOpenclDevices) {
				const bool isGpu = (d.deviceType & CL_DEVICE_TYPE_GPU) != 0;
				if (!settings.includeOpenclCpu && !isGpu) {
					continue;
				}
				if (settings.autoSelectGpu) {
					if (isGpu || settings.includeOpenclCpu) {
						selectedDevs.push_back(d);
					}
				} else {
					if (settings.enabledDeviceIndices.contains(static_cast<int>(d.index))) {
						selectedDevs.push_back(d);
					}
				}
			}

			if (!selectedDevs.empty()) {
				useOpenCL = true;
			} else if (settings.backend == "opencl") {
				if (m_hardware.gpuCount == 0 && !settings.includeOpenclCpu) {
					errorOut = "未检测到可用的物理 OpenCL GPU，且未勾选 OpenCL CPU 设备。请安装兼容显卡驱动，或切换至多线程 CPU 后端。";
				} else {
					errorOut = "未勾选任何要运行的 OpenCL 设备。请在“GPU 设备管理”页面至少启用一张设备。";
				}
				return false;
			} else {
				emitLogSafe("WARN", "未检测到可用 OpenCL GPU，已明确切换至多线程 CPU 后端运行。");
			}
		}
	}
#else
	if (settings.backend == "opencl") {
		errorOut = "当前为纯 CPU 构建，未包含 OpenCL 后端。";
		return false;
	}
#endif

	// Prepare optional auto-save public JSONL path in outputDir
	std::string autoOutputFile;
	if (!settings.outputDir.trimmed().isEmpty()) {
		QDir dir(settings.outputDir.trimmed());
		if (!dir.exists() && !dir.mkpath(".")) {
			errorOut = "无法创建结果保存目录：" + settings.outputDir;
			return false;
		}
		autoOutputFile = dir.filePath("tron_hits_public.jsonl").toStdString();
	}

	joinWorkerIfNeeded();
	m_stopFlag.store(false, std::memory_order_release);
	m_pauseFlag.store(false, std::memory_order_release);
	m_running.store(true, std::memory_order_release);

	const tron::PublicKeyFileData pubSnapshot = m_publicKeyData;
	const GuiSearchSettings cfgCopy = settings;

	setStateSafe("初始化中", true, false);

#ifndef TRON_NO_OPENCL
	if (useOpenCL) {
		m_workerThread = std::thread([this, mode = std::move(mode), selectedDevs = std::move(selectedDevs),
		                              pubSnapshot, cfgCopy, autoOutputFile]() mutable {
			bool hadErrors = false;
			QString finishSummary;
			try {
				std::vector<DeviceTuning> tunings;
				if (cfgCopy.autoTune) {
					setStateSafe("自动调优中", true, false);
					emitLogSafe("INFO", "正在对已选 OpenCL 设备执行短时吞吐自动调优...");
					tunings = Dispatcher::autoTuneDevices(
						selectedDevs, mode, cfgCopy.useCache, cfgCopy.cacheDir.toStdString(), 1.0, true);
					for (size_t i = 0; i < selectedDevs.size() && i < tunings.size(); ++i) {
						emitLogSafe(
							"INFO",
							QString("设备 #%1 自动调优参数: work=%2, inverse-size=%3, inverse-multiple=%4")
								.arg(selectedDevs[i].index)
								.arg(tunings[i].worksizeLocal)
								.arg(tunings[i].inverseSize)
								.arg(tunings[i].inverseMultiple));
					}
				} else {
					tunings.reserve(selectedDevs.size());
					for (const auto &d : selectedDevs) {
						DeviceTuning t;
						const bool isCpuDev = (d.deviceType & CL_DEVICE_TYPE_CPU) != 0;
						t.worksizeLocal = isCpuDev ? 0 : cfgCopy.worksizeLocal;
						t.worksizeMax = cfgCopy.worksizeMax;
						t.inverseSize = cfgCopy.inverseSize;
						t.inverseMultiple = isCpuDev ? std::min<size_t>(cfgCopy.inverseMultiple, 64) : cfgCopy.inverseMultiple;
						tunings.push_back(t);
					}
				}

				if (m_stopFlag.load(std::memory_order_acquire)) {
					finishSummary = "搜索已在启动前取消。";
				} else {
					DispatchConfig dcfg;
					dcfg.mode = mode;
					dcfg.unsafeDirectKeyMode = false; // Strictly public-key separation in GUI!
					dcfg.basePublicKey = pubSnapshot.publicKey;
					dcfg.basePublicKeyHex = pubSnapshot.publicKeyHex;
					dcfg.quitCount = cfgCopy.quitCount;
					dcfg.useCache = cfgCopy.useCache;
					dcfg.cacheDir = cfgCopy.cacheDir.toStdString();
					dcfg.outputFile = autoOutputFile;
					dcfg.quiet = true;

					const QString backendLabel =
						(selectedDevs[0].deviceType & CL_DEVICE_TYPE_GPU)
							? QString("OpenCL GPU (%1 张设备)").arg(selectedDevs.size())
							: QString("OpenCL CPU (%1 个设备)").arg(selectedDevs.size());

					dcfg.onLog = [this](const std::string &lvl, const std::string &msg) {
						emitLogSafe(QString::fromStdString(lvl), QString::fromStdString(msg));
					};

					dcfg.onVerifiedHit = [this](const tron::SearchHitRecord &rec) {
						GuiHitItem item;
						item.sequence = m_hitSequence.fetch_add(1, std::memory_order_relaxed) + 1;
						item.address = QString::fromStdString(rec.address);
						item.hash20Hex = QString::fromStdString(rec.hash20Hex);
						item.offsetHex = QString::fromStdString(rec.offsetHex);
						item.basePublicKeyHex = QString::fromStdString(rec.basePublicKeyHex);
						item.ruleDesc = QString::fromStdString(rec.ruleDesc);
						item.deviceLabel = QString::fromStdString(rec.deviceLabel);
						item.hitTimestamp = QString::fromStdString(rec.hitTimestamp);
						item.elapsedSeconds = rec.elapsedSeconds;
						item.cpuVerified = rec.cpuVerified;

						QMetaObject::invokeMethod(
							this,
							[this, item]() {
								++m_totalSessionVerifiedHits;
								emit hitVerified(item);
							},
							Qt::QueuedConnection);
					};

					dcfg.onStats = [this, backendLabel](const LiveStatsSnapshot &snap) {
						GuiTelemetrySnapshot guiSnap;
						guiSnap.paused = snap.paused;
						guiSnap.activeBackend = backendLabel;
						guiSnap.totalSpeed = snap.totalHashesPerSecond;
						guiSnap.totalHashes = snap.totalHashes;
						guiSnap.activeElapsedSeconds = snap.activeElapsedSeconds;
						guiSnap.verifiedHits = snap.verifiedHits;
						guiSnap.verificationFailures = snap.verificationFailures;
						guiSnap.droppedHits = snap.droppedHits;

						bool anyInit = false;
						bool anyErr = false;
						for (const auto &d : snap.perDevice) {
							GuiDeviceSnapshot ds;
							ds.index = static_cast<int>(d.deviceIndex);
							ds.name = QString::fromStdString(d.deviceName);
							ds.deviceType = QString::fromStdString(d.deviceType);
							ds.runState = deviceRunStateToText(d.state);
							ds.currentSpeed = d.hashesPerSecond;
							ds.totalHashes = d.totalHashes;
							if (d.state == DeviceRunState::Initializing) anyInit = true;
							if (d.state == DeviceRunState::Error) anyErr = true;
							guiSnap.deviceUpdates.push_back(std::move(ds));
						}
						if (anyErr) guiSnap.engineState = "异常";
						else if (snap.paused) guiSnap.engineState = "已暂停";
						else if (anyInit) guiSnap.engineState = "初始化中";
						else if (m_stopFlag.load(std::memory_order_relaxed)) guiSnap.engineState = "正在停止";
						else guiSnap.engineState = "运行中";

						QMetaObject::invokeMethod(
							this,
							[this, guiSnap]() {
								m_totalSessionVerificationFailures = std::max(
									m_totalSessionVerificationFailures, guiSnap.verificationFailures);
								m_currentStateText = guiSnap.engineState;
								emit telemetryUpdated(guiSnap);
							},
							Qt::QueuedConnection);
					};

					emitLogSafe("INFO", QString("启动 %1 公钥分离搜索（规则数=%2，基础私钥未进入显存）")
						.arg(backendLabel).arg(mode.ruleCount()));

					Dispatcher dispatcher(selectedDevs, tunings, std::move(dcfg));
					const DispatchRunSummary summary = dispatcher.run(&m_stopFlag, &m_pauseFlag);

					hadErrors = !summary.errors.empty() || summary.verificationFailures > 0;
					if (hadErrors) {
						for (const auto &e : summary.errors) {
							emitLogSafe("ERROR", QString::fromStdString(e));
						}
						finishSummary = QString("搜索因错误中止（验证失败=%1，错误数=%2），所有 OpenCL 资源已安全释放。")
							.arg(summary.verificationFailures).arg(summary.errors.size());
					} else {
						finishSummary = QString("搜索已安全停止，共计算 %1 次，独立复核命中 %2 条，所有 OpenCL 资源已释放。")
							.arg(summary.totalHashes).arg(summary.verifiedHits);
					}
				}
			} catch (const std::exception &e) {
				hadErrors = true;
				finishSummary = QString("OpenCL 搜索异常：%1").arg(QString::fromUtf8(e.what()));
				emitLogSafe("ERROR", finishSummary);
			}

			m_pauseFlag.store(false, std::memory_order_release);
			m_running.store(false, std::memory_order_release);
			setStateSafe(hadErrors ? "异常" : "空闲", false, false);
			QMetaObject::invokeMethod(
				this,
				[this, hadErrors, finishSummary]() {
					emit searchFinished(hadErrors, finishSummary);
				},
				Qt::QueuedConnection);
		});
		return true;
	}
#endif

	// Native multi-threaded C++ CPU backend
	m_workerThread = std::thread([this, mode = std::move(mode), pubSnapshot, cfgCopy, autoOutputFile]() mutable {
		bool hadErrors = false;
		QString finishSummary;
		try {
			CpuSearchConfig ccfg;
			ccfg.mode = mode;
			ccfg.unsafeDirectKeyMode = false;
			ccfg.basePublicKey = pubSnapshot.publicKey;
			ccfg.basePublicKeyHex = pubSnapshot.publicKeyHex;
			ccfg.threads = cfgCopy.cpuThreads;
			ccfg.quitCount = cfgCopy.quitCount;
			ccfg.outputFile = autoOutputFile;
			ccfg.quiet = true;

			ccfg.onLog = [this](const std::string &lvl, const std::string &msg) {
				emitLogSafe(QString::fromStdString(lvl), QString::fromStdString(msg));
			};

			ccfg.onVerifiedHit = [this](const tron::SearchHitRecord &rec) {
				GuiHitItem item;
				item.sequence = m_hitSequence.fetch_add(1, std::memory_order_relaxed) + 1;
				item.address = QString::fromStdString(rec.address);
				item.hash20Hex = QString::fromStdString(rec.hash20Hex);
				item.offsetHex = QString::fromStdString(rec.offsetHex);
				item.basePublicKeyHex = QString::fromStdString(rec.basePublicKeyHex);
				item.ruleDesc = QString::fromStdString(rec.ruleDesc);
				item.deviceLabel = QString::fromStdString(rec.deviceLabel);
				item.hitTimestamp = QString::fromStdString(rec.hitTimestamp);
				item.elapsedSeconds = rec.elapsedSeconds;
				item.cpuVerified = rec.cpuVerified;

				QMetaObject::invokeMethod(
					this,
					[this, item]() {
						++m_totalSessionVerifiedHits;
						emit hitVerified(item);
					},
					Qt::QueuedConnection);
			};

			ccfg.onStats = [this](const CpuLiveStats &st) {
				GuiTelemetrySnapshot guiSnap;
				guiSnap.paused = st.paused;
				guiSnap.activeBackend = QString("多线程 CPU (%1 线程)").arg(st.threadsUsed);
				guiSnap.totalSpeed = st.hashesPerSecond;
				guiSnap.totalHashes = st.totalHashes;
				guiSnap.activeElapsedSeconds = st.activeElapsedSeconds;
				guiSnap.verifiedHits = st.verifiedHits;
				guiSnap.engineState = st.paused ? "已暂停" : (m_stopFlag.load(std::memory_order_relaxed) ? "正在停止" : "运行中");

				QMetaObject::invokeMethod(
					this,
					[this, guiSnap]() {
						m_currentStateText = guiSnap.engineState;
						emit telemetryUpdated(guiSnap);
					},
					Qt::QueuedConnection);
			};

			setStateSafe("运行中", true, false);
			CpuSearcher searcher(std::move(ccfg));
			const CpuSearchSummary summary = searcher.run(&m_stopFlag, &m_pauseFlag);

			hadErrors = !summary.errors.empty();
			if (hadErrors) {
				for (const auto &e : summary.errors) emitLogSafe("ERROR", QString::fromStdString(e));
				finishSummary = QString("CPU 搜索异常中止（错误数=%1）。").arg(summary.errors.size());
			} else {
				finishSummary = QString("CPU 搜索已安全停止，共计算 %1 次，独立复核命中 %2 条。")
					.arg(summary.totalHashes).arg(summary.verifiedHits);
			}
		} catch (const std::exception &e) {
			hadErrors = true;
			finishSummary = QString("CPU 搜索异常：%1").arg(QString::fromUtf8(e.what()));
			emitLogSafe("ERROR", finishSummary);
		}

		m_pauseFlag.store(false, std::memory_order_release);
		m_running.store(false, std::memory_order_release);
		setStateSafe(hadErrors ? "异常" : "空闲", false, false);
		QMetaObject::invokeMethod(
			this,
			[this, hadErrors, finishSummary]() {
				emit searchFinished(hadErrors, finishSummary);
			},
			Qt::QueuedConnection);
	});
	return true;
}

void SearchController::pauseSearch() {
	if (!isRunning() || isPaused()) return;
	m_pauseFlag.store(true, std::memory_order_release);
	setStateSafe("已暂停", true, true);
	emitLogSafe("INFO", "已请求协作暂停：当前计算批次完成后设备将进入休眠状态（保留上下文，无资源泄漏）。");
}

void SearchController::resumeSearch() {
	if (!isRunning() || !isPaused()) return;
	m_pauseFlag.store(false, std::memory_order_release);
	setStateSafe("运行中", true, false);
	emitLogSafe("INFO", "已恢复搜索任务。");
}

void SearchController::stopSearchAsync() {
	if (!isRunning()) return;
	m_stopFlag.store(true, std::memory_order_release);
	m_pauseFlag.store(false, std::memory_order_release);
	setStateSafe("正在停止", true, false);
	emitLogSafe("INFO", "正在优雅停止搜索任务并释放所有计算资源...");
}

void SearchController::waitForStop() {
	m_stopFlag.store(true, std::memory_order_release);
	m_pauseFlag.store(false, std::memory_order_release);
	joinWorkerIfNeeded();
}

bool SearchController::runSelfTestAsync(bool includeOpenclCpu, QString &errorOut) {
	if (isRunning() || m_auxRunning.load(std::memory_order_acquire)) {
		errorOut = "当前有搜索或其他任务正在运行，请等待完成后再运行自检。";
		return false;
	}
	joinAuxThreadIfNeeded();
	m_auxRunning.store(true, std::memory_order_release);
	emitLogSafe("INFO", "开始运行内置密码学、匹配边界与 GPU/CPU 独立交叉自检...");

	m_auxThread = std::thread([this, includeOpenclCpu]() {
		GuiSelfTestSummary out;
		try {
			tron::SelfTestOptions opts;
			opts.runOpenCL = true;
			opts.allowCpuOpenCL = includeOpenclCpu;
			opts.verbose = false;
			const tron::SelfTestReport rep = tron::runSelfTestDetailed(opts);
			out.passed = rep.passed;
			out.failed = rep.failed;
			out.skipped = rep.skipped;
			out.csprngBackend = QString::fromStdString(rep.csprngBackend);
			for (const auto &it : rep.items) {
				QString line = QString("[%1] %2").arg(QString::fromStdString(it.status), QString::fromStdString(it.name));
				if (!it.detail.empty()) {
					line += QString(" (%1)").arg(QString::fromStdString(it.detail));
				}
				out.lines.push_back(std::move(line));
			}
		} catch (const std::exception &e) {
			out.failed = 1;
			out.lines.push_back(QString("[FAIL] 自检运行异常：%1").arg(QString::fromUtf8(e.what())));
		}
		m_auxRunning.store(false, std::memory_order_release);
		QMetaObject::invokeMethod(
			this,
			[this, out]() {
				emit selfTestFinished(out);
			},
			Qt::QueuedConnection);
	});
	return true;
}

bool SearchController::runAutoTuneAsync(const QVector<GuiRuleSpec> &rules, const GuiSearchSettings &settings, QString &errorOut) {
#ifdef TRON_NO_OPENCL
	Q_UNUSED(rules);
	Q_UNUSED(settings);
	errorOut = "当前为纯 CPU 构建，不支持 OpenCL 自动调优。";
	return false;
#else
	if (isRunning() || m_auxRunning.load(std::memory_order_acquire)) {
		errorOut = "当前有任务正在运行，请稍后再执行自动调优。";
		return false;
	}
	std::vector<ocl::DeviceInfo> targets;
	for (const auto &d : m_cachedOpenclDevices) {
		const bool isGpu = (d.deviceType & CL_DEVICE_TYPE_GPU) != 0;
		if (!settings.includeOpenclCpu && !isGpu) continue;
		if (settings.autoSelectGpu || settings.enabledDeviceIndices.contains(static_cast<int>(d.index))) {
			targets.push_back(d);
		}
	}
	if (targets.empty()) {
		errorOut = "未检测到可供调优的 OpenCL 设备。";
		return false;
	}

	Mode mode;
	QString modeErr;
	if (!buildCoreMode(rules, mode, modeErr)) {
		ModeBuildOptions defOpts;
		defOpts.directSuffix = "888888";
		mode = Mode::build(defOpts);
	}

	joinAuxThreadIfNeeded();
	m_auxRunning.store(true, std::memory_order_release);
	emitLogSafe("INFO", QString("开始对 %1 台 OpenCL 设备执行自动调优...").arg(targets.size()));

	m_auxThread = std::thread([this, targets = std::move(targets), mode = std::move(mode), settings]() {
		bool ok = false;
		size_t bestW = settings.worksizeLocal;
		size_t bestIS = settings.inverseSize;
		size_t bestIM = settings.inverseMultiple;
		QString report;
		try {
			const auto tuned = Dispatcher::autoTuneDevices(
				targets, mode, settings.useCache, settings.cacheDir.toStdString(), 1.0, true);
			if (!tuned.empty()) {
				bestW = tuned[0].worksizeLocal;
				bestIS = tuned[0].inverseSize;
				bestIM = tuned[0].inverseMultiple;
				ok = true;
				QStringList lines;
				for (size_t i = 0; i < targets.size() && i < tuned.size(); ++i) {
					lines << QString("设备 #%1 (%2): work=%3, inverse-size=%4, inverse-multiple=%5 (批次=%6)")
						.arg(targets[i].index)
						.arg(QString::fromStdString(targets[i].deviceName))
						.arg(tuned[i].worksizeLocal)
						.arg(tuned[i].inverseSize)
						.arg(tuned[i].inverseMultiple)
						.arg(tuned[i].roundSize());
				}
				report = lines.join("\n");
			}
		} catch (const std::exception &e) {
			report = QString("自动调优异常：%1").arg(QString::fromUtf8(e.what()));
		}
		m_auxRunning.store(false, std::memory_order_release);
		QMetaObject::invokeMethod(
			this,
			[this, ok, bestW, bestIS, bestIM, report]() {
				emit autoTuneFinished(ok, bestW, bestIS, bestIM, report);
			},
			Qt::QueuedConnection);
	});
	return true;
#endif
}

void SearchController::emitLogSafe(const QString &level, const QString &message) {
	QMetaObject::invokeMethod(
		this,
		[this, level, message]() {
			emit logEmitted(level, message);
		},
		Qt::QueuedConnection);
}

void SearchController::setStateSafe(const QString &stateText, bool running, bool paused) {
	QMetaObject::invokeMethod(
		this,
		[this, stateText, running, paused]() {
			m_currentStateText = stateText;
			emit stateChanged(stateText, running, paused);
		},
		Qt::QueuedConnection);
}

void SearchController::joinWorkerIfNeeded() {
	if (m_workerThread.joinable()) {
		m_workerThread.join();
	}
}

void SearchController::joinAuxThreadIfNeeded() {
	if (m_auxThread.joinable()) {
		m_auxThread.join();
	}
}
