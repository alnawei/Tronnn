#include "AppVersion.hpp"
#include "MainWindow.hpp"

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <cstdio>
#include <cstring>
#include <iostream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

int runGuiSmokeTest(QApplication &app, const QString &logFilePath) {
	auto logLine = [&](const QString &msg, bool isErr = false) {
		std::fprintf(isErr ? stderr : stdout, "%s\n", msg.toUtf8().constData());
		if (!logFilePath.isEmpty()) {
			QFile f(logFilePath);
			if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
				f.write(msg.toUtf8());
				f.write("\n");
			}
		}
	};

	MainWindow win;
	win.show();
	app.processEvents();

	auto *ctrl = win.controller();
	if (!ctrl) {
		logLine("[GUI-SMOKE FAIL] SearchController is null", true);
		return 1;
	}

	// 1. Verify hardware & OpenCL runtime probe succeeded without crash
	const auto hw = ctrl->hardwareOverview();
	if (hw.cpuCores < 1 || hw.csprngBackend.isEmpty()) {
		logLine("[GUI-SMOKE FAIL] Hardware/CSPRNG probe failed", true);
		return 1;
	}

	// 2. Verify all 6 navigation pages switch cleanly
	for (int p = 0; p < 6; ++p) {
		win.selectPage(p);
		app.processEvents();
	}

	// 3. Stage 1 offline keygen in temp dir (verifies OS CSPRNG + 0600/ACL + P0 load)
	QTemporaryDir tmpDir;
	if (!tmpDir.isValid()) {
		logLine("[GUI-SMOKE FAIL] Failed to create temporary directory", true);
		return 1;
	}
	const QString keyPath = QDir(tmpDir.path()).filePath("smoke_base_key.json");
	const QString pubPath = QDir(tmpDir.path()).filePath("smoke_base_pub.json");
	QString err;
	if (!ctrl->generateBaseKeypair(keyPath, pubPath, err) || !ctrl->hasPublicKey()) {
		logLine("[GUI-SMOKE FAIL] generateBaseKeypair failed: " + err, true);
		return 1;
	}

	// 4. Verify live search + cooperative pause + resume + verified hit + clean stop
	QVector<GuiRuleSpec> rules;
	GuiRuleSpec r;
	r.ruleType = "suffix";
	r.suffix = "8";
	r.enabled = true;
	rules.push_back(r);

	GuiSearchSettings settings = win.collectSettings();
	settings.backend = (hw.gpuCount > 0) ? "opencl" : "cpu";
	settings.cpuThreads = 2;
	settings.quitCount = 2;
	settings.outputDir = tmpDir.path();

	QVector<GuiHitItem> capturedHits;
	bool finished = false;
	bool hadErr = false;

	QObject::connect(ctrl, &SearchController::hitVerified, &app, [&](const GuiHitItem &hit) {
		capturedHits.push_back(hit);
	});
	QObject::connect(ctrl, &SearchController::searchFinished, &app, [&](bool errFlag, const QString &) {
		finished = true;
		hadErr = errFlag;
	});

	if (!ctrl->startSearch(rules, settings, err)) {
		logLine("[GUI-SMOKE FAIL] startSearch failed: " + err, true);
		return 1;
	}

	// Exercise pause & resume briefly while running
	QTimer::singleShot(120, ctrl, [ctrl]() {
		if (ctrl->isRunning()) ctrl->pauseSearch();
	});
	QTimer::singleShot(260, ctrl, [ctrl]() {
		if (ctrl->isRunning() && ctrl->isPaused()) ctrl->resumeSearch();
	});

	// Wait up to 25 seconds for 2 hits and clean teardown
	const int maxSteps = 500;
	for (int i = 0; i < maxSteps && !finished; ++i) {
		app.processEvents(QEventLoop::AllEvents, 50);
		QThread::msleep(50);
	}
	ctrl->waitForStop();
	app.processEvents();

	if (!finished || hadErr || capturedHits.size() < 2 || win.resultRowCount() < 2) {
		logLine(QString("[GUI-SMOKE FAIL] Search failed: finished=%1 hadErr=%2 hits=%3 rows=%4")
			.arg(finished ? 1 : 0).arg(hadErr ? 1 : 0).arg(capturedHits.size()).arg(win.resultRowCount()), true);
		return 1;
	}

	// 5. Stage 3 offline recovery & exclusive export verification
	const QString exportPath = QDir(tmpDir.path()).filePath("smoke_recovered_keys.json");
	QString recSummary;
	if (!ctrl->recoverAndExportKeys(keyPath, QByteArray(), capturedHits, exportPath, recSummary, err)) {
		logLine("[GUI-SMOKE FAIL] recoverAndExportKeys failed: " + err, true);
		return 1;
	}
	if (!QFile::exists(exportPath)) {
		logLine("[GUI-SMOKE FAIL] Exported key file missing", true);
		return 1;
	}

	win.close();
	app.processEvents();
	logLine(QString("[GUI-SMOKE PASS] Window, hardware probe (CPU=%1, GPU=%2, CSPRNG=%3, OpenCL=%4), search+pause+resume+stop (%5 hits), and offline recovery verified.")
		.arg(hw.cpuCores).arg(hw.gpuCount).arg(hw.csprngBackend, hw.openclStatusText).arg(capturedHits.size()));
	return 0;
}

} // namespace

int main(int argc, char *argv[]) {
	bool smokeTest = false;
	QString smokeLogPath;
	for (int i = 1; i < argc; ++i) {
		if (std::strcmp(argv[i], "--gui-smoke-test") == 0) {
			smokeTest = true;
		} else if (std::strcmp(argv[i], "--smoke-log") == 0 && i + 1 < argc) {
			smokeLogPath = QString::fromUtf8(argv[++i]);
		}
	}

#if defined(_WIN32)
	if (smokeTest) {
		if (AttachConsole(ATTACH_PARENT_PROCESS)) {
			FILE *fOut = nullptr;
			FILE *fErr = nullptr;
			freopen_s(&fOut, "CONOUT$", "w", stdout);
			freopen_s(&fErr, "CONOUT$", "w", stderr);
		}
	}
#endif

	// High-DPI scaling is enabled by default in Qt 6; set PassThrough rounding for crisp Windows fractional DPI (125%/150%)
	QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

	QApplication app(argc, argv);
	app.setApplicationName(trongui::APP_NAME);
	app.setApplicationVersion(trongui::APP_VERSION);
	app.setOrganizationName(trongui::APP_ORG);

	// Use clean Fusion style as consistent cross-DPI base with our modern Fluent QSS
	if (QStyleFactory::keys().contains("Fusion")) {
		app.setStyle(QStyleFactory::create("Fusion"));
	}

	if (smokeTest) {
		return runGuiSmokeTest(app, smokeLogPath);
	}

	MainWindow window;
	window.show();
	return app.exec();
}
