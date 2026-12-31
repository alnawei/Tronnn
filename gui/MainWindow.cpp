#include "MainWindow.hpp"

#include "AppVersion.hpp"
#include "Dialogs.hpp"

#include <QAbstractItemView>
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
#include <QMessageBox>
#include <QScrollArea>
#include <QSplitter>
#include <QStatusBar>
#include <QTextStream>
#include <QVBoxLayout>

namespace {

QFrame *makeCard(const QString &title, QLabel *&valueLabelOut, const QString &accentColor = "#0F6CBD") {
	auto *card = new QFrame();
	card->setObjectName("card");
	auto *lay = new QVBoxLayout(card);
	lay->setContentsMargins(14, 12, 14, 12);
	lay->setSpacing(6);

	auto *t = new QLabel(title);
	t->setStyleSheet("color:#64748B; font-size:12px; font-weight:600;");
	lay->addWidget(t);

	valueLabelOut = new QLabel("-");
	valueLabelOut->setWordWrap(true);
	valueLabelOut->setStyleSheet(QString("color:%1; font-size:18px; font-weight:700;").arg(accentColor));
	lay->addWidget(valueLabelOut);
	return card;
}

QFrame *makeInfoCard(const QString &title, QLabel *&valueLabelOut) {
	auto *card = new QFrame();
	card->setObjectName("card");
	auto *lay = new QVBoxLayout(card);
	lay->setContentsMargins(14, 10, 14, 10);
	lay->setSpacing(4);

	auto *t = new QLabel(title);
	t->setStyleSheet("color:#64748B; font-size:12px; font-weight:600;");
	lay->addWidget(t);

	valueLabelOut = new QLabel("-");
	valueLabelOut->setWordWrap(true);
	valueLabelOut->setStyleSheet("color:#0F172A; font-size:13px; font-weight:500;");
	lay->addWidget(valueLabelOut);
	return card;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
	: QMainWindow(parent), m_controller(new SearchController(this)) {
	setWindowTitle(QString("%1 v%2").arg(trongui::APP_DISPLAY_NAME, trongui::APP_VERSION));
	resize(1240, 820);
	setMinimumSize(980, 680);

	applyModernStyleSheet();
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

	// Seed one sensible default example rule (user can edit/replace immediately)
	GuiRuleSpec defaultRule;
	defaultRule.ruleType = "suffix";
	defaultRule.suffix = "888888";
	defaultRule.enabled = true;
	m_rules.push_back(defaultRule);
	rebuildRulesTable();
	onRuleInputChanged();

	// Auto-detect CPU, GPU, and OpenCL runtime on startup
	m_controller->refreshHardware(true);
	updateControlButtonsState(false, false);
	updateSecurityIndicators();

	statusBar()->showMessage(QString("就绪 — %1 v%2（完全离线本地运行）").arg(trongui::APP_NAME, trongui::APP_VERSION));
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

void MainWindow::applyModernStyleSheet() {
	setStyleSheet(R"(
		QMainWindow { background: #F1F5F9; }
		QWidget { font-family: "Microsoft YaHei UI", "Segoe UI", "Noto Sans CJK SC", "PingFang SC", sans-serif; font-size: 13px; color: #0F172A; }
		QListWidget#navList {
			background: #0F172A;
			border: none;
			color: #CBD5E1;
			padding: 10px 8px;
			outline: 0;
		}
		QListWidget#navList::item {
			padding: 12px 14px;
			margin: 3px 0;
			border-radius: 8px;
			font-size: 13px;
			font-weight: 600;
		}
		QListWidget#navList::item:selected {
			background: #0F6CBD;
			color: #FFFFFF;
		}
		QListWidget#navList::item:hover:!selected {
			background: #1E293B;
			color: #FFFFFF;
		}
		QFrame#topBar {
			background: #FFFFFF;
			border-bottom: 1px solid #E2E8F0;
		}
		QFrame#card {
			background: #FFFFFF;
			border: 1px solid #E2E8F0;
			border-radius: 10px;
		}
		QGroupBox {
			background: #FFFFFF;
			border: 1px solid #E2E8F0;
			border-radius: 10px;
			margin-top: 10px;
			padding: 14px 12px 12px 12px;
			font-weight: 600;
			color: #1E293B;
		}
		QGroupBox::title {
			subcontrol-origin: margin;
			left: 12px;
			padding: 0 6px;
			color: #0F172A;
		}
		QPushButton {
			background: #FFFFFF;
			border: 1px solid #CBD5E1;
			border-radius: 6px;
			padding: 6px 14px;
			font-weight: 600;
			color: #1E293B;
		}
		QPushButton:hover { background: #F8FAFC; border-color: #94A3B8; }
		QPushButton:disabled { background: #F1F5F9; color: #94A3B8; border-color: #E2E8F0; }
		QPushButton#primaryButton {
			background: #0F6CBD;
			border: 1px solid #0F6CBD;
			color: #FFFFFF;
		}
		QPushButton#primaryButton:hover { background: #115EA3; }
		QPushButton#primaryButton:disabled { background: #93C5FD; border-color: #93C5FD; color: #FFFFFF; }
		QPushButton#successButton {
			background: #107C10;
			border: 1px solid #107C10;
			color: #FFFFFF;
		}
		QPushButton#successButton:hover { background: #0E6A0E; }
		QPushButton#dangerButton {
			background: #C42B1C;
			border: 1px solid #C42B1C;
			color: #FFFFFF;
		}
		QPushButton#dangerButton:hover { background: #A52216; }
		QPushButton#dangerButton:disabled { background: #FCA5A5; border-color: #FCA5A5; color: #FFFFFF; }
		QLineEdit, QSpinBox, QComboBox {
			background: #FFFFFF;
			border: 1px solid #CBD5E1;
			border-radius: 6px;
			padding: 5px 8px;
			min-height: 24px;
		}
		QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: #0F6CBD; }
		QTableWidget {
			background: #FFFFFF;
			border: 1px solid #E2E8F0;
			border-radius: 8px;
			gridline-color: #F1F5F9;
			selection-background-color: #DBEAFE;
			selection-color: #0F172A;
		}
		QHeaderView::section {
			background: #F8FAFC;
			color: #334155;
			border: none;
			border-bottom: 1px solid #E2E8F0;
			border-right: 1px solid #F1F5F9;
			padding: 7px 8px;
			font-weight: 600;
		}
		QPlainTextEdit {
			background: #0F172A;
			color: #E2E8F0;
			border: 1px solid #1E293B;
			border-radius: 8px;
			font-family: "Consolas", "Cascadia Mono", "DejaVu Sans Mono", monospace;
			font-size: 12px;
			padding: 8px;
		}
	)");
}

void MainWindow::setupUi() {
	auto *central = new QWidget(this);
	setCentralWidget(central);

	auto *rootLay = new QHBoxLayout(central);
	rootLay->setContentsMargins(0, 0, 0, 0);
	rootLay->setSpacing(0);

	// Left Navigation Sidebar
	auto *sideFrame = new QFrame();
	sideFrame->setFixedWidth(210);
	sideFrame->setStyleSheet("background:#0F172A;");
	auto *sideLay = new QVBoxLayout(sideFrame);
	sideLay->setContentsMargins(0, 14, 0, 12);
	sideLay->setSpacing(8);

	auto *brandTitle = new QLabel(QString("  %1").arg(trongui::APP_NAME));
	brandTitle->setStyleSheet("color:#FFFFFF; font-size:18px; font-weight:800; padding:4px 10px;");
	auto *brandSub = new QLabel(QString("  v%1 · 离线安全桌面版").arg(trongui::APP_VERSION));
	brandSub->setStyleSheet("color:#94A3B8; font-size:11px; padding:0 10px 8px 10px;");
	sideLay->addWidget(brandTitle);
	sideLay->addWidget(brandSub);

	m_navList = new QListWidget();
	m_navList->setObjectName("navList");
	m_navList->addItem("首页概览");
	m_navList->addItem("地址匹配设置");
	m_navList->addItem("GPU 设备管理");
	m_navList->addItem("搜索结果管理");
	m_navList->addItem("参数与运行日志");
	m_navList->addItem("安全中心与密钥");
	m_navList->setCurrentRow(0);
	sideLay->addWidget(m_navList, 1);

	auto *sideFooter = new QLabel("  100% 离线 · 零联网\n  公私钥分离 + CPU复核");
	sideFooter->setStyleSheet("color:#64748B; font-size:11px; padding:8px 10px;");
	sideLay->addWidget(sideFooter);
	rootLay->addWidget(sideFrame);

	// Right main column: Top persistent control bar + Stacked Pages
	auto *rightCol = new QWidget();
	auto *rightLay = new QVBoxLayout(rightCol);
	rightLay->setContentsMargins(0, 0, 0, 0);
	rightLay->setSpacing(0);

	rightLay->addWidget(buildTopControlBar());

	m_pages = new QStackedWidget();
	m_pages->addWidget(buildDashboardPage());
	m_pages->addWidget(buildRulesPage());
	m_pages->addWidget(buildDevicesPage());
	m_pages->addWidget(buildResultsPage());
	m_pages->addWidget(buildSettingsPage());
	m_pages->addWidget(buildSecurityPage());
	rightLay->addWidget(m_pages, 1);

	rootLay->addWidget(rightCol, 1);

	connect(m_navList, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);
}

QWidget *MainWindow::buildTopControlBar() {
	auto *bar = new QFrame();
	bar->setObjectName("topBar");
	auto *lay = new QHBoxLayout(bar);
	lay->setContentsMargins(16, 10, 16, 10);
	lay->setSpacing(8);

	m_topStateBadge = new QLabel("状态：空闲");
	m_topStateBadge->setStyleSheet("background:#F1F5F9; color:#334155; border-radius:12px; padding:5px 12px; font-weight:700;");
	lay->addWidget(m_topStateBadge);

	m_topPubKeyBadge = new QLabel("公钥 P0：未加载（点击配置）");
	m_topPubKeyBadge->setStyleSheet("background:#FEF3C7; color:#92400E; border-radius:12px; padding:5px 12px; font-weight:600;");
	lay->addWidget(m_topPubKeyBadge);

	lay->addStretch();

	m_btnStart = new QPushButton("开始搜索");
	m_btnStart->setObjectName("primaryButton");
	m_btnPause = new QPushButton("暂停搜索");
	m_btnResume = new QPushButton("恢复搜索");
	m_btnResume->setObjectName("successButton");
	m_btnStop = new QPushButton("停止搜索");
	m_btnStop->setObjectName("dangerButton");
	m_btnClear = new QPushButton("清空结果");
	m_btnSaveCfg = new QPushButton("保存配置");
	m_btnLoadCfg = new QPushButton("加载配置");

	lay->addWidget(m_btnStart);
	lay->addWidget(m_btnPause);
	lay->addWidget(m_btnResume);
	lay->addWidget(m_btnStop);
	lay->addWidget(m_btnClear);
	lay->addWidget(m_btnSaveCfg);
	lay->addWidget(m_btnLoadCfg);

	connect(m_btnStart, &QPushButton::clicked, this, &MainWindow::onStartClicked);
	connect(m_btnPause, &QPushButton::clicked, this, &MainWindow::onPauseClicked);
	connect(m_btnResume, &QPushButton::clicked, this, &MainWindow::onResumeClicked);
	connect(m_btnStop, &QPushButton::clicked, this, &MainWindow::onStopClicked);
	connect(m_btnClear, &QPushButton::clicked, this, &MainWindow::onClearResultsClicked);
	connect(m_btnSaveCfg, &QPushButton::clicked, this, &MainWindow::onSaveConfigClicked);
	connect(m_btnLoadCfg, &QPushButton::clicked, this, &MainWindow::onLoadConfigClicked);

	return bar;
}

QWidget *MainWindow::buildDashboardPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(18, 16, 18, 16);
	lay->setSpacing(14);

	auto *headerRow = new QHBoxLayout();
	m_dashVersionLabel = new QLabel(QString("%1 v%2").arg(trongui::APP_DISPLAY_NAME, trongui::APP_VERSION));
	m_dashVersionLabel->setStyleSheet("font-size:18px; font-weight:700; color:#0F172A;");
	auto *quickKeygenBtn = new QPushButton("阶段 1：生成离线基础密钥对");
	quickKeygenBtn->setObjectName("primaryButton");
	auto *quickLoadPubBtn = new QPushButton("加载已有公钥 (base_pub.json)");
	headerRow->addWidget(m_dashVersionLabel);
	headerRow->addStretch();
	headerRow->addWidget(quickLoadPubBtn);
	headerRow->addWidget(quickKeygenBtn);
	lay->addLayout(headerRow);

	connect(quickKeygenBtn, &QPushButton::clicked, this, &MainWindow::onOpenKeygenDialog);
	connect(quickLoadPubBtn, &QPushButton::clicked, this, &MainWindow::onLoadPubFileClicked);

	// Explicit OpenCL / GPU missing warning banner (hidden only when physical GPU is truly ready)
	m_dashOpenclWarnBanner = new QLabel();
	m_dashOpenclWarnBanner->setWordWrap(true);
	m_dashOpenclWarnBanner->setStyleSheet(
		"background:#FFFBEB; color:#92400E; border:1px solid #FDE68A; border-radius:8px; padding:10px 12px; font-weight:600;");
	m_dashOpenclWarnBanner->setVisible(false);
	lay->addWidget(m_dashOpenclWarnBanner);

	// KPI row: Current Speed, Cumulative Hashes, Active Elapsed Time, Total Hits
	auto *kpiGrid = new QGridLayout();
	kpiGrid->setSpacing(12);
	kpiGrid->addWidget(makeCard("当前搜索速度", m_kpiSpeed, "#0F6CBD"), 0, 0);
	kpiGrid->addWidget(makeCard("累计搜索次数", m_kpiTotalHashes, "#0F172A"), 0, 1);
	kpiGrid->addWidget(makeCard("运行时间", m_kpiElapsed, "#0F172A"), 0, 2);
	kpiGrid->addWidget(makeCard("总命中数量 (CPU已复核)", m_kpiHits, "#107C10"), 0, 3);
	m_kpiSpeed->setText("0.000 H/s");
	m_kpiTotalHashes->setText("0");
	m_kpiElapsed->setText("00:00:00");
	m_kpiHits->setText("0");
	lay->addLayout(kpiGrid);

	// Environment & Status cards: Run Status, CPU Status, GPU Status, OpenCL Runtime
	auto *envGrid = new QGridLayout();
	envGrid->setSpacing(12);
	envGrid->addWidget(makeInfoCard("软件运行状态", m_dashStatusValue), 0, 0);
	envGrid->addWidget(makeInfoCard("CPU 状态", m_dashCpuValue), 0, 1);
	envGrid->addWidget(makeInfoCard("GPU 状态", m_dashGpuValue), 1, 0);
	envGrid->addWidget(makeInfoCard("OpenCL 运行环境", m_dashOpenclValue), 1, 1);
	m_dashStatusValue->setText("空闲（等待配置公钥并开始搜索）");
	lay->addLayout(envGrid);

	// Live per-device speed overview
	auto *devBox = new QGroupBox("实时计算设备运行状态");
	auto *devLay = new QVBoxLayout(devBox);
	m_dashDeviceTable = new QTableWidget(0, 5);
	m_dashDeviceTable->setHorizontalHeaderLabels({"设备编号", "类型", "设备型号", "运行状态", "实时速度"});
	m_dashDeviceTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	m_dashDeviceTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_dashDeviceTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_dashDeviceTable->verticalHeader()->setVisible(false);
	devLay->addWidget(m_dashDeviceTable);
	lay->addWidget(devBox, 1);

	return page;
}

QWidget *MainWindow::buildRulesPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(18, 16, 18, 16);
	lay->setSpacing(12);

	auto *editorBox = new QGroupBox("新增匹配规则（实时格式与波场主网可达性校验）");
	auto *form = new QFormLayout(editorBox);
	form->setSpacing(8);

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

	// Multi-rule list & hit count limit
	auto *listBox = new QGroupBox("当前匹配规则列表（单规则内 前缀 AND 后缀；多规则间 OR，上限 256 条）");
	auto *listLay = new QVBoxLayout(listBox);

	m_rulesTable = new QTableWidget(0, 6);
	m_rulesTable->setHorizontalHeaderLabels({"启用", "类型", "前缀", "后缀", "完整模板 / 位数", "独立条件"});
	m_rulesTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
	m_rulesTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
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

	onRuleTypeChanged(0);
	return page;
}

QWidget *MainWindow::buildDevicesPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(18, 16, 18, 16);
	lay->setSpacing(12);

	m_devWarningBanner = new QLabel();
	m_devWarningBanner->setWordWrap(true);
	m_devWarningBanner->setStyleSheet(
		"background:#FEF2F2; color:#991B1B; border:1px solid #FECACA; border-radius:8px; padding:10px 12px; font-weight:600;");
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
	m_includeOpenclCpuCheck = new QCheckBox("包含 OpenCL CPU 设备（如 PoCL）");
	m_includeOpenclCpuCheck->setChecked(false);

	auto *refreshBtn = new QPushButton("重新检测硬件设备");
	refreshBtn->setObjectName("primaryButton");

	ctrlLay->addWidget(new QLabel("计算后端："));
	ctrlLay->addWidget(m_backendCombo);
	ctrlLay->addSpacing(12);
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
	lay->setContentsMargins(18, 16, 18, 16);
	lay->setSpacing(12);

	auto *actionRow = new QHBoxLayout();
	auto *copyBtn = new QPushButton("复制选中地址");
	auto *detailBtn = new QPushButton("查看独立验证详情");
	auto *exportPubBtn = new QPushButton("导出公开结果 (JSONL)");
	auto *recoverBtn = new QPushButton("离线还原并授权导出私钥...");
	recoverBtn->setObjectName("dangerButton");

	actionRow->addWidget(copyBtn);
	actionRow->addWidget(detailBtn);
	actionRow->addWidget(exportPubBtn);
	actionRow->addStretch();
	actionRow->addWidget(recoverBtn);
	lay->addLayout(actionRow);

	auto *notice = new QLabel(
		"安全策略：私钥默认永久隐藏且绝不写入普通日志。点击“离线还原并授权导出私钥”需提供阶段 1 生成的离线基础私钥并经用户明确授权。");
	notice->setWordWrap(true);
	notice->setStyleSheet("color:#475569; font-size:12px;");
	lay->addWidget(notice);

	m_resultsTable = new QTableWidget(0, 6);
	m_resultsTable->setHorizontalHeaderLabels({"序号", "TRON 地址", "匹配规则", "命中时间", "验证状态", "私钥"});
	m_resultsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_resultsTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	m_resultsTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	m_resultsTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
	m_resultsTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
	m_resultsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_resultsTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_resultsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_resultsTable->verticalHeader()->setVisible(false);
	lay->addWidget(m_resultsTable, 1);

	connect(copyBtn, &QPushButton::clicked, this, &MainWindow::onCopyAddressClicked);
	connect(detailBtn, &QPushButton::clicked, this, &MainWindow::onInspectHitClicked);
	connect(exportPubBtn, &QPushButton::clicked, this, &MainWindow::onExportPublicResultsClicked);
	connect(recoverBtn, &QPushButton::clicked, this, &MainWindow::onOfflineRecoverExportClicked);
	connect(m_resultsTable, &QTableWidget::cellDoubleClicked, this, [this](int, int) { onInspectHitClicked(); });

	return page;
}

QWidget *MainWindow::buildSettingsPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(18, 16, 18, 16);
	lay->setSpacing(12);

	// Standard settings (always visible)
	auto *basicBox = new QGroupBox("常规设置");
	auto *basicForm = new QFormLayout(basicBox);

	m_outputDirEdit = new QLineEdit();
	m_outputDirEdit->setPlaceholderText("留空表示不自动写盘；设置后自动追加保存公开结果 tron_hits_public.jsonl（不含私钥）");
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

	m_advancedModeCheck = new QCheckBox("开启高级模式（展开 GPU 工作组、Kernel 批次、inverse-size 与缓存手动参数）");
	m_advancedModeCheck->setStyleSheet("font-weight:600; color:#0F6CBD;");
	basicForm->addRow("参数模式：", m_advancedModeCheck);
	lay->addWidget(basicBox);

	// Advanced settings (hidden in normal mode!)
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

	// Live log panel (secret-free)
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

	return page;
}

QWidget *MainWindow::buildSecurityPage() {
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(18, 16, 18, 16);
	lay->setSpacing(12);

	// Key workflow actions
	auto *keyBox = new QGroupBox("三阶段公私钥分离密钥管理（基础私钥绝不进入 GPU 内存）");
	auto *keyLay = new QVBoxLayout(keyBox);

	m_secPubFingerprintLabel = new QLabel("当前尚未加载基础公钥 P0。请先生成离线基础密钥对，或加载已有 base_pub.json。");
	m_secPubFingerprintLabel->setWordWrap(true);
	m_secPubFingerprintLabel->setStyleSheet("font-weight:600; color:#92400E;");
	keyLay->addWidget(m_secPubFingerprintLabel);

	auto *keyBtns = new QHBoxLayout();
	auto *genBtn = new QPushButton("阶段 1：离线生成基础密钥对 (k0 / P0)");
	genBtn->setObjectName("primaryButton");
	auto *loadPubBtn = new QPushButton("阶段 2：加载基础公钥文件 (base_pub.json)");
	auto *recoverBtn = new QPushButton("阶段 3：离线还原与授权导出私钥");
	recoverBtn->setObjectName("dangerButton");
	keyBtns->addWidget(genBtn);
	keyBtns->addWidget(loadPubBtn);
	keyBtns->addWidget(recoverBtn);
	keyBtns->addStretch();
	keyLay->addLayout(keyBtns);
	lay->addWidget(keyBox);

	// Real-time security status cards (all backed by actual engine/runtime state)
	auto *statusGrid = new QGridLayout();
	statusGrid->setSpacing(10);
	statusGrid->addWidget(makeInfoCard("私钥安全模式（实时）", m_secPrivModeValue), 0, 0);
	statusGrid->addWidget(makeInfoCard("公钥搜索模式（实时）", m_secPubSearchValue), 0, 1);
	statusGrid->addWidget(makeInfoCard("本地离线还原状态（实时）", m_secRecoverStatusValue), 1, 0);
	statusGrid->addWidget(makeInfoCard("GPU 命中独立验证状态（实时）", m_secVerifyStatusValue), 1, 1);
	statusGrid->addWidget(makeInfoCard("网络访问状态（编译与运行期）", m_secNetworkStatusValue), 2, 0, 1, 2);
	lay->addLayout(statusGrid);

	auto *tip = new QLabel(
		"安全导出提示：使用任何生成的 TRON 靓号地址存储资金前，请在离线环境复核私钥可正确派生出目标地址，并优先为高价值账户配置 TRON 多重签名（Multi-Sig）。");
	tip->setWordWrap(true);
	tip->setStyleSheet("background:#FEF2F2; color:#991B1B; border:1px solid #FECACA; border-radius:8px; padding:10px; font-weight:500;");
	lay->addWidget(tip);

	// Built-in Self-Test Runner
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
	m_selfTestOutput->setPlaceholderText("点击上方按钮，在本地独立验证 Keccak-256、SHA-256、secp256k1、1–10 位后缀边界、CSPRNG 以及 GPU/CPU 逐比特一致性...");
	stLay->addWidget(m_selfTestOutput, 1);
	lay->addWidget(stBox, 1);

	connect(genBtn, &QPushButton::clicked, this, &MainWindow::onOpenKeygenDialog);
	connect(loadPubBtn, &QPushButton::clicked, this, &MainWindow::onLoadPubFileClicked);
	connect(recoverBtn, &QPushButton::clicked, this, &MainWindow::onOfflineRecoverExportClicked);
	connect(m_btnRunSelfTest, &QPushButton::clicked, this, &MainWindow::onRunSelfTestClicked);

	return page;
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
	m_btnClear->setEnabled(!running);
	m_btnRunSelfTest->setEnabled(!running);
	if (m_btnRunAutoTune) m_btnRunAutoTune->setEnabled(!running);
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
		m_secPubFingerprintLabel->setStyleSheet("font-weight:600; color:#065F46;");
		m_secPubFingerprintLabel->setText(
			QString("✓ 已加载基础公钥 P0（来源：%1） | 基础地址 A0：%2 | 公钥指纹：%3")
				.arg(m_controller->publicKeySourcePath(), m_controller->baseAddress(), fp));
		m_topPubKeyBadge->setText(QString("公钥 P0：已加载 (%1...)").arg(m_controller->publicKeyHex().left(10)));
		m_topPubKeyBadge->setStyleSheet("background:#ECFDF5; color:#065F46; border-radius:12px; padding:5px 12px; font-weight:600;");
	} else {
		m_secPubSearchValue->setText("待配置基础公钥 P0（请点击上方“阶段 1：离线生成”或加载 base_pub.json）");
		m_secPubFingerprintLabel->setStyleSheet("font-weight:600; color:#92400E;");
		m_secPubFingerprintLabel->setText("当前尚未加载基础公钥 P0。请先生成离线基础密钥对，或加载已有 base_pub.json。");
		m_topPubKeyBadge->setText("公钥 P0：未加载");
		m_topPubKeyBadge->setStyleSheet("background:#FEF3C7; color:#92400E; border-radius:12px; padding:5px 12px; font-weight:600;");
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

void MainWindow::onStartClicked() {
	if (!m_controller->hasPublicKey()) {
		const auto choice = QMessageBox::question(
			this,
			"需要基础公钥 P0",
			"安全公私钥分离模式需要先配置基础公钥 P0（基础私钥 k0 仅保存在离线本地，不进入 GPU）。\n\n是否现在打开“离线生成基础密钥对”向导？",
			QMessageBox::Yes | QMessageBox::No,
			QMessageBox::Yes);
		if (choice == QMessageBox::Yes) {
			onOpenKeygenDialog();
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
	m_kpiHits->setText("0");
	statusBar()->showMessage("已清空搜索结果表格。");
}

void MainWindow::onSaveConfigClicked() {
	const QString path = QFileDialog::getSaveFileName(
		this, "保存搜索配置（仅含公开规则与参数，不含私钥）",
		QDir(QDir::currentPath()).filePath("tron_search_profile.json"),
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
		this, "加载搜索配置", QDir::currentPath(), "JSON 配置文件 (*.json);;所有文件 (*)");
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
		m_ruleLiveValidationLabel->setStyleSheet(isWarn ? "color:#B45309; font-weight:600;" : "color:#065F46; font-weight:600;");
		m_ruleLiveValidationLabel->setText((isWarn ? "⚠ " : "✓ ") + msg);
	} else {
		m_ruleLiveValidationLabel->setStyleSheet("color:#B91C1C; font-weight:600;");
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
	QMessageBox::information(this, "导入完成", QString("成功从文件导入 %1 条有效规则。").arg(added));
}

void MainWindow::onRuleTableItemChanged(QTableWidgetItem *item) {
	if (m_updatingRulesTable || !item || item->column() != 0) return;
	const int row = item->row();
	if (row >= 0 && row < m_rules.size()) {
		m_rules[row].enabled = (item->checkState() == Qt::Checked);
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
		QDir(QDir::currentPath()).filePath("tron_hits_public.jsonl"),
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
	const auto rows = m_resultsTable->selectionModel()->selectedRows();
	if (!rows.isEmpty()) {
		for (const auto &idx : rows) {
			if (idx.row() >= 0 && idx.row() < m_hits.size()) selected.push_back(m_hits[idx.row()]);
		}
	} else {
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
		this, "选择基础公钥文件 (base_pub.json)", QDir::currentPath(), "JSON/文本文件 (*.json *.txt *.hex);;所有文件 (*)");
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
	m_dashCpuValue->setText(ov.cpuSummary);
	m_dashOpenclValue->setText(ov.openclStatusText);

	if (ov.gpuCount > 0) {
		uint64_t totalMemMiB = 0;
		for (const auto &d : ov.devices) {
			if (d.deviceType == "GPU") totalMemMiB += d.globalMemMiB;
		}
		m_dashGpuValue->setText(QString("检测到 %1 张物理 OpenCL GPU（总显存 %2 MiB）").arg(ov.gpuCount).arg(totalMemMiB));
		m_dashOpenclWarnBanner->setVisible(false);
		m_devWarningBanner->setVisible(false);
	} else {
		m_dashGpuValue->setText("未检测到可用物理 OpenCL GPU（绝不伪装 GPU 正常工作）");
		const QString warnText = "⚠ 未检测到可用的 OpenCL GPU 设备：" + ov.openclDiagnostic;
		m_dashOpenclWarnBanner->setText(warnText);
		m_dashOpenclWarnBanner->setVisible(true);
		m_devWarningBanner->setText(warnText);
		m_devWarningBanner->setVisible(true);
	}

	// Populate Devices Page table & Dashboard Device overview table
	m_updatingDevicesTable = true;
	m_devicesTable->setRowCount(ov.devices.size());
	m_dashDeviceTable->setRowCount(ov.devices.size());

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

		m_dashDeviceTable->setItem(i, 0, new QTableWidgetItem(QString("#%1").arg(d.index)));
		m_dashDeviceTable->setItem(i, 1, new QTableWidgetItem(d.deviceType));
		m_dashDeviceTable->setItem(i, 2, new QTableWidgetItem(d.name));
		m_dashDeviceTable->setItem(i, 3, new QTableWidgetItem(d.runState));
		m_dashDeviceTable->setItem(i, 4, new QTableWidgetItem("0.000 H/s"));
	}
	m_updatingDevicesTable = false;
	updateSecurityIndicators();
}

void MainWindow::onPublicKeyChanged(bool, const QString &, const QString &, const QString &) {
	updateSecurityIndicators();
}

void MainWindow::onStateChanged(const QString &stateText, bool running, bool paused) {
	m_topStateBadge->setText("状态：" + stateText);
	m_dashStatusValue->setText(stateText);
	if (stateText == "运行中") {
		m_topStateBadge->setStyleSheet("background:#DBEAFE; color:#1E40AF; border-radius:12px; padding:5px 12px; font-weight:700;");
	} else if (stateText == "已暂停") {
		m_topStateBadge->setStyleSheet("background:#FEF3C7; color:#92400E; border-radius:12px; padding:5px 12px; font-weight:700;");
	} else if (stateText == "异常") {
		m_topStateBadge->setStyleSheet("background:#FEE2E2; color:#991B1B; border-radius:12px; padding:5px 12px; font-weight:700;");
	} else {
		m_topStateBadge->setStyleSheet("background:#F1F5F9; color:#334155; border-radius:12px; padding:5px 12px; font-weight:700;");
	}
	updateControlButtonsState(running, paused);
}

void MainWindow::onTelemetryUpdated(const GuiTelemetrySnapshot &snap) {
	m_kpiSpeed->setText(SearchController::formatSpeed(snap.totalSpeed));
	m_kpiTotalHashes->setText(QString::number(snap.totalHashes));
	m_kpiElapsed->setText(SearchController::formatDuration(snap.activeElapsedSeconds));
	m_kpiHits->setText(QString::number(m_hits.size()));

	if (!snap.activeBackend.isEmpty()) {
		m_dashStatusValue->setText(QString("%1 — %2").arg(snap.engineState, snap.activeBackend));
	}

	// Update per-device speed and state in both tables
	for (const auto &du : snap.deviceUpdates) {
		const QString speedStr = SearchController::formatSpeed(du.currentSpeed);
		for (int r = 0; r < m_devicesTable->rowCount(); ++r) {
			auto *idxItem = m_devicesTable->item(r, 1);
			if (idxItem && idxItem->text().toInt() == du.index) {
				if (auto *st = m_devicesTable->item(r, 8)) {
					st->setText(QString("%1 | %2").arg(du.runState, speedStr));
				}
				if (r < m_dashDeviceTable->rowCount()) {
					if (auto *dst = m_dashDeviceTable->item(r, 3)) dst->setText(du.runState);
					if (auto *dsp = m_dashDeviceTable->item(r, 4)) dsp->setText(speedStr);
				}
				break;
			}
		}
	}
	updateSecurityIndicators();
}

void MainWindow::onHitVerified(const GuiHitItem &hit) {
	m_hits.push_back(hit);
	const int row = m_resultsTable->rowCount();
	m_resultsTable->insertRow(row);

	m_resultsTable->setItem(row, 0, new QTableWidgetItem(QString::number(hit.sequence)));
	auto *addrItem = new QTableWidgetItem(hit.address);
	addrItem->setFont(QFont("Consolas", 10, QFont::Bold));
	m_resultsTable->setItem(row, 1, addrItem);
	m_resultsTable->setItem(row, 2, new QTableWidgetItem(hit.ruleDesc));
	m_resultsTable->setItem(row, 3, new QTableWidgetItem(hit.hitTimestamp));

	auto *verItem = new QTableWidgetItem(hit.cpuVerified ? "CPU独立复核: PASS" : "未验证");
	verItem->setForeground(hit.cpuVerified ? QColor("#065F46") : QColor("#B91C1C"));
	m_resultsTable->setItem(row, 4, verItem);

	auto *privItem = new QTableWidgetItem("已隐藏（需离线授权导出）");
	privItem->setForeground(QColor("#64748B"));
	m_resultsTable->setItem(row, 5, privItem);

	m_kpiHits->setText(QString::number(m_hits.size()));
	updateSecurityIndicators();
	statusBar()->showMessage(QString("命中并复核通过 #%1：%2").arg(hit.sequence).arg(hit.address));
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
