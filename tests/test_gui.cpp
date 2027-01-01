#include "CryptoSecure.hpp"
#include "MainWindow.hpp"
#include "SearchController.hpp"
#include "TronAddress.hpp"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

class TronGuiTest : public QObject {
	Q_OBJECT

private slots:
	void testHardwareProbeAndOpenclStatus() {
		SearchController ctrl;
		const auto hw = ctrl.refreshHardware(true);
		QVERIFY(hw.cpuCores >= 1);
		QVERIFY(!hw.csprngBackend.isEmpty());
		QVERIFY(!hw.openclStatusText.isEmpty());
		if (hw.gpuCount == 0) {
			// Must explicitly report diagnostic rather than faking GPU readiness
			QVERIFY(!hw.openclDiagnostic.isEmpty());
		}
	}

	void testRuleValidationAndMultiRuleBuild() {
		QString msg;
		bool isWarn = false;

		GuiRuleSpec validSuffix;
		validSuffix.ruleType = "suffix";
		validSuffix.suffix = "8888888888"; // 10 chars
		QVERIFY(SearchController::validateRuleSpec(validSuffix, msg, &isWarn));

		GuiRuleSpec invalidBase58;
		invalidBase58.ruleType = "suffix";
		invalidBase58.suffix = "88O0Il";
		QVERIFY(!SearchController::validateRuleSpec(invalidBase58, msg));

		GuiRuleSpec unreachablePrefix;
		unreachablePrefix.ruleType = "prefix";
		unreachablePrefix.prefix = "T999";
		QVERIFY(!SearchController::validateRuleSpec(unreachablePrefix, msg));

		GuiRuleSpec validCombo;
		validCombo.ruleType = "combo";
		validCombo.prefix = "TA8";
		validCombo.suffix = "8888";
		validCombo.caseInsensitive = true;
		QVERIFY(SearchController::validateRuleSpec(validCombo, msg));

		GuiRuleSpec badChecksumStrict;
		badChecksumStrict.ruleType = "template";
		badChecksumStrict.templateAddr = "TUvvo588wF97jjiBb1Hsqao2ZfhdMrMiHa";
		badChecksumStrict.suffixCount = 6;
		badChecksumStrict.strictAddress = true;
		QVERIFY(!SearchController::validateRuleSpec(badChecksumStrict, msg));

		Mode m;
		QString err;
		QVERIFY(SearchController::buildCoreMode({validSuffix, validCombo}, m, err));
		QCOMPARE(m.ruleCount(), 2U);
		QVERIFY(!m.rules[0].caseInsensitive);
		QVERIFY(m.rules[1].caseInsensitive);
	}

	void testKeygenIsolationConfigAndSecurityGuards() {
		QTemporaryDir tmp;
		QVERIFY(tmp.isValid());
		SearchController ctrl;

		const QString keyPath = QDir(tmp.path()).filePath("base_key.json");
		const QString pubPath = QDir(tmp.path()).filePath("base_pub.json");
		QString err;
		QVERIFY2(ctrl.generateBaseKeypair(keyPath, pubPath, err), qPrintable(err));
		QVERIFY(ctrl.hasPublicKey());
		QCOMPARE(ctrl.publicKeyHex().size(), 128);
		QVERIFY(ctrl.baseAddress().startsWith('T'));

		// Must refuse overwriting existing key file
		QVERIFY(!ctrl.generateBaseKeypair(keyPath, pubPath, err));

		// Must refuse loading private key file as public key file
		QVERIFY(!ctrl.loadPublicKeyFromFile(keyPath, err));

		// Must refuse loading private key file as search config profile
		QVector<GuiRuleSpec> loadedRules;
		GuiSearchSettings loadedSettings;
		QString loadedPub;
		QVERIFY(!ctrl.loadConfigProfile(keyPath, loadedRules, loadedSettings, loadedPub, err));

		// Save and reload public profile (verify ZERO private_key_hex inside)
		const QString cfgPath = QDir(tmp.path()).filePath("profile.json");
		GuiRuleSpec r;
		r.ruleType = "combo";
		r.prefix = "TA";
		r.suffix = "88";
		GuiSearchSettings s;
		s.backend = "cpu";
		s.quitCount = 3;
		s.advancedMode = true;
		QVERIFY2(ctrl.saveConfigProfile(cfgPath, {r}, s, err), qPrintable(err));

		QFile cfgFile(cfgPath);
		QVERIFY(cfgFile.open(QIODevice::ReadOnly));
		const QByteArray rawCfg = cfgFile.readAll();
		QVERIFY(!rawCfg.contains("private_key_hex"));

		QVERIFY2(ctrl.loadConfigProfile(cfgPath, loadedRules, loadedSettings, loadedPub, err), qPrintable(err));
		QCOMPARE(loadedRules.size(), 1);
		QCOMPARE(loadedRules[0].prefix, QString("TA"));
		QCOMPARE(loadedSettings.quitCount, static_cast<uint64_t>(3));
		QCOMPARE(loadedPub, pubPath);
	}

	void testCpuSearchPauseResumeStopAndOfflineRecovery() {
		QTemporaryDir tmp;
		QVERIFY(tmp.isValid());

		MainWindow win;
		auto *ctrl = win.controller();
		const QString keyPath = QDir(tmp.path()).filePath("k0.json");
		const QString pubPath = QDir(tmp.path()).filePath("p0.json");
		QString err;
		QVERIFY2(ctrl->generateBaseKeypair(keyPath, pubPath, err), qPrintable(err));

		// Read k0 hex ONLY to assert it NEVER appears in logs or results!
		QFile kf(keyPath);
		QVERIFY(kf.open(QIODevice::ReadOnly));
		const QString secretHex = QJsonDocument::fromJson(kf.readAll()).object().value("private_key_hex").toString();
		QCOMPARE(secretHex.size(), 64);

		QStringList allLogs;
		QVector<GuiHitItem> hits;
		bool finished = false;
		bool hadErr = false;

		connect(ctrl, &SearchController::logEmitted, this, [&](const QString &, const QString &m) {
			allLogs << m;
		});
		connect(ctrl, &SearchController::hitVerified, this, [&](const GuiHitItem &h) {
			hits.push_back(h);
		});
		connect(ctrl, &SearchController::searchFinished, this, [&](bool e, const QString &) {
			finished = true;
			hadErr = e;
		});

		GuiRuleSpec rule;
		rule.ruleType = "suffix";
		rule.suffix = "9";
		rule.enabled = true;

		GuiSearchSettings settings = win.collectSettings();
		settings.backend = "cpu";
		settings.cpuThreads = 2;
		settings.quitCount = 3;
		settings.outputDir = tmp.path();

		QVERIFY2(ctrl->startSearch({rule}, settings, err), qPrintable(err));
		QTest::qWait(80);
		if (ctrl->isRunning()) {
			ctrl->pauseSearch();
			QVERIFY(ctrl->isPaused());
			QTest::qWait(150);
			ctrl->resumeSearch();
			QVERIFY(!ctrl->isPaused());
		}

		QTRY_VERIFY_WITH_TIMEOUT(finished, 15000);
		ctrl->waitForStop();
		QVERIFY(!hadErr);
		QCOMPARE(hits.size(), 3);
		QCOMPARE(win.resultRowCount(), 3);

		// Verify NO log line ever contains base private key hex
		for (const auto &line : allLogs) {
			QVERIFY(!line.contains(secretHex, Qt::CaseInsensitive));
		}

		// Verify Stage 3 offline recovery + exclusive export
		const QString exportPath = QDir(tmp.path()).filePath("recovered.json");
		QString recSummary;
		QVERIFY2(ctrl->recoverAndExportKeys(keyPath, QByteArray(), hits, exportPath, recSummary, err), qPrintable(err));
		QVERIFY(QFile::exists(exportPath));

		// Refuse overwrite on second export to same path
		QVERIFY(!ctrl->recoverAndExportKeys(keyPath, QByteArray(), hits, exportPath, recSummary, err));

		// Refuse recovery when expected address is tampered
		QVector<GuiHitItem> tampered = hits;
		tampered[0].address = "TMVQGm1qAQYVdetCeGRRkTWYYrLXuHK2HC";
		const QString tamperedExport = QDir(tmp.path()).filePath("tampered.json");
		QVERIFY(!ctrl->recoverAndExportKeys(keyPath, QByteArray(), tampered, tamperedExport, recSummary, err));
		QVERIFY(!QFile::exists(tamperedExport));
	}

	void testOpenCLSearchPauseResumeAndCleanTeardown() {
		SearchController ctrl;
		const auto hw = ctrl.refreshHardware(true);
		if (!hw.openclCompiled || !hw.openclDllAvailable || hw.devices.isEmpty()) {
			QSKIP("No OpenCL device available in this environment");
		}

		QTemporaryDir tmp;
		QVERIFY(tmp.isValid());
		const QString keyPath = QDir(tmp.path()).filePath("ocl_k0.json");
		const QString pubPath = QDir(tmp.path()).filePath("ocl_p0.json");
		QString err;
		QVERIFY2(ctrl.generateBaseKeypair(keyPath, pubPath, err), qPrintable(err));

		QVector<GuiHitItem> hits;
		bool finished = false;
		bool hadErr = false;
		connect(&ctrl, &SearchController::hitVerified, this, [&](const GuiHitItem &h) { hits.push_back(h); });
		connect(&ctrl, &SearchController::searchFinished, this, [&](bool e, const QString &) {
			finished = true;
			hadErr = e;
		});

		GuiRuleSpec rule;
		rule.ruleType = "suffix";
		rule.suffix = "8";
		rule.enabled = true;

		GuiSearchSettings settings;
		settings.backend = "opencl";
		settings.autoSelectGpu = true;
		settings.includeOpenclCpu = (hw.gpuCount == 0);
		settings.inverseSize = 64;
		settings.inverseMultiple = 16;
		settings.useCache = false;
		settings.quitCount = 2;

		QVERIFY2(ctrl.startSearch({rule}, settings, err), qPrintable(err));
		QTest::qWait(250);
		if (ctrl.isRunning()) {
			ctrl.pauseSearch();
			QTest::qWait(200);
			ctrl.resumeSearch();
		}
		QTRY_VERIFY_WITH_TIMEOUT(finished, 30000);
		ctrl.waitForStop();
		QVERIFY(!hadErr);
		QCOMPARE(hits.size(), 2);

		// Verify offline recovery of OpenCL hits
		const QString expPath = QDir(tmp.path()).filePath("ocl_recovered.json");
		QString summary;
		QVERIFY2(ctrl.recoverAndExportKeys(keyPath, QByteArray(), hits, expPath, summary, err), qPrintable(err));
	}

	void testAsyncSelfTestFromController() {
		SearchController ctrl;
		const auto hw = ctrl.refreshHardware(true);
		bool done = false;
		GuiSelfTestSummary result;
		connect(&ctrl, &SearchController::selfTestFinished, this, [&](const GuiSelfTestSummary &s) {
			done = true;
			result = s;
		});
		QString err;
		QVERIFY2(ctrl.runSelfTestAsync(hw.gpuCount == 0, err), qPrintable(err));
		QTRY_VERIFY_WITH_TIMEOUT(done, 45000);
		QCOMPARE(result.failed, 0);
		QVERIFY(result.passed >= 27);
	}

	void testQuickKeygenAndTransientRecovery() {
		QTemporaryDir tmp;
		QVERIFY(tmp.isValid());
		SearchController ctrl;

		QString k1, p1, k2, p2, err;
		QVERIFY2(ctrl.quickGenerateBaseKeypairInDir(tmp.path(), k1, p1, err), qPrintable(err));
		QVERIFY(QFile::exists(k1));
		QVERIFY(QFile::exists(p1));
		QCOMPARE(ctrl.lastGeneratedKeyPath(), k1);

		// Second quick generate in the same second must pick a unique non-colliding filename
		QVERIFY2(ctrl.quickGenerateBaseKeypairInDir(tmp.path(), k2, p2, err), qPrintable(err));
		QVERIFY(k1 != k2);
		QVERIFY(p1 != p2);
		QCOMPARE(ctrl.lastGeneratedKeyPath(), k2);

		// Switching to external public key file must clear session lastGeneratedKeyPath to avoid mismatch
		QVERIFY2(ctrl.loadPublicKeyFromFile(p1, err), qPrintable(err));
		QVERIFY(ctrl.lastGeneratedKeyPath().isEmpty());

		// Run a quick 1-hit CPU search and test recoverKeysTransient + exportRecoveredRecordsExclusive
		QVector<GuiHitItem> hits;
		bool finished = false;
		connect(&ctrl, &SearchController::hitVerified, this, [&](const GuiHitItem &h) { hits.push_back(h); });
		connect(&ctrl, &SearchController::searchFinished, this, [&](bool, const QString &) { finished = true; });

		GuiRuleSpec rule;
		rule.ruleType = "suffix";
		rule.suffix = "8";
		GuiSearchSettings s;
		s.backend = "cpu";
		s.cpuThreads = 2;
		s.quitCount = 1;
		QVERIFY2(ctrl.startSearch({rule}, s, err), qPrintable(err));
		QTRY_VERIFY_WITH_TIMEOUT(finished, 10000);
		ctrl.waitForStop();
		QCOMPARE(hits.size(), 1);

		std::vector<tron::RecoveredKeyRecord> recovered;
		QVERIFY2(ctrl.recoverKeysTransient(k1, QByteArray(), hits, recovered, err), qPrintable(err));
		QCOMPARE(recovered.size(), static_cast<size_t>(1));
		QVERIFY(recovered[0].verified);

		// Independent crypto re-derivation check
		const auto pub = tron::derivePublicKey(recovered[0].privateKey);
		QVERIFY(pub.has_value());
		QCOMPARE(QString::fromStdString(tron::publicKeyToTronAddress(*pub)), hits[0].address);

		const QString uniqueExp = SearchController::makeUniqueJsonFilePath(tmp.path(), "final_keys");
		QString summary;
		QVERIFY2(ctrl.exportRecoveredRecordsExclusive(uniqueExp, recovered, summary, err), qPrintable(err));
		QVERIFY(QFile::exists(uniqueExp));
		recovered.clear();
	}
};

QTEST_MAIN(TronGuiTest)
#include "test_gui.moc"
