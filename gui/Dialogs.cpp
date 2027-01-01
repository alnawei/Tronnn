#include "Dialogs.hpp"

#include "CryptoSecure.hpp"
#include "TronAddress.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace {

// Copies a recovered 64-hex private key to clipboard and schedules a 30s auto-clear.
// Stores ONLY the SHA-256 digest of the copied text in the timer lambda (NEVER keeps plaintext key in timer memory!).
void copySecretWithAutoClear(const std::string &secretHex, QLabel *statusLabel) {
	const QString qSecret = QString::fromStdString(secretHex);
	const auto expectedDigest = tron::sha256(
		reinterpret_cast<const uint8_t *>(secretHex.data()),
		secretHex.size());

	QApplication::clipboard()->setText(qSecret);
	if (statusLabel) {
		statusLabel->setStyleSheet("color:#008932; font-weight:600;");
		statusLabel->setText("✓ 已复制 64 位纯净私钥（可直接粘贴至波场钱包导入，无需 0x 前缀）。安全提示：30 秒后将自动清空剪贴板。");
	}

	QTimer::singleShot(30000, qApp, [expectedDigest]() {
		if (!qApp) return;
		const QByteArray curUtf8 = QApplication::clipboard()->text().toUtf8();
		if (curUtf8.isEmpty()) return;
		const auto curDigest = tron::sha256(
			reinterpret_cast<const uint8_t *>(curUtf8.constData()),
			static_cast<size_t>(curUtf8.size()));
		if (curDigest == expectedDigest) {
			QApplication::clipboard()->clear();
		}
	});
}

void openLocalFolder(const QString &fileOrDirPath) {
	QFileInfo fi(fileOrDirPath);
	const QString dirPath = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
	if (!dirPath.isEmpty()) {
		QDesktopServices::openUrl(QUrl::fromLocalFile(dirPath));
	}
}

} // namespace

HitDetailDialog::HitDetailDialog(const GuiHitItem &hit, QWidget *parent) : QDialog(parent) {
	setWindowTitle("命中结果与独立验证详情");
	setMinimumWidth(660);

	auto *mainLay = new QVBoxLayout(this);
	mainLay->setContentsMargins(20, 18, 20, 18);
	mainLay->setSpacing(14);

	const auto check = tron::validateTronAddress(hit.address.toStdString());
	const QString checkSummary = (check.formatValid && check.checksumValid)
		? "格式与 Base58Check 双 SHA-256 校验和：PASS"
		: ("校验异常：" + QString::fromStdString(check.error));

	auto *banner = new QLabel(
		hit.cpuVerified
			? "✓ 该条命中已通过主机 CPU 独立椭圆曲线派生 + Keccak-256 + 双 SHA-256 + Base58Check 全链路复核。"
			: "⚠ 该条记录未标记 CPU 复核通过，请勿用于资产接收！");
	banner->setWordWrap(true);
	banner->setStyleSheet(hit.cpuVerified
		? "background:#ECFDF3; color:#008932; border:1px solid #BBF7D0; border-radius:10px; padding:12px 14px; font-weight:600;"
		: "background:#FEF2F2; color:#C62820; border:1px solid #FECACA; border-radius:10px; padding:12px 14px; font-weight:600;");
	mainLay->addWidget(banner);

	auto *formCard = new QFrame();
	formCard->setObjectName("card");
	auto *form = new QFormLayout(formCard);
	form->setContentsMargins(16, 14, 16, 14);
	form->setSpacing(10);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

	auto addReadOnlyField = [&](const QString &label, const QString &val) {
		auto *ed = new QLineEdit(val);
		ed->setReadOnly(true);
		ed->setCursorPosition(0);
		form->addRow(label, ed);
	};

	addReadOnlyField("命中序号：", QString("#%1").arg(hit.sequence));
	addReadOnlyField("TRON 地址：", hit.address);
	addReadOnlyField("Base58Check 校验：", checkSummary);
	addReadOnlyField("匹配规则：", hit.ruleDesc);
	addReadOnlyField("命中时间：", hit.hitTimestamp.isEmpty() ? "-" : hit.hitTimestamp);
	addReadOnlyField("计算设备：", hit.deviceLabel);
	addReadOnlyField("Keccak-256 后 20 字节：", hit.hash20Hex);
	addReadOnlyField("公开偏移量 s (64-hex)：", hit.offsetHex);
	addReadOnlyField("基础公钥 P0 (未压缩)：", hit.basePublicKeyHex);
	addReadOnlyField("私钥状态：", "默认隐藏（公私钥分离模式，基础私钥未进入 GPU，请点「获取私钥」离线还原）");
	mainLay->addWidget(formCard);

	auto *btnRow = new QHBoxLayout();
	auto *copyAddrBtn = new QPushButton("复制 TRON 地址");
	auto *copyOffBtn = new QPushButton("复制偏移量 s");
	auto *closeBtn = new QPushButton("完成");
	closeBtn->setObjectName("primaryButton");
	closeBtn->setDefault(true);

	connect(copyAddrBtn, &QPushButton::clicked, this, [hit, copyAddrBtn]() {
		QApplication::clipboard()->setText(hit.address);
		copyAddrBtn->setText("✓ 已复制地址");
	});
	connect(copyOffBtn, &QPushButton::clicked, this, [hit, copyOffBtn]() {
		QApplication::clipboard()->setText(hit.offsetHex);
		copyOffBtn->setText("✓ 已复制偏移量");
	});
	connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

	btnRow->addWidget(copyAddrBtn);
	btnRow->addWidget(copyOffBtn);
	btnRow->addStretch();
	btnRow->addWidget(closeBtn);
	mainLay->addLayout(btnRow);
}

KeygenDialog::KeygenDialog(SearchController *controller, QWidget *parent)
	: QDialog(parent), m_controller(controller) {
	setWindowTitle("准备基础密钥对（阶段 1 · 离线安全生成）");
	setMinimumWidth(650);

	auto *lay = new QVBoxLayout(this);
	lay->setContentsMargins(20, 18, 20, 18);
	lay->setSpacing(14);

	auto *warn = new QLabel(
		"安全机制说明：\n"
		"• 使用操作系统级密码学安全随机源（Windows BCryptGenRandom / Linux getrandom / macOS SecRandomCopyBytes）与群阶拒绝采样。\n"
		"• 基础私钥文件（base_key_*.json）独占写入本地安全目录后立即从内存中清零，绝不传入 GPU；搜索仅使用公开的基础公钥（P0）。");
	warn->setWordWrap(true);
	warn->setStyleSheet("background:#EFF6FF; color:#0062CE; border:1px solid #BFDBFE; border-radius:10px; padding:12px 14px;");
	lay->addWidget(warn);

	auto *formCard = new QFrame();
	formCard->setObjectName("card");
	auto *form = new QFormLayout(formCard);
	form->setContentsMargins(16, 14, 16, 14);
	form->setSpacing(10);

	const QString baseDir = SearchController::defaultKeyWorkspaceDir();
	m_keyOutEdit = new QLineEdit(SearchController::makeUniqueJsonFilePath(baseDir, "base_key"));
	auto *keyBrowse = new QPushButton("更改路径...");
	auto *keyRow = new QHBoxLayout();
	keyRow->addWidget(m_keyOutEdit);
	keyRow->addWidget(keyBrowse);
	form->addRow("基础私钥保存位置（请妥善保管）：", keyRow);

	m_pubOutEdit = new QLineEdit(SearchController::makeUniqueJsonFilePath(baseDir, "base_pub"));
	auto *pubBrowse = new QPushButton("更改路径...");
	auto *pubRow = new QHBoxLayout();
	pubRow->addWidget(m_pubOutEdit);
	pubRow->addWidget(pubBrowse);
	form->addRow("基础公钥保存位置（用于搜索）：", pubRow);
	lay->addWidget(formCard);

	m_statusLabel = new QLabel("已自动分配带时间戳的唯一文件名与可写目录，直接点击下方按钮即可完成生成并自动加载。");
	m_statusLabel->setWordWrap(true);
	m_statusLabel->setStyleSheet("color:rgba(60, 60, 67, 0.73);");
	lay->addWidget(m_statusLabel);

	auto *btns = new QHBoxLayout();
	auto *genBtn = new QPushButton("生成基础密钥并自动加载");
	genBtn->setObjectName("primaryButton");
	genBtn->setDefault(true);
	auto *cancelBtn = new QPushButton("取消");
	btns->addStretch();
	btns->addWidget(cancelBtn);
	btns->addWidget(genBtn);
	lay->addLayout(btns);

	connect(keyBrowse, &QPushButton::clicked, this, &KeygenDialog::onBrowseKeyOut);
	connect(pubBrowse, &QPushButton::clicked, this, &KeygenDialog::onBrowsePubOut);
	connect(genBtn, &QPushButton::clicked, this, &KeygenDialog::onGenerateClicked);
	connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

void KeygenDialog::onBrowseKeyOut() {
	const QString path = QFileDialog::getSaveFileName(
		this, "选择基础私钥保存路径（新文件）", m_keyOutEdit->text(), "JSON 文件 (*.json);;所有文件 (*)");
	if (!path.isEmpty()) m_keyOutEdit->setText(path);
}

void KeygenDialog::onBrowsePubOut() {
	const QString path = QFileDialog::getSaveFileName(
		this, "选择基础公钥保存路径", m_pubOutEdit->text(), "JSON 文件 (*.json);;所有文件 (*)");
	if (!path.isEmpty()) m_pubOutEdit->setText(path);
}

void KeygenDialog::onGenerateClicked() {
	QString err;
	if (!m_controller->generateBaseKeypair(m_keyOutEdit->text().trimmed(), m_pubOutEdit->text().trimmed(), err)) {
		m_statusLabel->setStyleSheet("color:#DE332A; font-weight:600;");
		m_statusLabel->setText("生成失败：" + err);
		QMessageBox::warning(this, "生成基础密钥失败", err);
		return;
	}

	QMessageBox::information(
		this,
		"基础密钥已就绪",
		QString("已生成基础密钥对并自动加载公开公钥 P0，现在可以直接开始搜索！\n\n"
		        "基础私钥（离线妥善保管）：%1\n"
		        "基础公钥（仅公钥，用于搜索）：%2\n\n"
		        "提示：稍后获取最终私钥时，软件会自动回填上述基础私钥路径，无需手动查找。")
			.arg(m_keyOutEdit->text().trimmed(), m_pubOutEdit->text().trimmed()));
	accept();
}

OfflineRecoverDialog::OfflineRecoverDialog(SearchController *controller, const QVector<GuiHitItem> &hits, QWidget *parent)
	: QDialog(parent), m_controller(controller), m_hits(hits) {
	setWindowTitle("阶段 3：本地离线还原与获取最终私钥");
	setMinimumWidth(760);

	auto *lay = new QVBoxLayout(this);
	lay->setContentsMargins(20, 18, 20, 18);
	lay->setSpacing(14);

	auto *warn = new QLabel(
		QString("安全提示（待还原 %1 条命中记录）：\n"
		        "• 请在断网、可信的本地环境操作。系统将离线计算 k = (k0 + s) mod n 并执行双路径校验（k×G == P0 + s×G 且 TRON 地址一致）。\n"
		        "• 还原后可直接一键复制 64 位纯私钥导入钱包（剪贴板 30 秒后自动清空），也可独占导出为 JSON 文件；关闭窗口即刻清零内存。")
			.arg(m_hits.size()));
	warn->setWordWrap(true);
	warn->setStyleSheet("background:#FEF2F2; color:#B42318; border:1px solid #FECACA; border-radius:10px; padding:12px 14px; font-weight:500;");
	lay->addWidget(warn);

	auto *formCard = new QFrame();
	formCard->setObjectName("card");
	auto *form = new QFormLayout(formCard);
	form->setContentsMargins(16, 14, 16, 14);
	form->setSpacing(10);

	// Auto-prefill last generated base_key file path from current session (path ONLY, NEVER key bytes)
	QString prefillKeyPath;
	if (m_controller && !m_controller->lastGeneratedKeyPath().isEmpty() && QFile::exists(m_controller->lastGeneratedKeyPath())) {
		prefillKeyPath = m_controller->lastGeneratedKeyPath();
	}

	m_keyFileEdit = new QLineEdit(prefillKeyPath);
	m_keyFileEdit->setPlaceholderText("选择阶段 1 生成的基础私钥文件（base_key_*.json，不是空文件）");
	auto *browseKeyBtn = new QPushButton("选择文件...");
	auto *keyRow = new QHBoxLayout();
	keyRow->addWidget(m_keyFileEdit);
	keyRow->addWidget(browseKeyBtn);
	form->addRow("基础私钥文件（输入）：", keyRow);

	m_manualKeyEdit = new QLineEdit();
	m_manualKeyEdit->setEchoMode(QLineEdit::Password);
	m_manualKeyEdit->setPlaceholderText("（可选）若不使用文件，可在此粘贴 64 位基础私钥，操作后立即清零");
	form->addRow("或密文粘贴基础私钥：", m_manualKeyEdit);

	const QString defaultExportDir = prefillKeyPath.isEmpty()
		? SearchController::defaultKeyWorkspaceDir()
		: QFileInfo(prefillKeyPath).absolutePath();
	m_exportFileEdit = new QLineEdit(SearchController::makeUniqueJsonFilePath(defaultExportDir, "final_keys"));
	auto *browseExpBtn = new QPushButton("更改路径...");
	auto *expRow = new QHBoxLayout();
	expRow->addWidget(m_exportFileEdit);
	expRow->addWidget(browseExpBtn);
	form->addRow("导出 JSON 路径（可选输出）：", expRow);
	lay->addWidget(formCard);

	m_confirmAuthCheck = new QCheckBox("我确认当前处于可信离线环境，已了解私钥保管与 TRON 多签要求，授权离线还原最终私钥");
	m_confirmAuthCheck->setStyleSheet("font-weight:600; color:#1D1D1F;");
	lay->addWidget(m_confirmAuthCheck);

	m_statusLabel = new QLabel(
		prefillKeyPath.isEmpty()
			? "请选择阶段 1 生成的 base_key.json 文件，勾选上方确认后即可一键获取或导出私钥。"
			: "✓ 已自动关联本次会话生成的离线基础私钥文件，勾选上方确认后点击按钮即可获取私钥。");
	m_statusLabel->setWordWrap(true);
	m_statusLabel->setStyleSheet(prefillKeyPath.isEmpty() ? "color:rgba(60, 60, 67, 0.73);" : "color:#008932; font-weight:600;");
	lay->addWidget(m_statusLabel);

	auto *actionRow = new QHBoxLayout();
	actionRow->setSpacing(10);
	auto *revealBtn = new QPushButton("验证并获取私钥（可一键复制）");
	revealBtn->setObjectName("primaryButton");
	revealBtn->setDefault(true);
	auto *exportDirectBtn = new QPushButton("直接验证并导出 JSON");
	auto *closeBtn = new QPushButton("关闭");
	actionRow->addWidget(revealBtn);
	actionRow->addWidget(exportDirectBtn);
	actionRow->addStretch();
	actionRow->addWidget(closeBtn);
	lay->addLayout(actionRow);

	// Protected recovered-key reveal & one-click copy area (hidden until explicitly verified)
	m_recoveredPanel = new QFrame();
	m_recoveredPanel->setObjectName("card");
	m_recoveredPanel->setVisible(false);
	auto *recLay = new QVBoxLayout(m_recoveredPanel);
	recLay->setContentsMargins(16, 14, 16, 14);
	recLay->setSpacing(10);

	auto *recTitle = new QLabel("已通过双路径独立校验的最终私钥（默认脱敏，点击「复制私钥」可直接导入波场钱包）");
	recTitle->setStyleSheet("font-weight:700; color:#008932;");
	recLay->addWidget(recTitle);

	m_recoveredTable = new QTableWidget(0, 3);
	m_recoveredTable->setHorizontalHeaderLabels({"TRON 地址", "最终私钥（64 位无 0x）", "操作"});
	m_recoveredTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_recoveredTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_recoveredTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
	m_recoveredTable->setColumnWidth(2, 190);
	m_recoveredTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_recoveredTable->setSelectionMode(QAbstractItemView::NoSelection);
	m_recoveredTable->verticalHeader()->setVisible(false);
	m_recoveredTable->setMinimumHeight(140);
	m_recoveredTable->setMaximumHeight(240);
	recLay->addWidget(m_recoveredTable);

	auto *recFoot = new QHBoxLayout();
	m_btnExportNow = new QPushButton("保存到上方 JSON 文件");
	m_btnOpenFolder = new QPushButton("打开文件所在文件夹");
	m_btnOpenFolder->setVisible(false);
	recFoot->addWidget(m_btnExportNow);
	recFoot->addWidget(m_btnOpenFolder);
	recFoot->addStretch();
	recLay->addLayout(recFoot);

	lay->addWidget(m_recoveredPanel);

	connect(browseKeyBtn, &QPushButton::clicked, this, &OfflineRecoverDialog::onBrowseKeyFile);
	connect(browseExpBtn, &QPushButton::clicked, this, &OfflineRecoverDialog::onBrowseExportFile);
	connect(revealBtn, &QPushButton::clicked, this, &OfflineRecoverDialog::onRecoverAndReveal);
	connect(exportDirectBtn, &QPushButton::clicked, this, &OfflineRecoverDialog::onRecoverAndExport);
	connect(m_btnExportNow, &QPushButton::clicked, this, &OfflineRecoverDialog::onExportRecoveredNow);
	connect(m_btnOpenFolder, &QPushButton::clicked, this, &OfflineRecoverDialog::onOpenExportFolder);
	connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
}

OfflineRecoverDialog::~OfflineRecoverDialog() {
	wipeTransientSecrets();
}

void OfflineRecoverDialog::wipeTransientSecrets() {
	if (m_manualKeyEdit) {
		m_manualKeyEdit->clear();
	}
	if (m_recoveredTable) {
		m_recoveredTable->clearContents();
		m_recoveredTable->setRowCount(0);
	}
	for (auto &rec : m_recovered) {
		rec.privateKey.wipe();
	}
	m_recovered.clear();
	m_rowRevealed.clear();
}

void OfflineRecoverDialog::onBrowseKeyFile() {
	const QString startDir = m_keyFileEdit->text().isEmpty()
		? SearchController::defaultKeyWorkspaceDir()
		: QFileInfo(m_keyFileEdit->text()).absolutePath();
	const QString path = QFileDialog::getOpenFileName(
		this, "选择离线基础私钥文件 (base_key_*.json)", startDir, "JSON/文本文件 (*.json *.txt *.hex);;所有文件 (*)");
	if (!path.isEmpty()) m_keyFileEdit->setText(path);
}

void OfflineRecoverDialog::onBrowseExportFile() {
	const QString path = QFileDialog::getSaveFileName(
		this, "选择最终私钥导出路径（须为不存在的新文件）", m_exportFileEdit->text(), "JSON 文件 (*.json);;所有文件 (*)");
	if (!path.isEmpty()) m_exportFileEdit->setText(path);
}

bool OfflineRecoverDialog::ensureAuthorizedAndRecover() {
	if (!m_confirmAuthCheck->isChecked()) {
		QMessageBox::warning(this, "需要离线确认", "请先勾选上方离线安全确认框后再继续操作。");
		return false;
	}

	QByteArray inlineUtf8 = m_manualKeyEdit->text().trimmed().toUtf8();
	m_manualKeyEdit->clear();

	wipeTransientSecrets();
	QString err;
	const bool ok = m_controller->recoverKeysTransient(
		m_keyFileEdit->text().trimmed(),
		inlineUtf8,
		m_hits,
		m_recovered,
		err);

	if (!inlineUtf8.isEmpty()) {
		tron::secureZero(inlineUtf8.data(), static_cast<size_t>(inlineUtf8.size()));
		inlineUtf8.clear();
	}

	if (!ok) {
		m_statusLabel->setStyleSheet("color:#DE332A; font-weight:600;");
		m_statusLabel->setText("还原失败：" + err);
		QMessageBox::critical(this, "离线还原失败", err);
		return false;
	}

	return true;
}

void OfflineRecoverDialog::populateRecoveredTable() {
	m_rowRevealed.fill(false, static_cast<int>(m_recovered.size()));
	m_recoveredTable->setRowCount(static_cast<int>(m_recovered.size()));

	for (int i = 0; i < static_cast<int>(m_recovered.size()); ++i) {
		const auto &rec = m_recovered[static_cast<size_t>(i)];
		m_recoveredTable->setRowHeight(i, 42);

		auto *addrItem = new QTableWidgetItem(QString::fromStdString(rec.address));
		addrItem->setFont(QFont("Consolas", 10, QFont::DemiBold));
		m_recoveredTable->setItem(i, 0, addrItem);

		auto *keyItem = new QTableWidgetItem("••••••••••••••••••••••••••••••••（已隐藏，可点右侧复制或显示）");
		keyItem->setForeground(QColor("#6E6E73"));
		m_recoveredTable->setItem(i, 1, keyItem);

		auto *ops = new QWidget();
		auto *opsLay = new QHBoxLayout(ops);
		opsLay->setContentsMargins(6, 4, 6, 4);
		opsLay->setSpacing(6);

		auto *copyBtn = new QPushButton("复制私钥");
		copyBtn->setObjectName("primaryButton");
		copyBtn->setStyleSheet("padding:4px 10px; font-size:12px;");
		auto *toggleBtn = new QPushButton("显示");
		toggleBtn->setStyleSheet("padding:4px 10px; font-size:12px;");

		connect(copyBtn, &QPushButton::clicked, this, [this, i, copyBtn]() {
			if (i < 0 || static_cast<size_t>(i) >= m_recovered.size()) return;
			tron::ScopedSecretString hex(tron::bytesToHexLower(m_recovered[static_cast<size_t>(i)].privateKey.bytes.data(), 32));
			copySecretWithAutoClear(hex.str(), m_statusLabel);
			hex.wipe();
			copyBtn->setText("已复制 ✓");
		});

		connect(toggleBtn, &QPushButton::clicked, this, [this, i, toggleBtn]() {
			if (i < 0 || static_cast<size_t>(i) >= m_recovered.size()) return;
			m_rowRevealed[i] = !m_rowRevealed[i];
			auto *item = m_recoveredTable->item(i, 1);
			if (!item) return;
			if (m_rowRevealed[i]) {
				tron::ScopedSecretString hex(tron::bytesToHexLower(m_recovered[static_cast<size_t>(i)].privateKey.bytes.data(), 32));
				item->setText(QString::fromStdString(hex.str()));
				item->setFont(QFont("Consolas", 9));
				item->setForeground(QColor("#1D1D1F"));
				hex.wipe();
				toggleBtn->setText("隐藏");
			} else {
				item->setText("••••••••••••••••••••••••••••••••（已隐藏，可点右侧复制或显示）");
				item->setFont(QFont());
				item->setForeground(QColor("#6E6E73"));
				toggleBtn->setText("显示");
			}
		});

		opsLay->addWidget(copyBtn);
		opsLay->addWidget(toggleBtn);
		m_recoveredTable->setCellWidget(i, 2, ops);
	}

	m_recoveredPanel->setVisible(true);
	adjustSize();
}

void OfflineRecoverDialog::onRecoverAndReveal() {
	if (!ensureAuthorizedAndRecover()) return;
	populateRecoveredTable();
	m_statusLabel->setStyleSheet("color:#008932; font-weight:600;");
	m_statusLabel->setText(QString("✓ 已完成 %1 条记录的双路径离线校验！请直接点击下方「复制私钥」或点击「保存到 JSON 文件」。")
		.arg(m_recovered.size()));
}

void OfflineRecoverDialog::onRecoverAndExport() {
	if (!ensureAuthorizedAndRecover()) return;
	populateRecoveredTable();
	onExportRecoveredNow();
}

void OfflineRecoverDialog::onExportRecoveredNow() {
	if (m_recovered.empty()) return;
	QString exportPath = m_exportFileEdit->text().trimmed();
	if (exportPath.isEmpty()) {
		exportPath = SearchController::makeUniqueJsonFilePath(SearchController::defaultKeyWorkspaceDir(), "final_keys");
		m_exportFileEdit->setText(exportPath);
	} else if (QFile::exists(exportPath)) {
		// Automatically suggest a fresh non-colliding path if user clicks export a second time
		exportPath = SearchController::makeUniqueJsonFilePath(QFileInfo(exportPath).absolutePath(), "final_keys");
		m_exportFileEdit->setText(exportPath);
	}

	QString summary;
	QString err;
	if (!m_controller->exportRecoveredRecordsExclusive(exportPath, m_recovered, summary, err)) {
		m_statusLabel->setStyleSheet("color:#DE332A; font-weight:600;");
		m_statusLabel->setText("导出失败：" + err);
		QMessageBox::critical(this, "导出私钥失败", err);
		return;
	}

	m_lastExportedFile = exportPath;
	m_btnOpenFolder->setVisible(true);
	m_statusLabel->setStyleSheet("color:#008932; font-weight:600;");
	m_statusLabel->setText("✓ " + summary);
}

void OfflineRecoverDialog::onOpenExportFolder() {
	if (!m_lastExportedFile.isEmpty()) {
		openLocalFolder(m_lastExportedFile);
	}
}
