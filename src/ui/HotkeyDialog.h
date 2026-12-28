#pragma once

#include "core/ConfigManager.h"
#include "core/WallpaperManager.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <functional>

namespace wayloom {

class HotkeyCaptureDialog : public QDialog {
    Q_OBJECT

public:
    explicit HotkeyCaptureDialog(WallpaperManager *manager,
                                 const HotkeyBinding &initialBinding,
                                 bool showScreenSelector = true,
                                 QWidget *parent = nullptr);
    ~HotkeyCaptureDialog() override;

    HotkeyBinding resultBinding() const;
    bool wasCleared() const { return m_cleared; }

    // Opens the capture modal and saves/removes the binding directly on manager.
    // Returns true if the user clicked Save or Clear.
    static bool editAndApply(WallpaperManager *manager,
                             const HotkeyBinding &initialBinding,
                             bool showScreenSelector = true,
                             QWidget *parent = nullptr);

private Q_SLOTS:
    void onKeyChanged(const QKeySequence &seq);

private:
    WallpaperManager *m_manager = nullptr;
    HotkeyBinding m_binding;
    QKeySequenceEdit *m_keyEdit = nullptr;
    QComboBox *m_screenCombo = nullptr;
    QLabel *m_warnLabel = nullptr;
    QCheckBox *m_confirmCommonCheck = nullptr;
    QPushButton *m_saveBtn = nullptr;
    QPushButton *m_clearBtn = nullptr;
    bool m_requiresCommonConfirm = false;
    bool m_cleared = false;
};

class PlaylistHotkeysDialog : public QDialog {
    Q_OBJECT

public:
    explicit PlaylistHotkeysDialog(WallpaperManager *manager,
                                   const QString &activeScreenName = {},
                                   QWidget *parent = nullptr);

private:
    void rebuildRows();
    QWidget *makeActionRow(const QString &title,
                           const QString &subtitle,
                           const HotkeyBinding &currentBinding,
                           const std::function<void()> &onEdit,
                           const std::function<void()> &onClear,
                           const std::function<void()> &onPlay = {},
                           const std::function<void()> &onDeletePlaylist = {});

    WallpaperManager *m_manager = nullptr;
    QString m_activeScreenName;
    QVBoxLayout *m_activeRowsLayout = nullptr;
    QVBoxLayout *m_savedRowsLayout = nullptr;
    QLabel *m_backendLabel = nullptr;
    QPushButton *m_saveCurrentBtn = nullptr;
};

} // namespace wayloom
