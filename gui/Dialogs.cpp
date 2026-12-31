#include "Dialogs.hpp"

#include "CryptoSecure.hpp"
#include "TronAddress.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QTextEdit>
#include <QVBoxLayout>

HitDetailDialog::HitDetailDialog(const GuiHitItem &hit, QWidget *parent) : QDialog(parent) {
	setWindowTitle("命中结果与独立验证详情");
	setMinimumWidth(640);

	auto *mainLay = new QVBoxLayout(this);
	mainLay->setSpacing(12);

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
		? "background:#ECFDF5; color:#065F46; border:1px solid #A7F3D0; border-radius:6px; padding:10px; font-weight:600;"
		: "background:#FEF2F2; color:#991B1B; border:1px solid #FECACA; border-radius:6px; padding:10px; font-weight:600;");
	mainLay->addWidget(banner);

	auto *form = new QFormLayout();
	form->setSpacing(8);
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
	addReadOnlyField("私钥状态：", "已隐藏（安全公私钥分离模式，基础私钥未进入 GPU，请使用离线还原导出）");
	mainLay->addLayout(form);

	auto *btnRow = new QHBoxLayout();
	auto *copyAddrBtn = new QPushButton("复制 TRON 地址");
	auto *copyOffBtn = new QPushButton("复制偏移量 s");
	auto *closeBtn = new QPushButton("关闭");
	closeBtn->setDefault(true);

	connect(copyAddrBtn, &QPushButton::clicked, this, [hit]() {
		QApplication::clipboard()->setText(hit.address);
	});
	connect(copyOffBtn, &QPushButton::clicked, this, [hit]() {
		QApplication::clipboard()->setText(hit.offsetHex);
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
	setWindowTitle("阶段 1：离线生成基础密钥对 (k0 / P0)");
	setMinimumWidth(620);

	auto *lay = new QVBoxLayout(this);
	lay->setSpacing(12);

	auto *warn = new QLabel(
		"安全说明：\n"
		"1. 本操作使用操作系统级密码学安全随机源（Windows BCryptGenRandom / Linux getrandom / macOS SecRandomCopyBytes）与群阶拒绝采样生成基础密钥对。\n"
		"2. 基础私钥文件（base_key.json）采用独占方式创建（禁止覆盖已有文件、设置严格访问权限），写入后立即从程序内存中清零，绝不传入 GPU。\n"
		"3. 后续 GPU/CPU 搜索仅使用公开的基础公钥文件（base_pub.json）。");
	warn->setWordWrap(true);
	warn->setStyleSheet("background:#EFF6FF; color:#1E40AF; border:1px solid #BFDBFE; border-radius:6px; padding:10px;");
	lay->addWidget(warn);

	auto *form = new QFormLayout();
	const QString baseDir = QDir::currentPath();

	m_keyOutEdit = new QLineEdit(QDir(baseDir).filePath("base_key.json"));
	auto *keyBrowse = new QPushButton("选择路径...");
	auto *keyRow = new QHBoxLayout();
	keyRow->addWidget(m_keyOutEdit);
	keyRow->addWidget(keyBrowse);
	form->addRow("基础私钥保存路径 (严格离线)：", keyRow);

	m_pubOutEdit = new QLineEdit(QDir(baseDir).filePath("base_pub.json"));
	auto *pubBrowse = new QPushButton("选择路径...");
	auto *pubRow = new QHBoxLayout();
	pubRow->addWidget(m_pubOutEdit);
	pubRow->addWidget(pubBrowse);
	form->addRow("基础公钥保存路径 (用于搜索)：", pubRow);
	lay->addLayout(form);

	m_statusLabel = new QLabel("提示：请将 base_key.json 存放在可信离线位置，切勿上传或覆盖。");
	m_statusLabel->setWordWrap(true);
	m_statusLabel->setStyleSheet("color:#475569;");
	lay->addWidget(m_statusLabel);

	auto *btns = new QHBoxLayout();
	auto *genBtn = new QPushButton("安全生成基础密钥对并加载公钥");
	genBtn->setObjectName("primaryButton");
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
		m_statusLabel->setStyleSheet("color:#B91C1C; font-weight:600;");
		m_statusLabel->setText("生成失败：" + err);
		QMessageBox::warning(this, "生成基础密钥失败", err);
		return;
	}

	QMessageBox::information(
		this,
		"基础密钥对生成成功",
		QString("已成功生成基础密钥对并自动加载公开公钥 P0！\n\n"
		        "基础地址 (A0)：%1\n"
		        "基础公钥文件：%2\n"
		        "基础私钥文件：%3\n\n"
		        "注意：基础私钥已从界面内存中清零，请离线妥善保管基础私钥文件。")
			.arg(m_controller->baseAddress(), m_pubOutEdit->text().trimmed(), m_keyOutEdit->text().trimmed()));
	accept();
}

OfflineRecoverDialog::OfflineRecoverDialog(SearchController *controller, const QVector<GuiHitItem> &hits, QWidget *parent)
	: QDialog(parent), m_controller(controller), m_hits(hits) {
	setWindowTitle("阶段 3：本地离线还原与授权导出最终私钥");
	setMinimumWidth(650);

	auto *lay = new QVBoxLayout(this);
	lay->setSpacing(12);

	auto *warn = new QLabel(
		QString("高安全警示（待还原记录数：%1 条）：\n"
		        "• 请仅在断网、可信的本地环境中执行私钥还原与导出！\n"
		        "• 本操作将在本地离线计算 k = (k0 + s) mod n，并强制执行双路径验证（k×G == P0 + s×G 且 TRON 地址完全一致）。\n"
		        "• 任何一条记录验证失败都会立即中止并拒绝导出；最终私钥以独占限权方式写入新文件（禁止覆盖），不在界面或日志打印明文。")
			.arg(m_hits.size()));
	warn->setWordWrap(true);
	warn->setStyleSheet("background:#FEF2F2; color:#991B1B; border:1px solid #FECACA; border-radius:6px; padding:10px; font-weight:500;");
	lay->addWidget(warn);

	auto *form = new QFormLayout();
	m_keyFileEdit = new QLineEdit();
	m_keyFileEdit->setPlaceholderText("选择阶段 1 生成的离线基础私钥文件（例如 base_key.json）");
	auto *browseKeyBtn = new QPushButton("选择私钥文件...");
	auto *keyRow = new QHBoxLayout();
	keyRow->addWidget(m_keyFileEdit);
	keyRow->addWidget(browseKeyBtn);
	form->addRow("方式 A：离线基础私钥文件：", keyRow);

	m_manualKeyEdit = new QLineEdit();
	m_manualKeyEdit->setEchoMode(QLineEdit::Password);
	m_manualKeyEdit->setPlaceholderText("（可选）若不使用文件，可在此粘贴 64 位十六进制基础私钥，操作后立即清零");
	form->addRow("方式 B：临时密文输入私钥：", m_manualKeyEdit);

	m_exportFileEdit = new QLineEdit(QDir(QDir::currentPath()).filePath("final_keys_recovered.json"));
	auto *browseExpBtn = new QPushButton("选择新文件...");
	auto *expRow = new QHBoxLayout();
	expRow->addWidget(m_exportFileEdit);
	expRow->addWidget(browseExpBtn);
	form->addRow("最终私钥安全导出路径：", expRow);
	lay->addLayout(form);

	m_confirmAuthCheck = new QCheckBox("我确认当前处于可信离线环境，已了解私钥保管与 TRON 多签要求，明确授权执行还原与独占文件导出");
	m_confirmAuthCheck->setStyleSheet("font-weight:600; color:#1E293B;");
	lay->addWidget(m_confirmAuthCheck);

	m_statusLabel = new QLabel("待授权：请提供基础私钥、设置新的导出路径并勾选确认。");
	m_statusLabel->setWordWrap(true);
	m_statusLabel->setStyleSheet("color:#475569;");
	lay->addWidget(m_statusLabel);

	auto *btns = new QHBoxLayout();
	auto *exportBtn = new QPushButton("验证并安全导出最终私钥");
	exportBtn->setObjectName("dangerButton");
	auto *cancelBtn = new QPushButton("取消");
	btns->addStretch();
	btns->addWidget(cancelBtn);
	btns->addWidget(exportBtn);
	lay->addLayout(btns);

	connect(browseKeyBtn, &QPushButton::clicked, this, &OfflineRecoverDialog::onBrowseKeyFile);
	connect(browseExpBtn, &QPushButton::clicked, this, &OfflineRecoverDialog::onBrowseExportFile);
	connect(exportBtn, &QPushButton::clicked, this, &OfflineRecoverDialog::onRecoverAndExport);
	connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

OfflineRecoverDialog::~OfflineRecoverDialog() {
	if (m_manualKeyEdit) {
		m_manualKeyEdit->clear();
	}
}

void OfflineRecoverDialog::onBrowseKeyFile() {
	const QString path = QFileDialog::getOpenFileName(
		this, "选择离线基础私钥文件 (base_key.json)", QDir::currentPath(), "JSON/文本文件 (*.json *.txt *.hex);;所有文件 (*)");
	if (!path.isEmpty()) m_keyFileEdit->setText(path);
}

void OfflineRecoverDialog::onBrowseExportFile() {
	const QString path = QFileDialog::getSaveFileName(
		this, "选择最终私钥导出路径（须为不存在的新文件）", m_exportFileEdit->text(), "JSON 文件 (*.json);;所有文件 (*)");
	if (!path.isEmpty()) m_exportFileEdit->setText(path);
}

void OfflineRecoverDialog::onRecoverAndExport() {
	if (!m_confirmAuthCheck->isChecked()) {
		QMessageBox::warning(this, "需要明确授权", "请先勾选离线安全确认框后再导出私钥。");
		return;
	}

	QByteArray inlineUtf8 = m_manualKeyEdit->text().trimmed().toUtf8();
	m_manualKeyEdit->clear();

	QString summary;
	QString err;
	const bool ok = m_controller->recoverAndExportKeys(
		m_keyFileEdit->text().trimmed(),
		inlineUtf8,
		m_hits,
		m_exportFileEdit->text().trimmed(),
		summary,
		err);

	if (!inlineUtf8.isEmpty()) {
		tron::secureZero(inlineUtf8.data(), static_cast<size_t>(inlineUtf8.size()));
		inlineUtf8.clear();
	}

	if (!ok) {
		m_statusLabel->setStyleSheet("color:#B91C1C; font-weight:600;");
		m_statusLabel->setText("还原失败：" + err);
		QMessageBox::critical(this, "离线还原与导出失败", err);
		return;
	}

	QMessageBox::information(this, "离线还原与安全导出成功", summary);
	accept();
}
