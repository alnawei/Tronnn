#ifndef HPP_GUI_DIALOGS
#define HPP_GUI_DIALOGS

#include "SearchController.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVector>

#include <vector>

// Displays full public verification details for a single verified hit (NEVER displays private keys).
class HitDetailDialog : public QDialog {
	Q_OBJECT
public:
	explicit HitDetailDialog(const GuiHitItem &hit, QWidget *parent = nullptr);
};

// Stage 1: Offline CSPRNG base keypair generation dialog.
// Saves k0 exclusively to disk (0600/ACL), wipes k0 from memory, and loads ONLY P0 into GUI.
class KeygenDialog : public QDialog {
	Q_OBJECT
public:
	explicit KeygenDialog(SearchController *controller, QWidget *parent = nullptr);

private slots:
	void onBrowseKeyOut();
	void onBrowsePubOut();
	void onGenerateClicked();

private:
	SearchController *m_controller = nullptr;
	QLineEdit *m_keyOutEdit = nullptr;
	QLineEdit *m_pubOutEdit = nullptr;
	QLabel *m_statusLabel = nullptr;
};

// Stage 3: Offline recovery & explicitly authorized private key reveal/copy/exclusive export dialog.
// Holds recovered SecretKey32 records ONLY while this dialog is open, wipes all sensitive memory on close,
// and auto-clears copied private keys from clipboard after 30 seconds (matched by SHA-256 hash only).
class OfflineRecoverDialog : public QDialog {
	Q_OBJECT
public:
	OfflineRecoverDialog(SearchController *controller, const QVector<GuiHitItem> &hits, QWidget *parent = nullptr);
	~OfflineRecoverDialog() override;

private slots:
	void onBrowseKeyFile();
	void onBrowseExportFile();
	void onRecoverAndReveal();
	void onRecoverAndExport();
	void onExportRecoveredNow();
	void onOpenExportFolder();

private:
	void populateRecoveredTable();
	void wipeTransientSecrets();
	bool ensureAuthorizedAndRecover();

	SearchController *m_controller = nullptr;
	QVector<GuiHitItem> m_hits;
	std::vector<tron::RecoveredKeyRecord> m_recovered;
	QVector<bool> m_rowRevealed;
	QString m_lastExportedFile;

	QLineEdit *m_keyFileEdit = nullptr;
	QLineEdit *m_manualKeyEdit = nullptr;
	QLineEdit *m_exportFileEdit = nullptr;
	QCheckBox *m_confirmAuthCheck = nullptr;
	QLabel *m_statusLabel = nullptr;

	QWidget *m_recoveredPanel = nullptr;
	QTableWidget *m_recoveredTable = nullptr;
	QPushButton *m_btnExportNow = nullptr;
	QPushButton *m_btnOpenFolder = nullptr;
};

#endif /* HPP_GUI_DIALOGS */
