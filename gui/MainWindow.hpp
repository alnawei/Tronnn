#ifndef HPP_GUI_MAIN_WINDOW
#define HPP_GUI_MAIN_WINDOW

#include "SearchController.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVector>

class MainWindow : public QMainWindow {
	Q_OBJECT

public:
	explicit MainWindow(QWidget *parent = nullptr);
	~MainWindow() override;

	SearchController *controller() const { return m_controller; }

	// Programmatic accessors for automated GUI verification tests
	void selectPage(int index);
	int resultRowCount() const;
	QVector<GuiRuleSpec> currentRules() const { return m_rules; }
	GuiSearchSettings collectSettings() const;

protected:
	void closeEvent(QCloseEvent *event) override;

private slots:
	// Search control bar & workbench actions
	void onStartClicked();
	void onPauseClicked();
	void onResumeClicked();
	void onStopClicked();
	void onClearResultsClicked();
	void onSaveConfigClicked();
	void onLoadConfigClicked();
	void onQuickKeySetupClicked();
	void onHomeQuickInputChanged();
	void onHomeQuitSpinChanged(int value);
	void onRulesQuitSpinChanged(int value);

	// Rules page actions
	void onRuleTypeChanged(int idx);
	void onRuleInputChanged();
	void onAddRuleClicked();
	void onRemoveSelectedRuleClicked();
	void onImportRulesFileClicked();
	void onRuleTableItemChanged(QTableWidgetItem *item);

	// Devices page actions
	void onRefreshHardwareClicked();
	void onAutoSelectGpuToggled(bool checked);
	void onDeviceTableItemChanged(QTableWidgetItem *item);

	// Results actions (shared by Workbench & Results page)
	void onCopyAddressClicked();
	void onInspectHitClicked();
	void onExportPublicResultsClicked();
	void onOfflineRecoverExportClicked();

	// Settings page actions
	void onAdvancedModeToggled(bool checked);
	void onBrowseOutputDirClicked();
	void onBrowseCacheDirClicked();
	void onRunAutoTuneNowClicked();
	void onLogLevelChanged(const QString &lvl);

	// Security page actions
	void onOpenKeygenDialog();
	void onLoadPubFileClicked();
	void onRunSelfTestClicked();

	// Controller signal handlers
	void onHardwareRefreshed(const GuiHardwareOverview &overview);
	void onPublicKeyChanged(bool loaded, const QString &pubHex, const QString &baseAddr, const QString &sourcePath);
	void onStateChanged(const QString &stateText, bool running, bool paused);
	void onTelemetryUpdated(const GuiTelemetrySnapshot &snapshot);
	void onHitVerified(const GuiHitItem &hit);
	void onLogEmitted(const QString &level, const QString &message);
	void onSearchFinished(bool hadErrors, const QString &summaryMessage);
	void onSelfTestFinished(const GuiSelfTestSummary &summary);
	void onAutoTuneFinished(bool success, size_t bestWork, size_t bestInverseSize, size_t bestInverseMultiple, const QString &report);
	void onRecoveryStatusUpdated(const QString &statusText);

private:
	void applyAppleStyleSheet();
	void setupMenuBar();
	void setupUi();
	QWidget *buildTopControlBar();
	QWidget *buildDashboardPage();
	QWidget *buildRulesPage();
	QWidget *buildDevicesPage();
	QWidget *buildResultsPage();
	QWidget *buildSettingsPage();
	QWidget *buildSecurityPage();

	void syncHomeQuickPanelFromRules();
	void updateHomeAddressPreview();
	void appendHitToHomeTable(const GuiHitItem &hit, int hitIndex);
	void recoverSingleHitByIndex(int hitIndex);
	void rebuildRulesTable();
	void updateControlButtonsState(bool running, bool paused);
	void updateSecurityIndicators();
	void appendFilteredLog(const QString &level, const QString &timestamp, const QString &message);
	int logSeverityRank(const QString &level) const;

	SearchController *m_controller = nullptr;

	// Navigation & pages
	QListWidget *m_navList = nullptr;
	QStackedWidget *m_pages = nullptr;

	// Top persistent Apple-style toolbar
	QLabel *m_topStateBadge = nullptr;
	QPushButton *m_topPubKeyBtn = nullptr;
	QPushButton *m_btnStart = nullptr;
	QPushButton *m_btnPause = nullptr;
	QPushButton *m_btnResume = nullptr;
	QPushButton *m_btnStop = nullptr;

	// Page 0: Unified Workbench (Dashboard + Quick Search + Live Results)
	QLabel *m_dashStatusValue = nullptr;
	QLabel *m_dashHardwareLine = nullptr;
	QLabel *m_dashOpenclWarnBanner = nullptr;
	QLineEdit *m_homePrefixEdit = nullptr;
	QLineEdit *m_homeSuffixEdit = nullptr;
	QSpinBox *m_homeQuitSpin = nullptr;
	QCheckBox *m_homeCaseCheck = nullptr;
	QLabel *m_homePreviewLabel = nullptr;
	QLabel *m_homeValidationLabel = nullptr;
	QPushButton *m_homeMultiRuleBadge = nullptr;
	QPushButton *m_homePrimaryStartBtn = nullptr;
	QLabel *m_kpiSpeed = nullptr;
	QLabel *m_kpiTotalHashes = nullptr;
	QLabel *m_kpiElapsed = nullptr;
	QLabel *m_kpiHits = nullptr;
	QTableWidget *m_homeHitsTable = nullptr;
	QPushButton *m_homeBtnRecoverAll = nullptr;
	QPushButton *m_homeBtnClear = nullptr;
	bool m_syncingQuickRule = false;

	// Page 1: Advanced Address Matching Rules
	QComboBox *m_ruleTypeCombo = nullptr;
	QLineEdit *m_prefixEdit = nullptr;
	QLineEdit *m_suffixEdit = nullptr;
	QLineEdit *m_templateEdit = nullptr;
	QSpinBox *m_tplPrefixLenSpin = nullptr;
	QSpinBox *m_tplSuffixLenSpin = nullptr;
	QCheckBox *m_ruleCaseInsensitiveCheck = nullptr;
	QCheckBox *m_ruleStrictChecksumCheck = nullptr;
	QLabel *m_ruleLiveValidationLabel = nullptr;
	QPushButton *m_btnAddRule = nullptr;
	QTableWidget *m_rulesTable = nullptr;
	QSpinBox *m_quitCountSpin = nullptr;
	QVector<GuiRuleSpec> m_rules;
	bool m_updatingRulesTable = false;

	// Page 2: GPU Device Management
	QLabel *m_devWarningBanner = nullptr;
	QComboBox *m_backendCombo = nullptr;
	QCheckBox *m_autoSelectGpuCheck = nullptr;
	QCheckBox *m_includeOpenclCpuCheck = nullptr;
	QTableWidget *m_devicesTable = nullptr;
	bool m_updatingDevicesTable = false;

	// Page 3: All Search Results
	QTableWidget *m_resultsTable = nullptr;
	QPushButton *m_btnClearResultsPage = nullptr;
	QVector<GuiHitItem> m_hits;

	// Page 4: Parameters & Logs
	QCheckBox *m_advancedModeCheck = nullptr;
	QGroupBox *m_advancedParamsGroup = nullptr;
	QSpinBox *m_workSizeSpin = nullptr;
	QSpinBox *m_inverseSizeSpin = nullptr;
	QSpinBox *m_inverseMultipleSpin = nullptr;
	QSpinBox *m_workMaxSpin = nullptr;
	QCheckBox *m_autoTuneCheck = nullptr;
	QCheckBox *m_useCacheCheck = nullptr;
	QLineEdit *m_cacheDirEdit = nullptr;
	QSpinBox *m_cpuThreadsSpin = nullptr;
	QLineEdit *m_outputDirEdit = nullptr;
	QComboBox *m_logLevelCombo = nullptr;
	QPushButton *m_btnRunAutoTune = nullptr;
	QPlainTextEdit *m_logView = nullptr;
	struct LogEntry {
		QString level;
		QString time;
		QString message;
	};
	QVector<LogEntry> m_allLogs;

	// Page 5: Security Center
	QLabel *m_secPrivModeValue = nullptr;
	QLabel *m_secPubSearchValue = nullptr;
	QLabel *m_secRecoverStatusValue = nullptr;
	QLabel *m_secVerifyStatusValue = nullptr;
	QLabel *m_secNetworkStatusValue = nullptr;
	QLabel *m_secPubFingerprintLabel = nullptr;
	QPushButton *m_btnRunSelfTest = nullptr;
	QPlainTextEdit *m_selfTestOutput = nullptr;
};

#endif /* HPP_GUI_MAIN_WINDOW */
