#pragma once

#include "core/WallpaperManager.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>

namespace wayloom {

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(WallpaperManager *manager, QWidget *parent = nullptr);

Q_SIGNALS:
    void customFoldersChanged();
    void languageChanged();

private Q_SLOTS:
    void onAddFolder();
    void onRemoveFolder();
    void onAutoTuneClicked();
    void refreshLogs();
    void refreshHotkeysList();

private:
    WallpaperManager *m_manager = nullptr;

    // Performance & GPU
    QComboBox *m_qualityCombo = nullptr;
    QComboBox *m_sceneQualityCombo = nullptr;
    QComboBox *m_gpuCombo = nullptr;
    QComboBox *m_batteryActionCombo = nullptr;
    QComboBox *m_fullscreenActionCombo = nullptr;
    QCheckBox *m_muteOtherAudioCheck = nullptr;
    QLabel *m_hwSummaryLabel = nullptr;

    // General
    QComboBox *m_languageCombo = nullptr;
    QCheckBox *m_autostartCheck = nullptr;
    QCheckBox *m_trayCheck = nullptr;
    QListWidget *m_folderList = nullptr;

    // Proton & Engine
    QComboBox *m_protonCombo = nullptr;
    QCheckBox *m_headlessGamescopeCheck = nullptr;

    // Logs
    QComboBox *m_logSourceCombo = nullptr;
    QPlainTextEdit *m_logView = nullptr;

    // Hotkeys
    QListWidget *m_hotkeysList = nullptr;
    QPushButton *m_editHotkeyBtn = nullptr;
    QPushButton *m_removeHotkeyBtn = nullptr;
};

} // namespace wayloom
