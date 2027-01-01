#include "MainWindow.hpp"

#include "AppVersion.hpp"
#include "Dialogs.hpp"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QTextStream>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// Apple HIG metric card (white surface, 14px concentric radius, generous spacing, high-contrast typography)
QFrame *makeAppleKpiCard(const QString &title, QLabel *&valueLabelOut, const QString &accentColor = "#1D1D1F") {
	auto *card = new QFrame();
	card->setObjectName("card");
	auto *lay = new QVBoxLayout(card);
	lay->setContentsMargins(16, 13, 16, 13);
	lay->setSpacing(4);

	auto *t = new QLabel(title);
	t->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-size:12px; font-weight:600;");
	lay->addWidget(t);

	valueLabelOut = new QLabel("-");
	valueLabelOut->setWordWrap(true);
	valueLabelOut->setStyleSheet(QString("color:%1; font-size:21px; font-weight:700; letter-spacing:-0.3px;").arg(accentColor));
	lay->addWidget(valueLabelOut);
	return card;
}

QFrame *makeAppleInfoCard(const QString &title, QLabel *&valueLabelOut) {
	auto *card = new QFrame();
	card->setObjectName("card");
	auto *lay = new QVBoxLayout(card);
	lay->setContentsMargins(16, 12, 16, 12);
	lay->setSpacing(4);

	auto *t = new QLabel(title);
	t->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-size:12px; font-weight:600;");
	lay->addWidget(t);

	valueLabelOut = new QLabel("-");
	valueLabelOut->setWordWrap(true);
	valueLabelOut->setStyleSheet("color:#1D1D1F; font-size:13px; font-weight:500;");
	lay->addWidget(valueLabelOut);
	return card;
}

QLabel *makeSectionHeading(const QString &text) {
	auto *lbl = new QLabel(text);
	lbl->setStyleSheet("color:#1D1D1F; font-size:15px; font-weight:700;");
	return lbl;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
	: QMainWindow(parent), m_controller(new SearchController(this)) {
	setWindowTitle(QString("%1 v%2").arg(trongui::APP_DISPLAY_NAME, trongui::APP_VERSION));
	resize(1240, 820);
	setMinimumSize(960, 660);

	applyAppleStyleSheet();
	setupMenuBar();
	setupUi();

	// Wire controller signals
	connect(m_controller, &SearchController::hardwareRefreshed, this, &MainWindow::onHardwareRefreshed);
	connect(m_controller, &SearchController::publicKeyChanged, this, &MainWindow::onPublicKeyChanged);
	connect(m_controller, &SearchController::stateChanged, this, &MainWindow::onStateChanged);
	connect(m_controller, &SearchController::telemetryUpdated, this, &MainWindow::onTelemetryUpdated);
	connect(m_controller, &SearchController::hitVerified, this, &MainWindow::onHitVerified);
	connect(m_controller, &SearchController::logEmitted, this, &MainWindow::onLogEmitted);
	connect(m_controller, &SearchController::searchFinished, this, &MainWindow::onSearchFinished);
	connect(m_controller, &SearchController::selfTestFinished, this, &MainWindow::onSelfTestFinished);
	connect(m_controller, &SearchController::autoTuneFinished, this, &MainWindow::onAutoTuneFinished);
	connect(m_controller, &SearchController::recoveryStatusUpdated, this, &MainWindow::onRecoveryStatusUpdated);

	// Seed one sensible default example rule (user can edit right on the Home Workbench!)
	GuiRuleSpec defaultRule;
	defaultRule.ruleType = "suffix";
	defaultRule.suffix = "888888";
	defaultRule.enabled = true;
	m_rules.push_back(defaultRule);
	rebuildRulesTable();
	syncHomeQuickPanelFromRules();
	onRuleInputChanged();

	// Auto-detect CPU, GPU, and OpenCL runtime on startup
	m_controller->refreshHardware(true);
	updateControlButtonsState(false, false);
	updateSecurityIndicators();

	statusBar()->showMessage(QString("就绪 · %1 v%2（100% 本地离线运行 · 公私钥分离）").arg(trongui::APP_NAME, trongui::APP_VERSION));
}

MainWindow::~MainWindow() {
	if (m_controller) {
		m_controller->waitForStop();
	}
}

void MainWindow::closeEvent(QCloseEvent *event) {
	if (m_controller && m_controller->isRunning()) {
		const auto reply = QMessageBox::question(
			this,
			"确认退出",
			"当前仍有搜索任务正在运行。\n退出前将优雅停止任务并安全释放全部 OpenCL/GPU 资源，是否继续退出？",
			QMessageBox::Yes | QMessageBox::No,
			QMessageBox::No);
		if (reply != QMessageBox::Yes) {
			event->ignore();
			return;
		}
		statusBar()->showMessage("正在优雅停止搜索并释放 OpenCL 资源...");
		QApplication::processEvents();
		m_controller->waitForStop();
	}
	event->accept();
}

void MainWindow::selectPage(int index) {
	if (index >= 0 && index < m_pages->count()) {
		m_navList->setCurrentRow(index);
		m_pages->setCurrentIndex(index);
	}
}

int MainWindow::resultRowCount() const {
	return m_resultsTable ? m_resultsTable->rowCount() : 0;
}

// Styled strictly using Apple Design System semantic tokens (from dickwu/apple-design-skill references/tokens.md):
// --bg-grouped: #F2F2F7 | --bg-cell: #FFFFFF | --accent: #007AFF | --accent-fill: #0071EC (4.5:1+ white text)
// --accent-text: #0062CE | --red-fill: #DE332A (4.5:1+ white text) | --green-text: #008932 | --label: #1D1D1F
// --label-2: rgba(60, 60, 67, 0.73) | --fill-2: rgba(120, 120, 128, 0.10) | Radii: 10 / 14 px & pills
void MainWindow::applyAppleStyleSheet() {
	setStyleSheet(R"(
		QMainWindow, QDialog { background: #F2F2F7; }
		QWidget {
			font-family: "PingFang SC", "SF Pro Display", "Microsoft YaHei UI", "Segoe UI", "Noto Sans CJK SC", sans-serif;
			font-size: 13px;
			color: #1D1D1F;
		}
		QMenuBar {
			background: #F6F6F9;
			border-bottom: 1px solid rgba(60, 60, 67, 0.12);
			padding: 2px 8px;
			color: #1D1D1F;
		}
		QMenuBar::item {
			padding: 4px 10px;
			border-radius: 6px;
		}
		QMenuBar::item:selected {
			background: rgba(0, 122, 255, 0.12);
			color: #0062CE;
		}
		QMenu {
			background: #FFFFFF;
			border: 1px solid rgba(60, 60, 67, 0.16);
			border-radius: 10px;
			padding: 4px;
		}
		QMenu::item {
			padding: 6px 20px;
			border-radius: 6px;
		}
		QMenu::item:selected {
			background: #0071EC;
			color: #FFFFFF;
		}
		QFrame#sidebarFrame {
			background: #EAEAF0;
			border-right: 1px solid rgba(60, 60, 67, 0.14);
		}
		QListWidget#navList {
			background: transparent;
			border: none;
			color: #3C3C43;
			padding: 6px 10px;
			outline: 0;
		}
		QListWidget#navList::item {
			padding: 10px 14px;
			margin: 2px 0;
			border-radius: 10px;
			font-size: 13px;
			font-weight: 600;
			color: #3C3C43;
		}
		QListWidget#navList::item:selected {
			background: rgba(0, 122, 255, 0.14);
			color: #0062CE;
		}
		QListWidget#navList::item:hover:!selected {
			background: rgba(120, 120, 128, 0.10);
			color: #1D1D1F;
		}
		QFrame#topBar {
			background: #F9F9FB;
			border-bottom: 1px solid rgba(60, 60, 67, 0.12);
		}
		QFrame#card {
			background: #FFFFFF;
			border: 1px solid rgba(60, 60, 67, 0.10);
			border-radius: 14px;
		}
		QGroupBox {
			background: #FFFFFF;
			border: 1px solid rgba(60, 60, 67, 0.10);
			border-radius: 14px;
			margin-top: 12px;
			padding: 16px 16px 14px 16px;
			font-weight: 700;
			color: #1D1D1F;
		}
		QGroupBox::title {
			subcontrol-origin: margin;
			left: 14px;
			padding: 0 8px;
			background: #F2F2F7;
			border-radius: 6px;
			color: #1D1D1F;
		}
		QPushButton {
			background: rgba(120, 120, 128, 0.12);
			border: 1px solid rgba(60, 60, 67, 0.10);
			border-radius: 10px;
			padding: 7px 14px;
			font-weight: 600;
			color: #1D1D1F;
		}
		QPushButton:hover {
			background: rgba(120, 120, 128, 0.20);
		}
		QPushButton:pressed {
			background: rgba(120, 120, 128, 0.28);
		}
		QPushButton:disabled {
			background: rgba(120, 120, 128, 0.06);
			color: rgba(60, 60, 67, 0.35);
			border-color: transparent;
		}
		QPushButton#primaryButton {
			background: #0071EC;
			border: 1px solid #0071EC;
			color: #FFFFFF;
		}
		QPushButton#primaryButton:hover { background: #0062CE; border-color: #0062CE; }
		QPushButton#primaryButton:pressed { background: #0051AD; }
		QPushButton#primaryButton:disabled { background: rgba(0, 113, 236, 0.35); border-color: transparent; color: #FFFFFF; }

		QPushButton#tintedButton {
			background: rgba(0, 122, 255, 0.12);
			border: none;
			color: #0062CE;
		}
		QPushButton#tintedButton:hover { background: rgba(0, 122, 255, 0.20); }

		QPushButton#successButton {
			background: #008932;
			border: 1px solid #008932;
			color: #FFFFFF;
		}
		QPushButton#successButton:hover { background: #00732A; }
		QPushButton#successButton:disabled { background: rgba(0, 137, 50, 0.35); border-color: transparent; color: #FFFFFF; }

		QPushButton#dangerButton {
			background: #DE332A;
			border: 1px solid #DE332A;
			color: #FFFFFF;
		}
		QPushButton#dangerButton:hover { background: #C62820; border-color: #C62820; }
		QPushButton#dangerButton:disabled { background: rgba(222, 51, 42, 0.35); border-color: transparent; color: #FFFFFF; }

		QLineEdit, QSpinBox, QComboBox {
			background: rgba(120, 120, 128, 0.08);
			border: 1px solid rgba(60, 60, 67, 0.14);
			border-radius: 10px;
			padding: 6px 10px;
			min-height: 24px;
			color: #1D1D1F;
		}
		QLineEdit:focus, QSpinBox:focus, QComboBox:focus {
			background: #FFFFFF;
			border: 2px solid #007AFF;
			padding: 5px 9px;
		}
		QLineEdit:read-only {
			background: rgba(120, 120, 128, 0.06);
			color: #3C3C43;
		}
		QTableWidget {
			background: #FFFFFF;
			border: 1px solid rgba(60, 60, 67, 0.10);
			border-radius: 12px;
			gridline-color: rgba(60, 60, 67, 0.08);
			selection-background-color: rgba(0, 122, 255, 0.12);
			selection-color: #1D1D1F;
			alternate-background-color: #FAFAFC;
		}
		QTableWidget::item {
			padding: 4px 8px;
		}
		QHeaderView::section {
			background: #F6F6FA;
			color: rgba(60, 60, 67, 0.73);
			border: none;
			border-bottom: 1px solid rgba(60, 60, 67, 0.12);
			padding: 8px 10px;
			font-size: 12px;
			font-weight: 600;
		}
		QPlainTextEdit {
			background: #1C1C1E;
			color: #F2F2F7;
			border: 1px solid #2C2C2E;
			border-radius: 12px;
			font-family: "SF Mono", "Cascadia Mono", "Consolas", "DejaVu Sans Mono", monospace;
			font-size: 12px;
			padding: 10px;
		}
		QStatusBar {
			background: #F6F6F9;
			border-top: 1px solid rgba(60, 60, 67, 0.12);
			color: rgba(60, 60, 67, 0.73);
			font-size: 12px;
		}
	)");
}

void MainWindow::setupMenuBar() {
	auto *fileMenu = menuBar()->addMenu("文件");
	auto *actSaveCfg = fileMenu->addAction("保存搜索配置...");
	actSaveCfg->setShortcut(QKeySequence::Save);
	auto *actLoadCfg = fileMenu->addAction("加载搜索配置...");
	actLoadCfg->setShortcut(QKeySequence::Open);
	fileMenu->addSeparator();
	auto *actQuit = fileMenu->addAction("退出");
	actQuit->setShortcut(QKeySequence::Quit);

	connect(actSaveCfg, &QAction::triggered, this, &MainWindow::onSaveConfigClicked);
	connect(actLoadCfg, &QAction::triggered, this, &MainWindow::onLoadConfigClicked);
	connect(actQuit, &QAction::triggered, this, &QWidget::close);

	auto *taskMenu = menuBar()->addMenu("任务");
	auto *actStart = taskMenu->addAction("开始搜索");
	actStart->setShortcut(QKeySequence("Ctrl+R"));
	auto *actPause = taskMenu->addAction("暂停搜索");
	auto *actResume = taskMenu->addAction("恢复搜索");
	auto *actStop = taskMenu->addAction("停止搜索");
	taskMenu->addSeparator();
	auto *actClear = taskMenu->addAction("清空命中结果");

	connect(actStart, &QAction::triggered, this, &MainWindow::onStartClicked);
	connect(actPause, &QAction::triggered, this, &MainWindow::onPauseClicked);
	connect(actResume, &QAction::triggered, this, &MainWindow::onResumeClicked);
	connect(actStop, &QAction::triggered, this, &MainWindow::onStopClicked);
	connect(actClear, &QAction::triggered, this, &MainWindow::onClearResultsClicked);

	auto *keyMenu = menuBar()->addMenu("密钥与安全");
	auto *actQuickKey = keyMenu->addAction("一键准备本地基础密钥...");
	auto *actKeygen = keyMenu->addAction("离线生成基础密钥对（自定义路径）...");
	auto *actLoadPub = keyMenu->addAction("加载已有基础公钥 (base_pub.json)...");
	keyMenu->addSeparator();
	auto *actRecover = keyMenu->addAction("离线还原并获取最终私钥...");
	auto *actSelfTest = keyMenu->addAction("运行内置密码学自检");

	connect(actQuickKey, &QAction::triggered, this, &MainWindow::onQuickKeySetupClicked);
	connect(actKeygen, &QAction::triggered, this, &MainWindow::onOpenKeygenDialog);
	connect(actLoadPub, &QAction::triggered, this, &MainWindow::onLoadPubFileClicked);
	connect(actRecover, &QAction::triggered, this, &MainWindow::onOfflineRecoverExportClicked);
	connect(actSelfTest, &QAction::triggered, this, [this]() {
		selectPage(5);
		onRunSelfTestClicked();
	});
}

void MainWindow::setupUi() {
	auto *central = new QWidget(this);
	setCentralWidget(central);

	auto *rootLay = new QHBoxLayout(central);
	rootLay->setContentsMargins(0, 0, 0, 0);
	rootLay->setSpacing(0);

	// Left Light Apple-style Source List Sidebar
	auto *sideFrame = new QFrame();
	sideFrame->setObjectName("sidebarFrame");
	sideFrame->setFixedWidth(206);
	auto *sideLay = new QVBoxLayout(sideFrame);
	sideLay->setContentsMargins(0, 18, 0, 14);
	sideLay->setSpacing(6);

	auto *brandTitle = new QLabel(trongui::APP_NAME);
	brandTitle->setStyleSheet("color:#1D1D1F; font-size:17px; font-weight:800; padding:0 18px; letter-spacing:-0.3px;");
	auto *brandSub = new QLabel(QString("v%1 · TRON 安全靓号").arg(trongui::APP_VERSION));
	brandSub->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-size:11px; font-weight:500; padding:0 18px 10px 18px;");
	sideLay->addWidget(brandTitle);
	sideLay->addWidget(brandSub);

	m_navList = new QListWidget();
	m_navList->setObjectName("navList");
	m_navList->addItem("  工作台（首页）");
	m_navList->addItem("  高级多规则");
	m_navList->addItem("  GPU 设备管理");
	m_navList->addItem("  全部搜索结果");
	m_navList->addItem("  参数与运行日志");
	m_navList->addItem("  安全中心与自检");
	m_navList->setCurrentRow(0);
	sideLay->addWidget(m_navList, 1);

	auto *sideFooter = new QFrame();
	sideFooter->setStyleSheet("background:rgba(52, 199, 89, 0.12); border-radius:10px; margin:0 12px;");
	auto *sfLay = new QVBoxLayout(sideFooter);
	sfLay->setContentsMargins(10, 8, 10, 8);
	sfLay->setSpacing(2);
	auto *sf1 = new QLabel("● 100% 离线零联网");
	sf1->setStyleSheet("color:#008932; font-size:11px; font-weight:700;");
	auto *sf2 = new QLabel("公私钥分离 · CPU 独立复核");
	sf2->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-size:11px;");
	sfLay->addWidget(sf1);
	sfLay->addWidget(sf2);
	sideLay->addWidget(sideFooter);
	rootLay->addWidget(sideFrame);

	// Right main column: Clean Apple Unified Toolbar + Stacked Pages
	auto *rightCol = new QWidget();
	auto *rightLay = new QVBoxLayout(rightCol);
	rightLay->setContentsMargins(0, 0, 0, 0);
	rightLay->setSpacing(0);

	rightLay->addWidget(buildTopControlBar());

	m_pages = new QStackedWidget();
	m_pages->addWidget(buildDashboardPage()); // 0: Unified Workbench
	m_pages->addWidget(buildRulesPage());     // 1: Advanced Rules
	m_pages->addWidget(buildDevicesPage());   // 2: GPU Devices
	m_pages->addWidget(buildResultsPage());   // 3: All Results
	m_pages->addWidget(buildSettingsPage());  // 4: Settings & Logs
	m_pages->addWidget(buildSecurityPage());  // 5: Security & Self-Test
	rightLay->addWidget(m_pages, 1);

	rootLay->addWidget(rightCol, 1);

	connect(m_navList, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);
}

QWidget *MainWindow::buildTopControlBar() {
	auto *bar = new QFrame();
	bar->setObjectName("topBar");
	auto *lay = new QHBoxLayout(bar);
	lay->setContentsMargins(20, 10, 20, 10);
	lay->setSpacing(10);

	m_topStateBadge = new QLabel("● 空闲");
	m_topStateBadge->setStyleSheet("background:rgba(120, 120, 128, 0.12); color:#3C3C43; border-radius:14px; padding:5px 12px; font-weight:700; font-size:12px;");
	lay->addWidget(m_topStateBadge);

	m_topPubKeyBtn = new QPushButton("密钥：待准备（点击一键设置）");
	m_topPubKeyBtn->setCursor(Qt::PointingHandCursor);
	m_topPubKeyBtn->setStyleSheet("background:#FFF7ED; color:#A15200; border:1px solid #FED7AA; border-radius:14px; padding:5px 13px; font-weight:600; font-size:12px;");
	lay->addWidget(m_topPubKeyBtn);

	lay->addStretch();

	m_btnStart = new QPushButton("开始搜索");
	m_btnStart->setObjectName("primaryButton");
	m_btnPause = new QPushButton("暂停");
	m_btnResume = new QPushButton("恢复");
	m_btnResume->setObjectName("successButton");
	m_btnStop = new QPushButton("停止");
	m_btnStop->setObjectName("dangerButton");

	lay->addWidget(m_btnStart);
	lay->addWidget(m_btnPause);
	lay->addWidget(m_btnResume);
	lay->addWidget(m_btnStop);

	connect(m_topPubKeyBtn, &QPushButton::clicked, this, &MainWindow::onQuickKeySetupClicked);
	connect(m_btnStart, &QPushButton::clicked, this, &MainWindow::onStartClicked);
	connect(m_btnPause, &QPushButton::clicked, this, &MainWindow::onPauseClicked);
	connect(m_btnResume, &QPushButton::clicked, this, &MainWindow::onResumeClicked);
	connect(m_btnStop, &QPushButton::clicked, this, &MainWindow::onStopClicked);

	return bar;
}

// Page 0: Unified Apple-Style Workbench (Quick Match + Live KPIs + Hardware Strip + Live Hit List with One-Click Key Actions)
QWidget *MainWindow::buildDashboardPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(22, 18, 22, 18);
	lay->setSpacing(14);

	// 1. OpenCL / GPU missing warning banner (hidden only when physical GPU is truly ready)
	m_dashOpenclWarnBanner = new QLabel();
	m_dashOpenclWarnBanner->setWordWrap(true);
	m_dashOpenclWarnBanner->setStyleSheet(
		"background:#FFF7ED; color:#A15200; border:1px solid #FED7AA; border-radius:12px; padding:10px 14px; font-weight:600;");
	m_dashOpenclWarnBanner->setVisible(false);
	lay->addWidget(m_dashOpenclWarnBanner);

	// 2. Hero Card: Quick Vanity Search Workbench (no need to switch tabs!)
	auto *heroCard = new QFrame();
	heroCard->setObjectName("card");
	auto *heroLay = new QVBoxLayout(heroCard);
	heroLay->setContentsMargins(20, 16, 20, 16);
	heroLay->setSpacing(12);

	auto *heroTop = new QHBoxLayout();
	heroTop->addWidget(makeSectionHeading("快速靓号搜索"));
	auto *heroSub = new QLabel("输入想要的波场地址前缀或后缀，点击开始即可自动引导建密钥并搜索");
	heroSub->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-size:12px; padding-left:8px;");
	heroTop->addWidget(heroSub);
	heroTop->addStretch();

	m_homeMultiRuleBadge = new QPushButton("高级多规则 →");
	m_homeMultiRuleBadge->setObjectName("tintedButton");
	m_homeMultiRuleBadge->setStyleSheet("padding:4px 12px; border-radius:12px; font-size:12px;");
	heroTop->addWidget(m_homeMultiRuleBadge);
	heroLay->addLayout(heroTop);

	// Visual 34-char address preview pill
	m_homePreviewLabel = new QLabel();
	m_homePreviewLabel->setTextFormat(Qt::RichText);
	m_homePreviewLabel->setStyleSheet(
		"background:#F2F2F7; border-radius:10px; padding:10px 14px; "
		"font-family:'SF Mono','Cascadia Mono','Consolas',monospace; font-size:15px;");
	heroLay->addWidget(m_homePreviewLabel);

	// Single-row clean input strip
	auto *inputRow = new QHBoxLayout();
	inputRow->setSpacing(10);

	auto *preLbl = new QLabel("前缀");
	preLbl->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-weight:600;");
	m_homePrefixEdit = new QLineEdit();
	m_homePrefixEdit->setPlaceholderText("可选，如 TA8");
	m_homePrefixEdit->setMaxLength(10);
	m_homePrefixEdit->setMinimumWidth(130);

	auto *sufLbl = new QLabel("后缀");
	sufLbl->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-weight:600;");
	m_homeSuffixEdit = new QLineEdit("888888");
	m_homeSuffixEdit->setPlaceholderText("如 888888（1-10位）");
	m_homeSuffixEdit->setMaxLength(10);
	m_homeSuffixEdit->setMinimumWidth(160);

	auto *cntLbl = new QLabel("命中数");
	cntLbl->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-weight:600;");
	m_homeQuitSpin = new QSpinBox();
	m_homeQuitSpin->setRange(0, 1000000);
	m_homeQuitSpin->setValue(1);
	m_homeQuitSpin->setToolTip("命中指定条数后自动停止；0 表示持续搜索");
	m_homeQuitSpin->setFixedWidth(82);

	m_homeCaseCheck = new QCheckBox("忽略大小写");

	m_homePrimaryStartBtn = new QPushButton("开始搜索");
	m_homePrimaryStartBtn->setObjectName("primaryButton");
	m_homePrimaryStartBtn->setMinimumHeight(36);
	m_homePrimaryStartBtn->setMinimumWidth(120);

	inputRow->addWidget(preLbl);
	inputRow->addWidget(m_homePrefixEdit, 2);
	inputRow->addWidget(sufLbl);
	inputRow->addWidget(m_homeSuffixEdit, 2);
	inputRow->addWidget(cntLbl);
	inputRow->addWidget(m_homeQuitSpin);
	inputRow->addWidget(m_homeCaseCheck);
	inputRow->addSpacing(6);
	inputRow->addWidget(m_homePrimaryStartBtn);
	heroLay->addLayout(inputRow);

	m_homeValidationLabel = new QLabel();
	m_homeValidationLabel->setWordWrap(true);
	m_homeValidationLabel->setStyleSheet("font-size:12px;");
	heroLay->addWidget(m_homeValidationLabel);

	lay->addWidget(heroCard);

	// 3. KPI Row (4 Apple cards)
	auto *kpiGrid = new QGridLayout();
	kpiGrid->setSpacing(12);
	kpiGrid->addWidget(makeAppleKpiCard("当前速度", m_kpiSpeed, "#0062CE"), 0, 0);
	kpiGrid->addWidget(makeAppleKpiCard("累计计算", m_kpiTotalHashes, "#1D1D1F"), 0, 1);
	kpiGrid->addWidget(makeAppleKpiCard("运行时间", m_kpiElapsed, "#1D1D1F"), 0, 2);
	kpiGrid->addWidget(makeAppleKpiCard("已命中（CPU 复核）", m_kpiHits, "#008932"), 0, 3);
	m_kpiSpeed->setText("0.000 H/s");
	m_kpiTotalHashes->setText("0");
	m_kpiElapsed->setText("00:00:00");
	m_kpiHits->setText("0");
	lay->addLayout(kpiGrid);

	// 4. Compact Hardware & Status Strip
	auto *hwCard = new QFrame();
	hwCard->setObjectName("card");
	auto *hwLay = new QHBoxLayout(hwCard);
	hwLay->setContentsMargins(16, 10, 16, 10);
	hwLay->setSpacing(12);

	m_dashStatusValue = new QLabel("空闲");
	m_dashStatusValue->setStyleSheet("font-weight:700; color:#1D1D1F;");
	m_dashHardwareLine = new QLabel("正在检测 CPU / GPU / OpenCL...");
	m_dashHardwareLine->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-size:12px;");
	auto *manageDevBtn = new QPushButton("设备管理");
	manageDevBtn->setStyleSheet("padding:4px 12px; font-size:12px;");

	hwLay->addWidget(m_dashStatusValue);
	hwLay->addWidget(m_dashHardwareLine, 1);
	hwLay->addWidget(manageDevBtn);
	lay->addWidget(hwCard);

	// 5. Live Results Card (right on the Home Workbench with inline Copy & Get Private Key buttons!)
	auto *resCard = new QFrame();
	resCard->setObjectName("card");
	auto *resLay = new QVBoxLayout(resCard);
	resLay->setContentsMargins(16, 14, 16, 14);
	resLay->setSpacing(10);

	auto *resHead = new QHBoxLayout();
	resHead->addWidget(makeSectionHeading("命中结果"));
	auto *resHint = new QLabel("私钥默认隐藏；命中后点击行内「获取私钥」即可离线校验并一键复制");
	resHint->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-size:12px; padding-left:8px;");
	resHead->addWidget(resHint);
	resHead->addStretch();

	m_homeBtnRecoverAll = new QPushButton("全部获取 / 导出私钥");
	m_homeBtnRecoverAll->setObjectName("tintedButton");
	m_homeBtnRecoverAll->setStyleSheet("padding:5px 12px; font-size:12px;");
	m_homeBtnClear = new QPushButton("清空");
	m_homeBtnClear->setStyleSheet("padding:5px 12px; font-size:12px;");
	resHead->addWidget(m_homeBtnRecoverAll);
	resHead->addWidget(m_homeBtnClear);
	resLay->addLayout(resHead);

	m_homeHitsTable = new QTableWidget(0, 6);
	m_homeHitsTable->setHorizontalHeaderLabels({"#", "TRON 地址", "匹配规则", "命中时间", "验证状态", "快捷操作"});
	m_homeHitsTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
	m_homeHitsTable->setColumnWidth(0, 44);
	m_homeHitsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_homeHitsTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	m_homeHitsTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	m_homeHitsTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
	m_homeHitsTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
	m_homeHitsTable->setColumnWidth(5, 196);
	m_homeHitsTable->setAlternatingRowColors(true);
	m_homeHitsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_homeHitsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_homeHitsTable->verticalHeader()->setVisible(false);
	resLay->addWidget(m_homeHitsTable, 1);

	lay->addWidget(resCard, 1);

	// Wire workbench controls
	connect(m_homePrefixEdit, &QLineEdit::textChanged, this, &MainWindow::onHomeQuickInputChanged);
	connect(m_homeSuffixEdit, &QLineEdit::textChanged, this, &MainWindow::onHomeQuickInputChanged);
	connect(m_homeCaseCheck, &QCheckBox::toggled, this, &MainWindow::onHomeQuickInputChanged);
	connect(m_homeQuitSpin, qOverload<int>(&QSpinBox::valueChanged), this, &MainWindow::onHomeQuitSpinChanged);
	connect(m_homeMultiRuleBadge, &QPushButton::clicked, this, [this]() { selectPage(1); });
	connect(manageDevBtn, &QPushButton::clicked, this, [this]() { selectPage(2); });
	connect(m_homePrimaryStartBtn, &QPushButton::clicked, this, [this]() {
		if (m_controller->isRunning()) {
			onStopClicked();
		} else {
			onStartClicked();
		}
	});
	connect(m_homeBtnRecoverAll, &QPushButton::clicked, this, &MainWindow::onOfflineRecoverExportClicked);
	connect(m_homeBtnClear, &QPushButton::clicked, this, &MainWindow::onClearResultsClicked);
	connect(m_homeHitsTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
		if (row >= 0 && row < m_hits.size()) {
			HitDetailDialog dlg(m_hits[row], this);
			dlg.exec();
		}
	});

	return page;
}

QWidget *MainWindow::buildRulesPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(22, 18, 22, 18);
	lay->setSpacing(14);

	auto *editorBox = new QGroupBox("新增高级匹配规则（单规则内 前缀 AND 后缀；多规则间 OR）");
	auto *form = new QFormLayout(editorBox);
	form->setSpacing(10);

	m_ruleTypeCombo = new QComboBox();
	m_ruleTypeCombo->addItem("后缀匹配（1–10 位 Base58 后缀）", "suffix");
	m_ruleTypeCombo->addItem("前缀匹配（T 开头 1–10 位前缀）", "prefix");
	m_ruleTypeCombo->addItem("前缀 + 后缀组合匹配（同时满足 AND）", "combo");
	m_ruleTypeCombo->addItem("指定完整 34 位 TRON 地址模板", "template");
	form->addRow("匹配方式：", m_ruleTypeCombo);

	m_prefixEdit = new QLineEdit();
	m_prefixEdit->setPlaceholderText("例如：TAAA 或 TA8（必须以 T 开头，不含 0/O/I/l，范围 T9yD...~TYsb...）");
	form->addRow("地址前缀：", m_prefixEdit);

	m_suffixEdit = new QLineEdit();
	m_suffixEdit->setPlaceholderText("例如：888888 或 MrMiHa（1–10 位 Base58，不含 0/O/I/l）");
	form->addRow("地址后缀：", m_suffixEdit);

	m_templateEdit = new QLineEdit();
	m_templateEdit->setPlaceholderText("输入 34 位 TRON 地址或模板，例如：TUqEg3dzVEJNQSVW2HY98z5X8SBdhmao8D");
	form->addRow("完整地址模板：", m_templateEdit);

	auto *tplLenRow = new QHBoxLayout();
	m_tplPrefixLenSpin = new QSpinBox();
	m_tplPrefixLenSpin->setRange(0, 10);
	m_tplPrefixLenSpin->setValue(0);
	m_tplSuffixLenSpin = new QSpinBox();
	m_tplSuffixLenSpin->setRange(0, 10);
	m_tplSuffixLenSpin->setValue(6);
	tplLenRow->addWidget(new QLabel("模板前缀位数："));
	tplLenRow->addWidget(m_tplPrefixLenSpin);
	tplLenRow->addSpacing(16);
	tplLenRow->addWidget(new QLabel("模板后缀位数："));
	tplLenRow->addWidget(m_tplSuffixLenSpin);
	tplLenRow->addStretch();
	form->addRow("模板截取长度：", tplLenRow);

	auto *optRow = new QHBoxLayout();
	m_ruleCaseInsensitiveCheck = new QCheckBox("该规则不区分字母大小写");
	m_ruleStrictChecksumCheck = new QCheckBox("强制校验 34 位地址 Base58Check 校验和");
	optRow->addWidget(m_ruleCaseInsensitiveCheck);
	optRow->addSpacing(16);
	optRow->addWidget(m_ruleStrictChecksumCheck);
	optRow->addStretch();
	form->addRow("独立规则条件：", optRow);

	m_ruleLiveValidationLabel = new QLabel();
	m_ruleLiveValidationLabel->setWordWrap(true);
	form->addRow("实时校验结果：", m_ruleLiveValidationLabel);

	auto *addRow = new QHBoxLayout();
	m_btnAddRule = new QPushButton("添加到规则列表");
	m_btnAddRule->setObjectName("primaryButton");
	auto *importBtn = new QPushButton("从文件导入规则 (.txt)...");
	auto *removeBtn = new QPushButton("删除选中规则");
	addRow->addWidget(m_btnAddRule);
	addRow->addWidget(importBtn);
	addRow->addWidget(removeBtn);
	addRow->addStretch();
	form->addRow("", addRow);

	lay->addWidget(editorBox);

	auto *listBox = new QGroupBox("当前匹配规则列表（上限 256 条）");
	auto *listLay = new QVBoxLayout(listBox);

	m_rulesTable = new QTableWidget(0, 6);
	m_rulesTable->setHorizontalHeaderLabels({"启用", "类型", "前缀", "后缀", "完整模板 / 位数", "独立条件"});
	m_rulesTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
	m_rulesTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
	m_rulesTable->setAlternatingRowColors(true);
	m_rulesTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_rulesTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_rulesTable->verticalHeader()->setVisible(false);
	listLay->addWidget(m_rulesTable, 1);

	auto *limitRow = new QHBoxLayout();
	m_quitCountSpin = new QSpinBox();
	m_quitCountSpin->setRange(0, 1000000);
	m_quitCountSpin->setValue(1);
	m_quitCountSpin->setToolTip("0 表示不限制数量，连续运行直到手动停止");
	limitRow->addWidget(new QLabel("命中数量限制（0 = 持续运行不自动停止）："));
	limitRow->addWidget(m_quitCountSpin);
	limitRow->addStretch();
	listLay->addLayout(limitRow);

	lay->addWidget(listBox, 1);

	connect(m_ruleTypeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &MainWindow::onRuleTypeChanged);
	connect(m_prefixEdit, &QLineEdit::textChanged, this, &MainWindow::onRuleInputChanged);
	connect(m_suffixEdit, &QLineEdit::textChanged, this, &MainWindow::onRuleInputChanged);
	connect(m_templateEdit, &QLineEdit::textChanged, this, &MainWindow::onRuleInputChanged);
	connect(m_tplPrefixLenSpin, qOverload<int>(&QSpinBox::valueChanged), this, &MainWindow::onRuleInputChanged);
	connect(m_tplSuffixLenSpin, qOverload<int>(&QSpinBox::valueChanged), this, &MainWindow::onRuleInputChanged);
	connect(m_ruleCaseInsensitiveCheck, &QCheckBox::toggled, this, &MainWindow::onRuleInputChanged);
	connect(m_ruleStrictChecksumCheck, &QCheckBox::toggled, this, &MainWindow::onRuleInputChanged);
	connect(m_btnAddRule, &QPushButton::clicked, this, &MainWindow::onAddRuleClicked);
	connect(removeBtn, &QPushButton::clicked, this, &MainWindow::onRemoveSelectedRuleClicked);
	connect(importBtn, &QPushButton::clicked, this, &MainWindow::onImportRulesFileClicked);
	connect(m_rulesTable, &QTableWidget::itemChanged, this, &MainWindow::onRuleTableItemChanged);
	connect(m_quitCountSpin, qOverload<int>(&QSpinBox::valueChanged), this, &MainWindow::onRulesQuitSpinChanged);

	onRuleTypeChanged(0);
	return page;
}

QWidget *MainWindow::buildDevicesPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(22, 18, 22, 18);
	lay->setSpacing(14);

	m_devWarningBanner = new QLabel();
	m_devWarningBanner->setWordWrap(true);
	m_devWarningBanner->setStyleSheet(
		"background:#FEF2F2; color:#B42318; border:1px solid #FECACA; border-radius:12px; padding:10px 14px; font-weight:600;");
	m_devWarningBanner->setVisible(false);
	lay->addWidget(m_devWarningBanner);

	auto *ctrlBox = new QGroupBox("计算后端与多 GPU 调度策略");
	auto *ctrlLay = new QHBoxLayout(ctrlBox);

	m_backendCombo = new QComboBox();
	m_backendCombo->addItem("自动选择（优先 OpenCL GPU，无 GPU 明确切换 CPU）", "auto");
	m_backendCombo->addItem("仅使用 OpenCL 设备（无可用设备时报错提醒）", "opencl");
	m_backendCombo->addItem("仅使用多线程原生 CPU 后端", "cpu");

	m_autoSelectGpuCheck = new QCheckBox("自动启用全部可用 GPU");
	m_autoSelectGpuCheck->setChecked(true);
	m_includeOpenclCpuCheck = new QCheckBox("包含 OpenCL CPU 设备");
	m_includeOpenclCpuCheck->setChecked(false);

	auto *refreshBtn = new QPushButton("重新检测硬件");
	refreshBtn->setObjectName("primaryButton");

	ctrlLay->addWidget(new QLabel("计算后端："));
	ctrlLay->addWidget(m_backendCombo);
	ctrlLay->addSpacing(10);
	ctrlLay->addWidget(m_autoSelectGpuCheck);
	ctrlLay->addWidget(m_includeOpenclCpuCheck);
	ctrlLay->addStretch();
	ctrlLay->addWidget(refreshBtn);
	lay->addWidget(ctrlBox);

	auto *tableBox = new QGroupBox("已检测到的 OpenCL 计算设备（取消“自动启用”后可逐卡手动勾选启用/禁用）");
	auto *tableLay = new QVBoxLayout(tableBox);
	m_devicesTable = new QTableWidget(0, 9);
	m_devicesTable->setHorizontalHeaderLabels(
		{"启用", "索引", "类型", "设备型号", "显存 (MiB)", "计算单元", "OpenCL 平台", "驱动 / OpenCL 版本", "状态与实时速度"});
	m_devicesTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
	m_devicesTable->horizontalHeader()->setSectionResizeMode(7, QHeaderView::Stretch);
	m_devicesTable->setAlternatingRowColors(true);
	m_devicesTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_devicesTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_devicesTable->verticalHeader()->setVisible(false);
	tableLay->addWidget(m_devicesTable, 1);
	lay->addWidget(tableBox, 1);

	connect(refreshBtn, &QPushButton::clicked, this, &MainWindow::onRefreshHardwareClicked);
	connect(m_autoSelectGpuCheck, &QCheckBox::toggled, this, &MainWindow::onAutoSelectGpuToggled);
	connect(m_devicesTable, &QTableWidget::itemChanged, this, &MainWindow::onDeviceTableItemChanged);

	return page;
}

QWidget *MainWindow::buildResultsPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(22, 18, 22, 18);
	lay->setSpacing(12);

	auto *actionRow = new QHBoxLayout();
	auto *copyBtn = new QPushButton("复制选中地址");
	auto *detailBtn = new QPushButton("查看独立验证详情");
	auto *exportPubBtn = new QPushButton("导出公开结果 (JSONL)");
	m_btnClearResultsPage = new QPushButton("清空结果");
	auto *recoverBtn = new QPushButton("离线还原并获取/导出私钥...");
	recoverBtn->setObjectName("primaryButton");

	actionRow->addWidget(copyBtn);
	actionRow->addWidget(detailBtn);
	actionRow->addWidget(exportPubBtn);
	actionRow->addWidget(m_btnClearResultsPage);
	actionRow->addStretch();
	actionRow->addWidget(recoverBtn);
	lay->addLayout(actionRow);

	auto *notice = new QLabel(
		"安全策略：表格默认隐藏私钥且绝不写入日志。点击「离线还原并获取/导出私钥」经您确认后，可直接一键复制 64 位纯私钥或独占导出 JSON 文件。");
	notice->setWordWrap(true);
	notice->setStyleSheet("color:rgba(60, 60, 67, 0.73); font-size:12px;");
	lay->addWidget(notice);

	m_resultsTable = new QTableWidget(0, 6);
	m_resultsTable->setHorizontalHeaderLabels({"序号", "TRON 地址", "匹配规则", "命中时间", "验证状态", "私钥"});
	m_resultsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_resultsTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	m_resultsTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	m_resultsTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
	m_resultsTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
	m_resultsTable->setAlternatingRowColors(true);
	m_resultsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_resultsTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_resultsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_resultsTable->verticalHeader()->setVisible(false);
	lay->addWidget(m_resultsTable, 1);

	connect(copyBtn, &QPushButton::clicked, this, &MainWindow::onCopyAddressClicked);
	connect(detailBtn, &QPushButton::clicked, this, &MainWindow::onInspectHitClicked);
	connect(exportPubBtn, &QPushButton::clicked, this, &MainWindow::onExportPublicResultsClicked);
	connect(m_btnClearResultsPage, &QPushButton::clicked, this, &MainWindow::onClearResultsClicked);
	connect(recoverBtn, &QPushButton::clicked, this, &MainWindow::onOfflineRecoverExportClicked);
	connect(m_resultsTable, &QTableWidget::cellDoubleClicked, this, [this](int, int) { onInspectHitClicked(); });

	return page;
}

QWidget *MainWindow::buildSettingsPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(22, 18, 22, 18);
	lay->setSpacing(14);

	auto *basicBox = new QGroupBox("常规设置与配置管理");
	auto *basicForm = new QFormLayout(basicBox);
	basicForm->setSpacing(10);

	m_outputDirEdit = new QLineEdit();
	m_outputDirEdit->setPlaceholderText("留空不自动写盘；设置后自动追加保存公开结果 tron_hits_public.jsonl（不含私钥）");
	auto *browseOutBtn = new QPushButton("浏览...");
	auto *outRow = new QHBoxLayout();
	outRow->addWidget(m_outputDirEdit);
	outRow->addWidget(browseOutBtn);
	basicForm->addRow("结果保存目录：", outRow);

	m_logLevelCombo = new QComboBox();
	m_logLevelCombo->addItems({"INFO", "WARN", "ERROR"});
	basicForm->addRow("运行日志级别：", m_logLevelCombo);

	m_autoTuneCheck = new QCheckBox("启动 OpenCL 搜索前自动测试并选择最优批次/工作组参数");
	basicForm->addRow("性能自动调优：", m_autoTuneCheck);

	auto *cfgRow = new QHBoxLayout();
	auto *saveCfgBtn = new QPushButton("保存当前配置...");
	auto *loadCfgBtn = new QPushButton("加载配置文件...");
	cfgRow->addWidget(saveCfgBtn);
	cfgRow->addWidget(loadCfgBtn);
	cfgRow->addStretch();
	basicForm->addRow("方案配置：", cfgRow);

	m_advancedModeCheck = new QCheckBox("开启高级模式（展开 GPU 工作组、Kernel 批次、inverse-size 与缓存手动参数）");
	m_advancedModeCheck->setStyleSheet("font-weight:600; color:#0062CE;");
	basicForm->addRow("参数模式：", m_advancedModeCheck);
	lay->addWidget(basicBox);

	m_advancedParamsGroup = new QGroupBox("高级计算内核参数（仅高级模式可见）");
	auto *advGrid = new QGridLayout(m_advancedParamsGroup);
	advGrid->setSpacing(10);

	m_workSizeSpin = new QSpinBox();
	m_workSizeSpin->setRange(0, 4096);
	m_workSizeSpin->setValue(64);
	m_workSizeSpin->setToolTip("0 表示由 OpenCL 驱动自动选择");

	m_inverseSizeSpin = new QSpinBox();
	m_inverseSizeSpin->setRange(1, 1024);
	m_inverseSizeSpin->setValue(255);

	m_inverseMultipleSpin = new QSpinBox();
	m_inverseMultipleSpin->setRange(1, 262144);
	m_inverseMultipleSpin->setValue(16384);

	m_workMaxSpin = new QSpinBox();
	m_workMaxSpin->setRange(0, 16777216);
	m_workMaxSpin->setValue(0);

	m_cpuThreadsSpin = new QSpinBox();
	m_cpuThreadsSpin->setRange(0, 256);
	m_cpuThreadsSpin->setValue(0);
	m_cpuThreadsSpin->setToolTip("0 表示自动使用全部 CPU 逻辑核心");

	m_useCacheCheck = new QCheckBox("启用 SHA-256 内容寻址内核缓存");
	m_useCacheCheck->setChecked(true);

	m_cacheDirEdit = new QLineEdit(".tronaddressgen_cache");
	auto *browseCacheBtn = new QPushButton("目录...");
	m_btnRunAutoTune = new QPushButton("立即实测自动调优");
	m_btnRunAutoTune->setObjectName("primaryButton");

	advGrid->addWidget(new QLabel("GPU 工作组大小 (work)："), 0, 0);
	advGrid->addWidget(m_workSizeSpin, 0, 1);
	advGrid->addWidget(new QLabel("批量模逆宽度 (inverse-size)："), 0, 2);
	advGrid->addWidget(m_inverseSizeSpin, 0, 3);

	advGrid->addWidget(new QLabel("Kernel 批次组数 (inverse-multiple)："), 1, 0);
	advGrid->addWidget(m_inverseMultipleSpin, 1, 1);
	advGrid->addWidget(new QLabel("单次分派上限 (work-max)："), 1, 2);
	advGrid->addWidget(m_workMaxSpin, 1, 3);

	advGrid->addWidget(new QLabel("CPU 后端线程数 (0=自动)："), 2, 0);
	advGrid->addWidget(m_cpuThreadsSpin, 2, 1);
	advGrid->addWidget(m_useCacheCheck, 2, 2, 1, 2);

	auto *cacheRow = new QHBoxLayout();
	cacheRow->addWidget(m_cacheDirEdit);
	cacheRow->addWidget(browseCacheBtn);
	cacheRow->addWidget(m_btnRunAutoTune);
	advGrid->addWidget(new QLabel("内核缓存目录："), 3, 0);
	advGrid->addLayout(cacheRow, 3, 1, 1, 3);

	m_advancedParamsGroup->setVisible(false);
	lay->addWidget(m_advancedParamsGroup);

	auto *logBox = new QGroupBox("运行日志（严格脱敏，绝不包含私钥明文）");
	auto *logLay = new QVBoxLayout(logBox);
	m_logView = new QPlainTextEdit();
	m_logView->setReadOnly(true);
	m_logView->setMaximumBlockCount(1000);
	logLay->addWidget(m_logView, 1);
	lay->addWidget(logBox, 1);

	connect(m_advancedModeCheck, &QCheckBox::toggled, this, &MainWindow::onAdvancedModeToggled);
	connect(browseOutBtn, &QPushButton::clicked, this, &MainWindow::onBrowseOutputDirClicked);
	connect(browseCacheBtn, &QPushButton::clicked, this, &MainWindow::onBrowseCacheDirClicked);
	connect(m_btnRunAutoTune, &QPushButton::clicked, this, &MainWindow::onRunAutoTuneNowClicked);
	connect(m_logLevelCombo, &QComboBox::currentTextChanged, this, &MainWindow::onLogLevelChanged);
	connect(saveCfgBtn, &QPushButton::clicked, this, &MainWindow::onSaveConfigClicked);
	connect(loadCfgBtn, &QPushButton::clicked, this, &MainWindow::onLoadConfigClicked);

	return page;
}

QWidget *MainWindow::buildSecurityPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(22, 18, 22, 18);
	lay->setSpacing(14);

	auto *keyBox = new QGroupBox("三阶段公私钥分离密钥管理（基础私钥绝不进入 GPU 内存）");
	auto *keyLay = new QVBoxLayout(keyBox);
	keyLay->setSpacing(10);

	m_secPubFingerprintLabel = new QLabel("当前尚未加载基础公钥 P0。点击“一键准备本地密钥”或“加载已有公钥”即可就绪。");
	m_secPubFingerprintLabel->setWordWrap(true);
	m_secPubFingerprintLabel->setStyleSheet("font-weight:600; color:#A15200;");
	keyLay->addWidget(m_secPubFingerprintLabel);

	auto *keyBtns = new QHBoxLayout();
	auto *quickBtn = new QPushButton("一键准备本地密钥（推荐）");
	quickBtn->setObjectName("primaryButton");
	auto *genBtn = new QPushButton("自定义路径生成 (k0 / P0)");
	auto *loadPubBtn = new QPushButton("加载已有公钥 (base_pub.json)");
	auto *recoverBtn = new QPushButton("离线还原与获取私钥");
	recoverBtn->setObjectName("tintedButton");
	keyBtns->addWidget(quickBtn);
	keyBtns->addWidget(genBtn);
	keyBtns->addWidget(loadPubBtn);
	keyBtns->addWidget(recoverBtn);
	keyBtns->addStretch();
	keyLay->addLayout(keyBtns);
	lay->addWidget(keyBox);

	auto *statusGrid = new QGridLayout();
	statusGrid->setSpacing(12);
	statusGrid->addWidget(makeAppleInfoCard("私钥安全模式（实时）", m_secPrivModeValue), 0, 0);
	statusGrid->addWidget(makeAppleInfoCard("公钥搜索模式（实时）", m_secPubSearchValue), 0, 1);
	statusGrid->addWidget(makeAppleInfoCard("本地离线还原状态（实时）", m_secRecoverStatusValue), 1, 0);
	statusGrid->addWidget(makeAppleInfoCard("GPU 命中独立验证状态（实时）", m_secVerifyStatusValue), 1, 1);
	statusGrid->addWidget(makeAppleInfoCard("网络访问状态（编译与运行期）", m_secNetworkStatusValue), 2, 0, 1, 2);
	lay->addLayout(statusGrid);

	auto *tip = new QLabel(
		"安全建议：使用生成的 TRON 靓号地址接收大额资产前，请在离线独立钱包复核私钥派生地址一致、小额试转，并优先配置 TRON 多重签名（Multi-Sig）。");
	tip->setWordWrap(true);
	tip->setStyleSheet("background:#FEF2F2; color:#B42318; border:1px solid #FECACA; border-radius:12px; padding:10px 14px; font-weight:500;");
	lay->addWidget(tip);

	auto *stBox = new QGroupBox("内置密码学与 GPU/CPU 交叉验证自检");
	auto *stLay = new QVBoxLayout(stBox);
	auto *stTop = new QHBoxLayout();
	m_btnRunSelfTest = new QPushButton("立即运行全套密码学与 GPU/CPU 自检");
	m_btnRunSelfTest->setObjectName("primaryButton");
	stTop->addWidget(m_btnRunSelfTest);
	stTop->addStretch();
	stLay->addLayout(stTop);

	m_selfTestOutput = new QPlainTextEdit();
	m_selfTestOutput->setReadOnly(true);
	m_selfTestOutput->setPlaceholderText("点击上方按钮，独立验证 Keccak-256、SHA-256、secp256k1、1–10 位后缀边界、CSPRNG 以及 GPU/CPU 逐比特一致性...");
	stLay->addWidget(m_selfTestOutput, 1);
	lay->addWidget(stBox, 1);

	connect(quickBtn, &QPushButton::clicked, this, &MainWindow::onQuickKeySetupClicked);
	connect(genBtn, &QPushButton::clicked, this, &MainWindow::onOpenKeygenDialog);
	connect(loadPubBtn, &QPushButton::clicked, this, &MainWindow::onLoadPubFileClicked);
	connect(recoverBtn, &QPushButton::clicked, this, &MainWindow::onOfflineRecoverExportClicked);
	connect(m_btnRunSelfTest, &QPushButton::clicked, this, &MainWindow::onRunSelfTestClicked);

	return page;
}

// ---------- Home Workbench <-> Rules Synchronization ----------

void MainWindow::syncHomeQuickPanelFromRules() {
	m_syncingQuickRule = true;
	int enabledCount = 0;
	int firstEnabled = -1;
	for (int i = 0; i < m_rules.size(); ++i) {
		if (m_rules[i].enabled) {
			if (firstEnabled < 0) firstEnabled = i;
			++enabledCount;
		}
	}

	const bool isSimpleSingleRule = (m_rules.size() == 1 && m_rules[0].enabled && m_rules[0].ruleType != "template");
	m_homePrefixEdit->setEnabled(isSimpleSingleRule || m_rules.isEmpty());
	m_homeSuffixEdit->setEnabled(isSimpleSingleRule || m_rules.isEmpty());
	m_homeCaseCheck->setEnabled(isSimpleSingleRule || m_rules.isEmpty());

	if (isSimpleSingleRule) {
		const auto &r = m_rules[0];
		m_homePrefixEdit->setText(r.prefix);
		m_homeSuffixEdit->setText(r.suffix);
		m_homeCaseCheck->setChecked(r.caseInsensitive);
		m_homeMultiRuleBadge->setText("高级多规则 →");
	} else if (m_rules.isEmpty()) {
		m_homePrefixEdit->clear();
		m_homeSuffixEdit->clear();
		m_homeCaseCheck->setChecked(false);
		m_homeMultiRuleBadge->setText("高级多规则 →");
	} else {
		m_homeMultiRuleBadge->setText(QString("多规则模式（已启用 %1 条）→").arg(enabledCount));
	}

	m_syncingQuickRule = false;
	updateHomeAddressPreview();
}

void MainWindow::updateHomeAddressPreview() {
	if (m_rules.size() > 1 || (m_rules.size() == 1 && m_rules[0].ruleType == "template")) {
		int enabled = 0;
		for (const auto &r : m_rules) {
			if (r.enabled) ++enabled;
		}
		m_homePreviewLabel->setText(
			QString("<span style='color:#0062CE; font-weight:700;'>多规则 / 模板搜索模式</span>"
			        "<span style='color:#6E6E73;'>  ·  当前已启用 %1 条规则（点右上角“多规则模式”管理）</span>")
				.arg(enabled));
		m_homeValidationLabel->setStyleSheet("color:#008932; font-size:12px; font-weight:600;");
		m_homeValidationLabel->setText(enabled > 0 ? "✓ 高级多规则已就绪，可直接点击「开始搜索」。" : "✗ 当前没有启用的匹配规则，请在“高级多规则”中勾选至少一条。");
		return;
	}

	const QString p = m_homePrefixEdit->text().trimmed();
	const QString s = m_homeSuffixEdit->text().trimmed();

	QString previewPrefix = p.isEmpty() ? "T" : p;
	int middleDots = 34 - previewPrefix.size() - s.size();
	if (middleDots < 4) middleDots = 4;
	const QString dots(middleDots, QChar(0x2022));

	QString html;
	if (!p.isEmpty()) {
		html += QString("<span style='color:#0062CE; font-weight:800;'>%1</span>").arg(p.toHtmlEscaped());
	} else {
		html += "<span style='color:#1D1D1F; font-weight:700;'>T</span>";
	}
	html += QString("<span style='color:#AEAEB2;'>%1</span>").arg(dots);
	if (!s.isEmpty()) {
		html += QString("<span style='color:#0062CE; font-weight:800;'>%1</span>").arg(s.toHtmlEscaped());
	}
	m_homePreviewLabel->setText(html);

	if (p.isEmpty() && s.isEmpty()) {
		m_homeValidationLabel->setStyleSheet("color:#DE332A; font-size:12px; font-weight:600;");
		m_homeValidationLabel->setText("✗ 请至少输入 1–10 位前缀（以 T 开头）或 1–10 位后缀（合法 Base58 字符）。");
		return;
	}

	GuiRuleSpec spec;
	if (!p.isEmpty() && !s.isEmpty()) {
		spec.ruleType = "combo";
		spec.prefix = p;
		spec.suffix = s;
	} else if (!p.isEmpty()) {
		spec.ruleType = "prefix";
		spec.prefix = p;
	} else {
		spec.ruleType = "suffix";
		spec.suffix = s;
	}
	spec.caseInsensitive = m_homeCaseCheck->isChecked();

	QString msg;
	bool isWarn = false;
	const bool ok = SearchController::validateRuleSpec(spec, msg, &isWarn);
	if (ok) {
		m_homeValidationLabel->setStyleSheet(isWarn ? "color:#A15200; font-size:12px; font-weight:600;" : "color:#008932; font-size:12px; font-weight:600;");
		m_homeValidationLabel->setText((isWarn ? "⚠ " : "✓ ") + msg);
	} else {
		m_homeValidationLabel->setStyleSheet("color:#DE332A; font-size:12px; font-weight:600;");
		m_homeValidationLabel->setText("✗ " + msg);
	}
}

void MainWindow::onHomeQuickInputChanged() {
	if (m_syncingQuickRule) return;
	const QString p = m_homePrefixEdit->text().trimmed();
	const QString s = m_homeSuffixEdit->text().trimmed();

	if (m_rules.size() <= 1 && (m_rules.isEmpty() || m_rules[0].ruleType != "template")) {
		if (p.isEmpty() && s.isEmpty()) {
			m_rules.clear();
		} else {
			GuiRuleSpec spec;
			if (!p.isEmpty() && !s.isEmpty()) {
				spec.ruleType = "combo";
				spec.prefix = p;
				spec.suffix = s;
			} else if (!p.isEmpty()) {
				spec.ruleType = "prefix";
				spec.prefix = p;
			} else {
				spec.ruleType = "suffix";
				spec.suffix = s;
			}
			spec.caseInsensitive = m_homeCaseCheck->isChecked();
			spec.enabled = true;
			m_rules = {spec};
		}
		rebuildRulesTable();
	}
	updateHomeAddressPreview();
}

void MainWindow::onHomeQuitSpinChanged(int value) {
	if (m_quitCountSpin && m_quitCountSpin->value() != value) {
		m_quitCountSpin->blockSignals(true);
		m_quitCountSpin->setValue(value);
		m_quitCountSpin->blockSignals(false);
	}
}

void MainWindow::onRulesQuitSpinChanged(int value) {
	if (m_homeQuitSpin && m_homeQuitSpin->value() != value) {
		m_homeQuitSpin->blockSignals(true);
		m_homeQuitSpin->setValue(value);
		m_homeQuitSpin->blockSignals(false);
	}
}

void MainWindow::appendHitToHomeTable(const GuiHitItem &hit, int hitIndex) {
	const int row = m_homeHitsTable->rowCount();
	m_homeHitsTable->insertRow(row);
	m_homeHitsTable->setRowHeight(row, 40);

	m_homeHitsTable->setItem(row, 0, new QTableWidgetItem(QString::number(hit.sequence)));
	auto *addrItem = new QTableWidgetItem(hit.address);
	addrItem->setFont(QFont("Consolas", 10, QFont::Bold));
	m_homeHitsTable->setItem(row, 1, addrItem);
	m_homeHitsTable->setItem(row, 2, new QTableWidgetItem(hit.ruleDesc));
	m_homeHitsTable->setItem(row, 3, new QTableWidgetItem(hit.hitTimestamp));

	auto *verItem = new QTableWidgetItem(hit.cpuVerified ? "✓ 已复核" : "未验证");
	verItem->setForeground(hit.cpuVerified ? QColor("#008932") : QColor("#DE332A"));
	m_homeHitsTable->setItem(row, 4, verItem);

	auto *ops = new QWidget();
	auto *opsLay = new QHBoxLayout(ops);
	opsLay->setContentsMargins(6, 4, 6, 4);
	opsLay->setSpacing(6);

	auto *copyBtn = new QPushButton("复制地址");
	copyBtn->setStyleSheet("padding:4px 10px; font-size:12px;");
	auto *keyBtn = new QPushButton("获取私钥");
	keyBtn->setObjectName("primaryButton");
	keyBtn->setStyleSheet("padding:4px 10px; font-size:12px;");

	connect(copyBtn, &QPushButton::clicked, this, [this, addr = hit.address, copyBtn]() {
		QApplication::clipboard()->setText(addr);
		copyBtn->setText("已复制 ✓");
		statusBar()->showMessage("已复制 TRON 地址：" + addr);
	});
	connect(keyBtn, &QPushButton::clicked, this, [this, hitIndex]() {
		recoverSingleHitByIndex(hitIndex);
	});

	opsLay->addWidget(copyBtn);
	opsLay->addWidget(keyBtn);
	m_homeHitsTable->setCellWidget(row, 5, ops);
}

void MainWindow::recoverSingleHitByIndex(int hitIndex) {
	if (hitIndex < 0 || hitIndex >= m_hits.size()) return;
	OfflineRecoverDialog dlg(m_controller, {m_hits[hitIndex]}, this);
	dlg.exec();
}

GuiSearchSettings MainWindow::collectSettings() const {
	GuiSearchSettings s;
	s.backend = m_backendCombo->currentData().toString();
	s.autoSelectGpu = m_autoSelectGpuCheck->isChecked();
	s.includeOpenclCpu = m_includeOpenclCpuCheck->isChecked();
	for (int r = 0; r < m_devicesTable->rowCount(); ++r) {
		auto *chkItem = m_devicesTable->item(r, 0);
		auto *idxItem = m_devicesTable->item(r, 1);
		if (chkItem && idxItem && chkItem->checkState() == Qt::Checked) {
			s.enabledDeviceIndices.push_back(idxItem->text().toInt());
		}
	}
	s.worksizeLocal = static_cast<size_t>(m_workSizeSpin->value());
	s.worksizeMax = static_cast<size_t>(m_workMaxSpin->value());
	s.inverseSize = static_cast<size_t>(m_inverseSizeSpin->value());
	s.inverseMultiple = static_cast<size_t>(m_inverseMultipleSpin->value());
	s.autoTune = m_autoTuneCheck->isChecked();
	s.useCache = m_useCacheCheck->isChecked();
	s.cacheDir = m_cacheDirEdit->text().trimmed();
	s.cpuThreads = static_cast<unsigned int>(m_cpuThreadsSpin->value());
	s.quitCount = static_cast<uint64_t>(m_quitCountSpin->value());
	s.outputDir = m_outputDirEdit->text().trimmed();
	s.logLevel = m_logLevelCombo->currentText();
	s.advancedMode = m_advancedModeCheck->isChecked();
	return s;
}

void MainWindow::rebuildRulesTable() {
	m_updatingRulesTable = true;
	m_rulesTable->setRowCount(m_rules.size());
	for (int i = 0; i < m_rules.size(); ++i) {
		const auto &r = m_rules[i];

		auto *enItem = new QTableWidgetItem();
		enItem->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
		enItem->setCheckState(r.enabled ? Qt::Checked : Qt::Unchecked);
		m_rulesTable->setItem(i, 0, enItem);

		QString typeLabel = "后缀";
		if (r.ruleType == "prefix") typeLabel = "前缀";
		else if (r.ruleType == "combo") typeLabel = "组合 (AND)";
		else if (r.ruleType == "template") typeLabel = "完整模板";
		m_rulesTable->setItem(i, 1, new QTableWidgetItem(typeLabel));
		m_rulesTable->setItem(i, 2, new QTableWidgetItem(r.prefix.isEmpty() ? "-" : r.prefix));
		m_rulesTable->setItem(i, 3, new QTableWidgetItem(r.suffix.isEmpty() ? "-" : r.suffix));

		QString tplInfo = "-";
		if (r.ruleType == "template") {
			tplInfo = QString("%1 (前%2/后%3)").arg(r.templateAddr).arg(r.prefixCount).arg(r.suffixCount);
		}
		m_rulesTable->setItem(i, 4, new QTableWidgetItem(tplInfo));

		QStringList conds;
		conds << (r.caseInsensitive ? "不区分大小写" : "区分大小写");
		if (r.ruleType == "template" && r.strictAddress) conds << "严格校验和";
		m_rulesTable->setItem(i, 5, new QTableWidgetItem(conds.join(" | ")));
	}
	m_updatingRulesTable = false;
}

void MainWindow::updateControlButtonsState(bool running, bool paused) {
	m_btnStart->setEnabled(!running);
	m_btnPause->setEnabled(running && !paused);
	m_btnResume->setEnabled(running && paused);
	m_btnStop->setEnabled(running);
	if (m_homeBtnClear) m_homeBtnClear->setEnabled(!running);
	if (m_btnClearResultsPage) m_btnClearResultsPage->setEnabled(!running);
	m_btnRunSelfTest->setEnabled(!running);
	if (m_btnRunAutoTune) m_btnRunAutoTune->setEnabled(!running);

	if (m_homePrimaryStartBtn) {
		if (running) {
			m_homePrimaryStartBtn->setText("停止搜索");
			m_homePrimaryStartBtn->setObjectName("dangerButton");
		} else {
			m_homePrimaryStartBtn->setText("开始搜索");
			m_homePrimaryStartBtn->setObjectName("primaryButton");
		}
		m_homePrimaryStartBtn->style()->unpolish(m_homePrimaryStartBtn);
		m_homePrimaryStartBtn->style()->polish(m_homePrimaryStartBtn);
	}
}

void MainWindow::updateSecurityIndicators() {
	const auto hw = m_controller->hardwareOverview();

	m_secPrivModeValue->setText(
		QString("三阶段公私钥分离模式（OS CSPRNG: %1 + 群阶拒绝采样；GUI 内存不保留基础私钥 k0）")
			.arg(hw.csprngBackend.isEmpty() ? "检测中" : hw.csprngBackend));

	if (m_controller->hasPublicKey()) {
		const QString fp = m_controller->publicKeyHex().left(16) + "..." + m_controller->publicKeyHex().right(12);
		m_secPubSearchValue->setText(
			QString("已就绪（内核 profanity_init_pubkey 仅接收公开点 P0 = %1，零私钥进入 GPU 显存）").arg(fp));
		m_secPubFingerprintLabel->setStyleSheet("font-weight:600; color:#008932;");
		m_secPubFingerprintLabel->setText(
			QString("✓ 已加载基础公钥 P0（来源：%1） | 基础地址 A0：%2 | 公钥指纹：%3")
				.arg(m_controller->publicKeySourcePath(), m_controller->baseAddress(), fp));
		m_topPubKeyBtn->setText(QString("✓ 公钥 P0 已就绪 (%1...)").arg(m_controller->publicKeyHex().left(8)));
		m_topPubKeyBtn->setStyleSheet(
			"background:#ECFDF3; color:#008932; border:1px solid #BBF7D0; border-radius:14px; padding:5px 13px; font-weight:600; font-size:12px;");
	} else {
		m_secPubSearchValue->setText("待配置基础公钥 P0（点击“一键准备本地密钥”或开始搜索时自动引导）");
		m_secPubFingerprintLabel->setStyleSheet("font-weight:600; color:#A15200;");
		m_secPubFingerprintLabel->setText("当前尚未加载基础公钥 P0。点击“一键准备本地密钥”即可自动生成并加载。");
		m_topPubKeyBtn->setText("密钥：待准备（点击一键设置）");
		m_topPubKeyBtn->setStyleSheet(
			"background:#FFF7ED; color:#A15200; border:1px solid #FED7AA; border-radius:14px; padding:5px 13px; font-weight:600; font-size:12px;");
	}

	m_secRecoverStatusValue->setText(m_controller->lastRecoveryStatus());

	const uint64_t okHits = m_controller->totalSessionVerifiedHits();
	const uint64_t failHits = m_controller->totalSessionVerificationFailures();
	m_secVerifyStatusValue->setText(
		QString("已强制启用（每条 GPU/CPU 命中经独立 CPU 重算校验；本会话通过 %1 条，异常中止 %2 次）")
			.arg(okHits).arg(failHits));

	m_secNetworkStatusValue->setText(
		"100% 离线本地运行（编译期零网络库链接，未使用 QtNetwork / libcurl / WinHTTP / Socket，旧版 --post 已永久禁用）");
}

int MainWindow::logSeverityRank(const QString &level) const {
	if (level == "ERROR") return 2;
	if (level == "WARN") return 1;
	return 0;
}

void MainWindow::appendFilteredLog(const QString &level, const QString &timestamp, const QString &message) {
	const int minRank = logSeverityRank(m_logLevelCombo->currentText());
	if (logSeverityRank(level) < minRank) {
		return;
	}
	m_logView->appendPlainText(QString("[%1] [%2] %3").arg(timestamp, level, message));
}

// ---------- Slots ----------

void MainWindow::onQuickKeySetupClicked() {
	if (m_controller->isRunning()) {
		QMessageBox::information(this, "提示", "请先停止当前搜索任务，再更换基础密钥。");
		return;
	}

	const QString defaultDir = SearchController::defaultKeyWorkspaceDir();
	QMessageBox box(this);
	box.setWindowTitle("准备本地基础密钥（公私钥分离安全模式）");
	box.setIcon(QMessageBox::Information);
	box.setText("为保护资产安全，GPU 搜索仅使用公开公钥 P0，基础私钥 k0 始终保存在本地硬盘（不进入 GPU 内存）。");
	box.setInformativeText(
		QString("选择“一键自动生成”将在本地安全目录自动生成不重名的密钥文件并立刻就绪：\n%1").arg(defaultDir));

	QPushButton *btnQuick = box.addButton("一键生成并加载（推荐）", QMessageBox::AcceptRole);
	QPushButton *btnLoadPub = box.addButton("加载已有公钥...", QMessageBox::ActionRole);
	QPushButton *btnCustom = box.addButton("自定义保存路径...", QMessageBox::ActionRole);
	box.addButton("取消", QMessageBox::RejectRole);
	box.setDefaultButton(btnQuick);
	box.exec();

	if (box.clickedButton() == btnQuick) {
		QString keyPath, pubPath, err;
		if (!m_controller->quickGenerateBaseKeypairInDir(defaultDir, keyPath, pubPath, err)) {
			QMessageBox::warning(this, "生成密钥失败", err);
			return;
		}
		statusBar()->showMessage("✓ 已自动生成基础密钥并加载公钥 P0：" + keyPath);
	} else if (box.clickedButton() == btnLoadPub) {
		onLoadPubFileClicked();
	} else if (box.clickedButton() == btnCustom) {
		onOpenKeygenDialog();
	}
}

void MainWindow::onStartClicked() {
	if (!m_controller->hasPublicKey()) {
		const QString defaultDir = SearchController::defaultKeyWorkspaceDir();
		QMessageBox box(this);
		box.setWindowTitle("首次搜索 — 一键准备基础密钥");
		box.setIcon(QMessageBox::Question);
		box.setText("开始搜索前需要一对本地基础密钥（GPU 仅使用公钥 P0，基础私钥 k0 留在本地离线文件）。");
		box.setInformativeText(
			QString("点击下方“一键生成并立即搜索”，将自动在以下目录保存基础密钥并直接开始搜索：\n%1\n"
			        "稍后命中靓号点击「获取私钥」时会自动关联该文件，无需手动寻找。")
				.arg(defaultDir));

		QPushButton *btnQuickStart = box.addButton("一键生成并立即搜索（推荐）", QMessageBox::AcceptRole);
		QPushButton *btnLoadPub = box.addButton("加载已有公钥...", QMessageBox::ActionRole);
		QPushButton *btnCustom = box.addButton("自定义路径...", QMessageBox::ActionRole);
		box.addButton("取消", QMessageBox::RejectRole);
		box.setDefaultButton(btnQuickStart);
		box.exec();

		if (box.clickedButton() == btnQuickStart) {
			QString keyPath, pubPath, err;
			if (!m_controller->quickGenerateBaseKeypairInDir(defaultDir, keyPath, pubPath, err)) {
				QMessageBox::warning(this, "生成基础密钥失败", err);
				return;
			}
			statusBar()->showMessage("已自动生成本地基础密钥：" + keyPath);
		} else if (box.clickedButton() == btnLoadPub) {
			onLoadPubFileClicked();
		} else if (box.clickedButton() == btnCustom) {
			onOpenKeygenDialog();
		} else {
			return;
		}
		if (!m_controller->hasPublicKey()) {
			return;
		}
	}

	QString err;
	const GuiSearchSettings settings = collectSettings();
	if (!m_controller->startSearch(m_rules, settings, err)) {
		QMessageBox::warning(this, "无法启动搜索", err);
		return;
	}
	statusBar()->showMessage("搜索任务已启动...");
}

void MainWindow::onPauseClicked() {
	m_controller->pauseSearch();
	statusBar()->showMessage("搜索已暂停（计算设备已进入休眠，保留上下文）");
}

void MainWindow::onResumeClicked() {
	m_controller->resumeSearch();
	statusBar()->showMessage("搜索已恢复运行");
}

void MainWindow::onStopClicked() {
	m_controller->stopSearchAsync();
	statusBar()->showMessage("正在优雅停止搜索并释放 OpenCL 资源...");
}

void MainWindow::onClearResultsClicked() {
	if (m_controller->isRunning()) {
		QMessageBox::information(this, "提示", "请先停止搜索再清空结果列表。");
		return;
	}
	m_hits.clear();
	m_resultsTable->setRowCount(0);
	m_homeHitsTable->setRowCount(0);
	m_kpiHits->setText("0");
	statusBar()->showMessage("已清空搜索结果列表。");
}

void MainWindow::onSaveConfigClicked() {
	const QString path = QFileDialog::getSaveFileName(
		this, "保存搜索配置（仅含公开规则与参数，不含私钥）",
		QDir(SearchController::defaultKeyWorkspaceDir()).filePath("tron_search_profile.json"),
		"JSON 配置文件 (*.json);;所有文件 (*)");
	if (path.isEmpty()) return;

	QString err;
	if (!m_controller->saveConfigProfile(path, m_rules, collectSettings(), err)) {
		QMessageBox::warning(this, "保存配置失败", err);
		return;
	}
	QMessageBox::information(this, "配置已保存", "搜索配置已安全保存至：\n" + path);
}

void MainWindow::onLoadConfigClicked() {
	if (m_controller->isRunning()) {
		QMessageBox::warning(this, "提示", "请先停止当前搜索再加载配置。");
		return;
	}
	const QString path = QFileDialog::getOpenFileName(
		this, "加载搜索配置", SearchController::defaultKeyWorkspaceDir(), "JSON 配置文件 (*.json);;所有文件 (*)");
	if (path.isEmpty()) return;

	QVector<GuiRuleSpec> loadedRules;
	GuiSearchSettings loadedSettings;
	QString pubFile;
	QString err;
	if (!m_controller->loadConfigProfile(path, loadedRules, loadedSettings, pubFile, err)) {
		QMessageBox::warning(this, "加载配置失败", err);
		return;
	}

	m_rules = loadedRules;
	rebuildRulesTable();
	syncHomeQuickPanelFromRules();

	const int bIdx = m_backendCombo->findData(loadedSettings.backend);
	if (bIdx >= 0) m_backendCombo->setCurrentIndex(bIdx);
	m_autoSelectGpuCheck->setChecked(loadedSettings.autoSelectGpu);
	m_includeOpenclCpuCheck->setChecked(loadedSettings.includeOpenclCpu);
	m_workSizeSpin->setValue(static_cast<int>(loadedSettings.worksizeLocal));
	m_workMaxSpin->setValue(static_cast<int>(loadedSettings.worksizeMax));
	m_inverseSizeSpin->setValue(static_cast<int>(loadedSettings.inverseSize));
	m_inverseMultipleSpin->setValue(static_cast<int>(loadedSettings.inverseMultiple));
	m_autoTuneCheck->setChecked(loadedSettings.autoTune);
	m_useCacheCheck->setChecked(loadedSettings.useCache);
	m_cacheDirEdit->setText(loadedSettings.cacheDir);
	m_cpuThreadsSpin->setValue(static_cast<int>(loadedSettings.cpuThreads));
	m_quitCountSpin->setValue(static_cast<int>(loadedSettings.quitCount));
	m_homeQuitSpin->setValue(static_cast<int>(loadedSettings.quitCount));
	m_outputDirEdit->setText(loadedSettings.outputDir);
	m_logLevelCombo->setCurrentText(loadedSettings.logLevel);
	m_advancedModeCheck->setChecked(loadedSettings.advancedMode);

	if (!pubFile.isEmpty() && QFile::exists(pubFile)) {
		QString pubErr;
		m_controller->loadPublicKeyFromFile(pubFile, pubErr);
	}
	statusBar()->showMessage("已加载搜索配置文件：" + path);
}

void MainWindow::onRuleTypeChanged(int) {
	const QString t = m_ruleTypeCombo->currentData().toString();
	m_prefixEdit->setEnabled(t == "prefix" || t == "combo");
	m_suffixEdit->setEnabled(t == "suffix" || t == "combo");
	m_templateEdit->setEnabled(t == "template");
	m_tplPrefixLenSpin->setEnabled(t == "template");
	m_tplSuffixLenSpin->setEnabled(t == "template");
	m_ruleStrictChecksumCheck->setEnabled(t == "template");
	onRuleInputChanged();
}

void MainWindow::onRuleInputChanged() {
	GuiRuleSpec spec;
	spec.ruleType = m_ruleTypeCombo->currentData().toString();
	spec.prefix = m_prefixEdit->text().trimmed();
	spec.suffix = m_suffixEdit->text().trimmed();
	spec.templateAddr = m_templateEdit->text().trimmed();
	spec.prefixCount = m_tplPrefixLenSpin->value();
	spec.suffixCount = m_tplSuffixLenSpin->value();
	spec.caseInsensitive = m_ruleCaseInsensitiveCheck->isChecked();
	spec.strictAddress = m_ruleStrictChecksumCheck->isChecked();

	QString msg;
	bool isWarn = false;
	const bool ok = SearchController::validateRuleSpec(spec, msg, &isWarn);
	m_btnAddRule->setEnabled(ok);
	if (ok) {
		m_ruleLiveValidationLabel->setStyleSheet(isWarn ? "color:#A15200; font-weight:600;" : "color:#008932; font-weight:600;");
		m_ruleLiveValidationLabel->setText((isWarn ? "⚠ " : "✓ ") + msg);
	} else {
		m_ruleLiveValidationLabel->setStyleSheet("color:#DE332A; font-weight:600;");
		m_ruleLiveValidationLabel->setText("✗ " + msg);
	}
}

void MainWindow::onAddRuleClicked() {
	if (m_rules.size() >= static_cast<int>(Mode::MAX_RULES)) {
		QMessageBox::warning(this, "规则上限", QString("最多支持 %1 条并发匹配规则。").arg(Mode::MAX_RULES));
		return;
	}
	GuiRuleSpec spec;
	spec.ruleType = m_ruleTypeCombo->currentData().toString();
	spec.prefix = (spec.ruleType == "prefix" || spec.ruleType == "combo") ? m_prefixEdit->text().trimmed() : "";
	spec.suffix = (spec.ruleType == "suffix" || spec.ruleType == "combo") ? m_suffixEdit->text().trimmed() : "";
	spec.templateAddr = (spec.ruleType == "template") ? m_templateEdit->text().trimmed() : "";
	spec.prefixCount = m_tplPrefixLenSpin->value();
	spec.suffixCount = m_tplSuffixLenSpin->value();
	spec.caseInsensitive = m_ruleCaseInsensitiveCheck->isChecked();
	spec.strictAddress = m_ruleStrictChecksumCheck->isChecked();
	spec.enabled = true;

	QString msg;
	if (!SearchController::validateRuleSpec(spec, msg)) {
		QMessageBox::warning(this, "规则格式无效", msg);
		return;
	}

	m_rules.push_back(std::move(spec));
	rebuildRulesTable();
	syncHomeQuickPanelFromRules();
	statusBar()->showMessage("已添加匹配规则，当前规则总数：" + QString::number(m_rules.size()));
}

void MainWindow::onRemoveSelectedRuleClicked() {
	const auto rows = m_rulesTable->selectionModel()->selectedRows();
	if (rows.isEmpty()) return;
	QVector<int> idxList;
	for (const auto &idx : rows) idxList.push_back(idx.row());
	std::sort(idxList.begin(), idxList.end(), std::greater<int>());
	for (int r : idxList) {
		if (r >= 0 && r < m_rules.size()) m_rules.removeAt(r);
	}
	rebuildRulesTable();
	syncHomeQuickPanelFromRules();
}

void MainWindow::onImportRulesFileClicked() {
	const QString path = QFileDialog::getOpenFileName(
		this, "导入规则文本文件", QDir::currentPath(), "文本文件 (*.txt);;所有文件 (*)");
	if (path.isEmpty()) return;

	QFile file(path);
	if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
		QMessageBox::warning(this, "打开失败", file.errorString());
		return;
	}
	int added = 0;
	QTextStream in(&file);
	while (!in.atEnd()) {
		QString line = in.readLine().trimmed();
		if (line.isEmpty() || line.startsWith('#') || line.startsWith("//")) continue;
		GuiRuleSpec spec;
		spec.caseInsensitive = m_ruleCaseInsensitiveCheck->isChecked();
		spec.strictAddress = m_ruleStrictChecksumCheck->isChecked();
		const int colon = line.indexOf(':');
		if (colon >= 0) {
			const QString p = line.left(colon).trimmed();
			const QString s = line.mid(colon + 1).trimmed();
			if (!p.isEmpty() && !s.isEmpty()) {
				spec.ruleType = "combo";
				spec.prefix = p;
				spec.suffix = s;
			} else if (!p.isEmpty()) {
				spec.ruleType = "prefix";
				spec.prefix = p;
			} else {
				spec.ruleType = "suffix";
				spec.suffix = s;
			}
		} else {
			spec.ruleType = "template";
			spec.templateAddr = line;
			spec.prefixCount = m_tplPrefixLenSpin->value();
			spec.suffixCount = m_tplSuffixLenSpin->value();
		}
		QString msg;
		if (SearchController::validateRuleSpec(spec, msg) && m_rules.size() < static_cast<int>(Mode::MAX_RULES)) {
			m_rules.push_back(std::move(spec));
			++added;
		}
	}
	rebuildRulesTable();
	syncHomeQuickPanelFromRules();
	QMessageBox::information(this, "导入完成", QString("成功从文件导入 %1 条有效规则。").arg(added));
}

void MainWindow::onRuleTableItemChanged(QTableWidgetItem *item) {
	if (m_updatingRulesTable || !item || item->column() != 0) return;
	const int row = item->row();
	if (row >= 0 && row < m_rules.size()) {
		m_rules[row].enabled = (item->checkState() == Qt::Checked);
		syncHomeQuickPanelFromRules();
	}
}

void MainWindow::onRefreshHardwareClicked() {
	m_controller->refreshHardware(true);
	statusBar()->showMessage("已完成 CPU / GPU / OpenCL 运行环境重新检测。");
}

void MainWindow::onAutoSelectGpuToggled(bool checked) {
	m_updatingDevicesTable = true;
	for (int r = 0; r < m_devicesTable->rowCount(); ++r) {
		auto *chk = m_devicesTable->item(r, 0);
		if (!chk) continue;
		if (checked) {
			chk->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
		} else {
			chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
		}
	}
	m_updatingDevicesTable = false;
}

void MainWindow::onDeviceTableItemChanged(QTableWidgetItem *item) {
	if (m_updatingDevicesTable || !item || item->column() != 0) return;
	const int row = item->row();
	auto *stateItem = m_devicesTable->item(row, 8);
	if (stateItem && !m_controller->isRunning()) {
		stateItem->setText(item->checkState() == Qt::Checked ? "已启用（就绪）" : "已禁用");
	}
}

void MainWindow::onCopyAddressClicked() {
	const auto rows = m_resultsTable->selectionModel()->selectedRows();
	if (rows.isEmpty()) {
		QMessageBox::information(this, "提示", "请先在表格中选择一条或多条命中记录。");
		return;
	}
	QStringList addrs;
	for (const auto &idx : rows) {
		if (idx.row() >= 0 && idx.row() < m_hits.size()) {
			addrs << m_hits[idx.row()].address;
		}
	}
	QApplication::clipboard()->setText(addrs.join("\n"));
	statusBar()->showMessage(QString("已复制 %1 个 TRON 地址至剪贴板。").arg(addrs.size()));
}

void MainWindow::onInspectHitClicked() {
	const int row = m_resultsTable->currentRow();
	if (row < 0 || row >= m_hits.size()) {
		QMessageBox::information(this, "提示", "请先选择一条命中记录。");
		return;
	}
	HitDetailDialog dlg(m_hits[row], this);
	dlg.exec();
}

void MainWindow::onExportPublicResultsClicked() {
	if (m_hits.isEmpty()) {
		QMessageBox::information(this, "提示", "当前没有可导出的搜索结果。");
		return;
	}
	const QString path = QFileDialog::getSaveFileName(
		this, "导出公开搜索结果（仅含地址与偏移量，不含私钥）",
		QDir(SearchController::defaultKeyWorkspaceDir()).filePath("tron_hits_public.jsonl"),
		"JSONL 文件 (*.jsonl);;所有文件 (*)");
	if (path.isEmpty()) return;

	QString err;
	if (!m_controller->exportPublicHitsJsonl(path, m_hits, err)) {
		QMessageBox::warning(this, "导出失败", err);
		return;
	}
	QMessageBox::information(this, "导出成功", QString("已导出 %1 条公开命中记录至：\n%2").arg(m_hits.size()).arg(path));
}

void MainWindow::onOfflineRecoverExportClicked() {
	if (m_hits.isEmpty()) {
		QMessageBox::information(this, "提示", "当前结果列表为空，暂无待还原的命中记录。");
		return;
	}
	QVector<GuiHitItem> selected;
	if (m_pages->currentIndex() == 3) {
		const auto rows = m_resultsTable->selectionModel()->selectedRows();
		for (const auto &idx : rows) {
			if (idx.row() >= 0 && idx.row() < m_hits.size()) selected.push_back(m_hits[idx.row()]);
		}
	}
	if (selected.isEmpty()) {
		selected = m_hits;
	}

	OfflineRecoverDialog dlg(m_controller, selected, this);
	dlg.exec();
}

void MainWindow::onAdvancedModeToggled(bool checked) {
	m_advancedParamsGroup->setVisible(checked);
}

void MainWindow::onBrowseOutputDirClicked() {
	const QString dir = QFileDialog::getExistingDirectory(this, "选择搜索结果保存目录", m_outputDirEdit->text());
	if (!dir.isEmpty()) m_outputDirEdit->setText(dir);
}

void MainWindow::onBrowseCacheDirClicked() {
	const QString dir = QFileDialog::getExistingDirectory(this, "选择 OpenCL 内核缓存目录", m_cacheDirEdit->text());
	if (!dir.isEmpty()) m_cacheDirEdit->setText(dir);
}

void MainWindow::onRunAutoTuneNowClicked() {
	QString err;
	if (!m_controller->runAutoTuneAsync(m_rules, collectSettings(), err)) {
		QMessageBox::warning(this, "无法运行自动调优", err);
		return;
	}
	m_btnRunAutoTune->setEnabled(false);
	statusBar()->showMessage("正在实测候选 GPU 工作组与批次参数，请稍候...");
}

void MainWindow::onLogLevelChanged(const QString &) {
	m_logView->clear();
	for (const auto &e : m_allLogs) {
		appendFilteredLog(e.level, e.time, e.message);
	}
}

void MainWindow::onOpenKeygenDialog() {
	KeygenDialog dlg(m_controller, this);
	dlg.exec();
}

void MainWindow::onLoadPubFileClicked() {
	const QString path = QFileDialog::getOpenFileName(
		this, "选择基础公钥文件 (base_pub.json)", SearchController::defaultKeyWorkspaceDir(), "JSON/文本文件 (*.json *.txt *.hex);;所有文件 (*)");
	if (path.isEmpty()) return;

	QString err;
	if (!m_controller->loadPublicKeyFromFile(path, err)) {
		QMessageBox::warning(this, "加载公钥失败", err);
		return;
	}
	statusBar()->showMessage("已安全加载基础公钥文件：" + path);
}

void MainWindow::onRunSelfTestClicked() {
	QString err;
	const bool allowCpuOcl = (m_controller->hardwareOverview().gpuCount == 0);
	if (!m_controller->runSelfTestAsync(allowCpuOcl, err)) {
		QMessageBox::warning(this, "无法运行自检", err);
		return;
	}
	m_btnRunSelfTest->setEnabled(false);
	m_selfTestOutput->setPlainText("正在运行内置密码学、1–10 位后缀边界、CPU 后端与 OpenCL 交叉验证，请稍候...");
}

// ---------- Controller Signal Handlers ----------

void MainWindow::onHardwareRefreshed(const GuiHardwareOverview &ov) {
	if (ov.gpuCount > 0) {
		uint64_t totalMemMiB = 0;
		for (const auto &d : ov.devices) {
			if (d.deviceType == "GPU") totalMemMiB += d.globalMemMiB;
		}
		m_dashHardwareLine->setText(
			QString("GPU：%1 张可用（显存 %2 MiB） · CPU：%3 · OpenCL：%4")
				.arg(ov.gpuCount).arg(totalMemMiB).arg(ov.cpuSummary, ov.openclStatusText));
		m_dashOpenclWarnBanner->setVisible(false);
		m_devWarningBanner->setVisible(false);
	} else {
		m_dashHardwareLine->setText(
			QString("GPU：未检测到物理显卡（已切换 CPU 后备） · CPU：%1 · OpenCL：%2")
				.arg(ov.cpuSummary, ov.openclStatusText));
		const QString warnText = "⚠ 未检测到可用的 OpenCL 物理 GPU（已自动准备多线程 CPU 后备，绝不伪装 GPU 工作）：" + ov.openclDiagnostic;
		m_dashOpenclWarnBanner->setText(warnText);
		m_dashOpenclWarnBanner->setVisible(true);
		m_devWarningBanner->setText(warnText);
		m_devWarningBanner->setVisible(true);
	}

	m_updatingDevicesTable = true;
	m_devicesTable->setRowCount(ov.devices.size());

	for (int i = 0; i < ov.devices.size(); ++i) {
		const auto &d = ov.devices[i];

		auto *chk = new QTableWidgetItem();
		chk->setCheckState(d.enabled ? Qt::Checked : Qt::Unchecked);
		if (m_autoSelectGpuCheck->isChecked()) {
			chk->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
		} else {
			chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
		}
		m_devicesTable->setItem(i, 0, chk);
		m_devicesTable->setItem(i, 1, new QTableWidgetItem(QString::number(d.index)));
		m_devicesTable->setItem(i, 2, new QTableWidgetItem(d.deviceType));
		m_devicesTable->setItem(i, 3, new QTableWidgetItem(d.name));
		m_devicesTable->setItem(i, 4, new QTableWidgetItem(QString::number(d.globalMemMiB)));
		m_devicesTable->setItem(i, 5, new QTableWidgetItem(QString::number(d.computeUnits)));
		m_devicesTable->setItem(i, 6, new QTableWidgetItem(d.platform));
		m_devicesTable->setItem(i, 7, new QTableWidgetItem(QString("%1 | %2").arg(d.driverVersion, d.openclVersion)));
		m_devicesTable->setItem(i, 8, new QTableWidgetItem(d.runState));
	}
	m_updatingDevicesTable = false;
	updateSecurityIndicators();
}

void MainWindow::onPublicKeyChanged(bool, const QString &, const QString &, const QString &) {
	updateSecurityIndicators();
}

void MainWindow::onStateChanged(const QString &stateText, bool running, bool paused) {
	m_topStateBadge->setText("● " + stateText);
	m_dashStatusValue->setText(stateText);
	if (stateText == "运行中") {
		m_topStateBadge->setStyleSheet("background:rgba(0, 122, 255, 0.14); color:#0062CE; border-radius:14px; padding:5px 12px; font-weight:700; font-size:12px;");
	} else if (stateText == "已暂停") {
		m_topStateBadge->setStyleSheet("background:#FFF7ED; color:#A15200; border-radius:14px; padding:5px 12px; font-weight:700; font-size:12px;");
	} else if (stateText == "异常") {
		m_topStateBadge->setStyleSheet("background:#FEF2F2; color:#DE332A; border-radius:14px; padding:5px 12px; font-weight:700; font-size:12px;");
	} else {
		m_topStateBadge->setStyleSheet("background:rgba(120, 120, 128, 0.12); color:#3C3C43; border-radius:14px; padding:5px 12px; font-weight:700; font-size:12px;");
	}
	updateControlButtonsState(running, paused);
}

void MainWindow::onTelemetryUpdated(const GuiTelemetrySnapshot &snap) {
	m_kpiSpeed->setText(SearchController::formatSpeed(snap.totalSpeed));
	m_kpiTotalHashes->setText(QString::number(snap.totalHashes));
	m_kpiElapsed->setText(SearchController::formatDuration(snap.activeElapsedSeconds));
	m_kpiHits->setText(QString::number(m_hits.size()));

	if (!snap.activeBackend.isEmpty()) {
		m_dashStatusValue->setText(QString("%1 · %2").arg(snap.engineState, snap.activeBackend));
	}

	for (const auto &du : snap.deviceUpdates) {
		const QString speedStr = SearchController::formatSpeed(du.currentSpeed);
		for (int r = 0; r < m_devicesTable->rowCount(); ++r) {
			auto *idxItem = m_devicesTable->item(r, 1);
			if (idxItem && idxItem->text().toInt() == du.index) {
				if (auto *st = m_devicesTable->item(r, 8)) {
					st->setText(QString("%1 | %2").arg(du.runState, speedStr));
				}
				break;
			}
		}
	}
	updateSecurityIndicators();
}

void MainWindow::onHitVerified(const GuiHitItem &hit) {
	const int hitIndex = m_hits.size();
	m_hits.push_back(hit);

	// 1. Add to Home Workbench live hit table with inline Copy / Get Private Key actions
	appendHitToHomeTable(hit, hitIndex);

	// 2. Add to Full Results table (Page 3)
	const int row = m_resultsTable->rowCount();
	m_resultsTable->insertRow(row);
	m_resultsTable->setRowHeight(row, 36);

	m_resultsTable->setItem(row, 0, new QTableWidgetItem(QString::number(hit.sequence)));
	auto *addrItem = new QTableWidgetItem(hit.address);
	addrItem->setFont(QFont("Consolas", 10, QFont::Bold));
	m_resultsTable->setItem(row, 1, addrItem);
	m_resultsTable->setItem(row, 2, new QTableWidgetItem(hit.ruleDesc));
	m_resultsTable->setItem(row, 3, new QTableWidgetItem(hit.hitTimestamp));

	auto *verItem = new QTableWidgetItem(hit.cpuVerified ? "CPU 独立复核: PASS" : "未验证");
	verItem->setForeground(hit.cpuVerified ? QColor("#008932") : QColor("#DE332A"));
	m_resultsTable->setItem(row, 4, verItem);

	auto *privItem = new QTableWidgetItem("已隐藏（点「获取私钥」离线还原）");
	privItem->setForeground(QColor("#6E6E73"));
	m_resultsTable->setItem(row, 5, privItem);

	m_kpiHits->setText(QString::number(m_hits.size()));
	updateSecurityIndicators();
	statusBar()->showMessage(QString("✓ 命中并复核通过 #%1：%2（可直接点击行内「获取私钥」）").arg(hit.sequence).arg(hit.address));
}

void MainWindow::onLogEmitted(const QString &level, const QString &message) {
	const QString ts = QDateTime::currentDateTime().toString("HH:mm:ss");
	m_allLogs.push_back({level, ts, message});
	if (m_allLogs.size() > 2000) {
		m_allLogs.remove(0, 500);
	}
	appendFilteredLog(level, ts, message);
}

void MainWindow::onSearchFinished(bool hadErrors, const QString &summaryMessage) {
	statusBar()->showMessage(summaryMessage);
	onLogEmitted(hadErrors ? "ERROR" : "INFO", summaryMessage);
	if (hadErrors) {
		QMessageBox::critical(this, "搜索异常中止", summaryMessage);
	}
	updateSecurityIndicators();
}

void MainWindow::onSelfTestFinished(const GuiSelfTestSummary &summary) {
	m_btnRunSelfTest->setEnabled(!m_controller->isRunning());
	QStringList out;
	out << QString("=== TronAddressGen 内置密码学与 GPU/CPU 自检结果 ===");
	out << QString("OS CSPRNG: %1").arg(summary.csprngBackend);
	out << "";
	for (const auto &l : summary.lines) out << l;
	out << "";
	out << QString("汇总：通过=%1, 失败=%2, 跳过=%3").arg(summary.passed).arg(summary.failed).arg(summary.skipped);
	m_selfTestOutput->setPlainText(out.join("\n"));
	statusBar()->showMessage(QString("内置自检完成：通过=%1, 失败=%2, 跳过=%3")
		.arg(summary.passed).arg(summary.failed).arg(summary.skipped));
}

void MainWindow::onAutoTuneFinished(
	bool success,
	size_t bestWork,
	size_t bestInverseSize,
	size_t bestInverseMultiple,
	const QString &report) {
	if (m_btnRunAutoTune) m_btnRunAutoTune->setEnabled(!m_controller->isRunning());
	if (success) {
		m_workSizeSpin->setValue(static_cast<int>(bestWork));
		m_inverseSizeSpin->setValue(static_cast<int>(bestInverseSize));
		m_inverseMultipleSpin->setValue(static_cast<int>(bestInverseMultiple));
		onLogEmitted("INFO", "自动调优完成：\n" + report);
		QMessageBox::information(this, "自动调优完成", "已为当前设备选出最优参数并自动填入高级设置：\n\n" + report);
	} else {
		onLogEmitted("WARN", "自动调优未完成：" + report);
		QMessageBox::warning(this, "自动调优提示", report);
	}
}

void MainWindow::onRecoveryStatusUpdated(const QString &) {
	updateSecurityIndicators();
}
