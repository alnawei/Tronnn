#ifndef HPP_GUI_DIALOGS
#define HPP_GUI_DIALOGS

#include "SearchController.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVector>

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

// Stage 3: Offline recovery & explicitly authorized exclusive private key export dialog.
class OfflineRecoverDialog : public QDialog {
	Q_OBJECT
public:
	OfflineRecoverDialog(SearchController *controller, const QVector<GuiHitItem> &hits, QWidget *parent = nullptr);
	~OfflineRecoverDialog() override;

private slots:
	void onBrowseKeyFile();
	void onBrowseExportFile();
	void onRecoverAndExport();

private:
	SearchController *m_controller = nullptr;
	QVector<GuiHitItem> m_hits;
	QLineEdit *m_keyFileEdit = nullptr;
	QLineEdit *m_manualKeyEdit = nullptr;
	QLineEdit *m_exportFileEdit = nullptr;
	QCheckBox *m_confirmAuthCheck = nullptr;
	QLabel *m_statusLabel = nullptr;
};

#endif /* HPP_GUI_DIALOGS */
