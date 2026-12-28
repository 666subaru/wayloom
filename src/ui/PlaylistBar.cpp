#include "PlaylistBar.h"

#include "core/I18n.h"
#include "ui/HotkeyDialog.h"
#include "ui/UiIcons.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

namespace wayloom {

PlaylistBar::PlaylistBar(WallpaperManager *manager, QWidget *parent)
    : QFrame(parent)
    , m_manager(manager) {
    setObjectName(QStringLiteral("PlaylistBar"));
    setFixedHeight(64);
    setStyleSheet(QStringLiteral(
        "#PlaylistBar { background:#181a1f; border-top:1px solid #282c34; }"
    ));

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(12, 6, 12, 6);
    root->setSpacing(6);

    m_titleLabel = new QLabel(this);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size:12px; font-weight:700; color:#cfd5df; padding-right:4px;"));

    const QColor ghostInk(0xc8, 0xd0, 0xdc);
    m_playBtn = new QPushButton(this);
    m_playBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_playBtn->setIconSize(QSize(14, 14));

    m_nextBtn = new QPushButton(this);
    m_nextBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_nextBtn->setFixedWidth(32);
    m_nextBtn->setIcon(UiIcons::icon(UiIcons::Name::SkipNext, ghostInk, 15));
    m_nextBtn->setIconSize(QSize(15, 15));

    m_addBtn = new QPushButton(this);
    m_addBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_addBtn->setIcon(UiIcons::icon(UiIcons::Name::Plus, ghostInk, 14));
    m_addBtn->setIconSize(QSize(14, 14));

    m_configBtn = new QPushButton(this);
    m_configBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_configBtn->setIcon(UiIcons::icon(UiIcons::Name::Tune, ghostInk, 14));
    m_configBtn->setIconSize(QSize(14, 14));

    m_hotkeysBtn = new QPushButton(this);
    m_hotkeysBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_hotkeysBtn->setIcon(UiIcons::icon(UiIcons::Name::Keyboard, ghostInk, 14));
    m_hotkeysBtn->setIconSize(QSize(14, 14));

    m_saveBtn = new QPushButton(this);
    m_saveBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_saveBtn->setIcon(UiIcons::icon(UiIcons::Name::Save, ghostInk, 14));
    m_saveBtn->setIconSize(QSize(14, 14));

    m_loadBtn = new QPushButton(this);
    m_loadBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_loadBtn->setIcon(UiIcons::icon(UiIcons::Name::Upload, ghostInk, 14));
    m_loadBtn->setIconSize(QSize(14, 14));

    m_clearBtn = new QPushButton(this);
    m_clearBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_clearBtn->setIcon(UiIcons::icon(UiIcons::Name::Trash, ghostInk, 14));
    m_clearBtn->setIconSize(QSize(14, 14));

    connect(m_playBtn, &QPushButton::clicked, this, &PlaylistBar::onTogglePlay);
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() {
        m_manager->nextPlaylistItem(m_screenName);
    });
    connect(m_addBtn, &QPushButton::clicked, this, &PlaylistBar::addSelectedRequested);
    connect(m_configBtn, &QPushButton::clicked, this, &PlaylistBar::onConfigure);
    connect(m_hotkeysBtn, &QPushButton::clicked, this, &PlaylistBar::onHotkeys);
    connect(m_saveBtn, &QPushButton::clicked, this, &PlaylistBar::onSaveNamed);
    connect(m_loadBtn, &QPushButton::clicked, this, &PlaylistBar::onLoadNamed);
    connect(m_clearBtn, &QPushButton::clicked, this, &PlaylistBar::onClear);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(50);
    scroll->setStyleSheet(QStringLiteral("background:#121316; border:1px solid #242830; border-radius:6px;"));

    m_thumbsContainer = new QWidget(scroll);
    m_thumbsContainer->setStyleSheet(QStringLiteral("background:transparent;"));
    m_thumbsLayout = new QHBoxLayout(m_thumbsContainer);
    m_thumbsLayout->setContentsMargins(5, 3, 5, 3);
    m_thumbsLayout->setSpacing(5);
    m_thumbsLayout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    scroll->setWidget(m_thumbsContainer);

    root->addWidget(m_titleLabel);
    root->addWidget(m_playBtn);
    root->addWidget(m_nextBtn);
    root->addWidget(m_addBtn);
    root->addWidget(m_configBtn);
    root->addWidget(m_hotkeysBtn);
    root->addWidget(m_saveBtn);
    root->addWidget(m_loadBtn);
    root->addWidget(m_clearBtn);
    root->addWidget(scroll, 1);

    connect(m_manager, &WallpaperManager::playlistStateChanged, this, [this](const QString &, bool, int) {
        retranslateUi();
        refreshThumbnails();
    });
    connect(m_manager, &WallpaperManager::displayModeChanged, this, [this](DisplayMode) {
        retranslateUi();
        refreshThumbnails();
    });
    connect(m_manager, &WallpaperManager::hotkeysChanged, this, &PlaylistBar::retranslateUi);
    connect(m_manager, &WallpaperManager::activeWallpaperChanged, this, [this](const QString &scr, const WallpaperItem &item) {
        if (m_manager->isPlaylistSyncedAllScreens() || scr == m_screenName || m_screenName.isEmpty()) {
            const QString key = item.storageKey();
            if (key != m_activeItemKey) {
                m_activeItemKey = key;
                refreshThumbnails();
            }
        }
    });

    retranslateUi();
}

void PlaylistBar::retranslateUi() {
    const QString scope = m_manager->isPlaylistSyncedAllScreens()
                              ? L("pl.all_screens_tag")
                              : m_screenName;
    const QString activeNamed = m_manager->activeNamedPlaylist(m_screenName);
    QString titleText = scope.isEmpty()
                            ? L("pl.title")
                            : QStringLiteral("%1 (%2)").arg(L("pl.title"), scope);
    if (!activeNamed.isEmpty()) {
        titleText += QStringLiteral("  •  %1").arg(activeNamed);
    }
    m_titleLabel->setText(titleText);
    const bool running = m_manager->isPlaylistRunning(m_screenName);
    m_playBtn->setText(running ? L("pl.stop") : L("pl.play"));
    m_playBtn->setIcon(UiIcons::icon(running ? UiIcons::Name::Stop : UiIcons::Name::Play, Qt::white, 14));
    m_nextBtn->setToolTip(L("pl.next"));
    m_addBtn->setText(L("pl.add"));
    m_configBtn->setText(L("pl.config"));
    int plHkCount = 0;
    for (const HotkeyBinding &hb : m_manager->config().hotkeys) {
        if (hb.kind == QLatin1String("playlist") ||
            hb.kind == QLatin1String("playlist_toggle") ||
            hb.kind == QLatin1String("playlist_next")) {
            ++plHkCount;
        }
    }
    m_hotkeysBtn->setText(plHkCount > 0
                              ? QStringLiteral("%1 (%2)").arg(L("pl.hotkeys")).arg(plHkCount)
                              : L("pl.hotkeys"));
    m_hotkeysBtn->setToolTip(L("hk.pl_dialog_title"));
    m_saveBtn->setText(L("pl.save"));
    m_loadBtn->setText(L("pl.load"));
    m_clearBtn->setText(L("pl.clear"));
}

void PlaylistBar::setLibraryItems(const QVector<WallpaperItem> &items) {
    m_library = items;
    refreshThumbnails();
}

void PlaylistBar::setActiveScreenName(const QString &screenName) {
    if (m_screenName != screenName) {
        m_screenName = screenName;
        const WallpaperItem active = m_manager->activeWallpaper(m_screenName);
        m_activeItemKey = active.isValid() ? active.storageKey() : QString();
        retranslateUi();
        refreshThumbnails();
    }
}

void PlaylistBar::addItem(const WallpaperItem &item) {
    const QString key = item.storageKey();
    if (key.isEmpty()) return;
    PlaylistConfig &pc = m_manager->playlistConfigForScreen(m_screenName);
    if (!pc.items.contains(key)) {
        pc.items.append(key);
        m_manager->saveConfig();
        refreshThumbnails();
    }
}

void PlaylistBar::refreshThumbnails() {
    while (QLayoutItem *child = m_thumbsLayout->takeAt(0)) {
        if (auto *w = child->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete child;
    }

    const QStringList &keys = m_manager->playlistConfigForScreen(m_screenName).items;
    if (keys.isEmpty()) {
        auto *lbl = new QLabel(QStringLiteral("  —"), m_thumbsContainer);
        lbl->setStyleSheet(QStringLiteral("color:#626975; font-size:11px;"));
        m_thumbsLayout->addWidget(lbl);
        return;
    }

    for (int i = 0; i < keys.size(); ++i) {
        const QString key = keys.at(i);
        WallpaperItem found;
        for (const auto &it : m_library) {
            if (it.storageKey() == key) {
                found = it;
                break;
            }
        }

        auto *btn = new QPushButton(m_thumbsContainer);
        btn->setFixedSize(44, 40);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip((found.isValid() ? found.title : QFileInfo(key).fileName()) + QLatin1Char('\n') + L("pl.remove_hint"));
        const bool isActive = (!m_activeItemKey.isEmpty() && key == m_activeItemKey);
        btn->setStyleSheet(isActive
            ? QStringLiteral(
                "QPushButton { padding:0; border:2px solid #5b9bf8; border-radius:4px; background:#1f242e; }"
                "QPushButton:hover { border-color:#93c5fd; }")
            : QStringLiteral(
                "QPushButton { padding:0; border:1px solid #2b2f38; border-radius:4px; background:#181a1f; }"
                "QPushButton:hover { border-color:#5b9bf8; }"));

        const bool hideThumb = !m_manager->config().filters.showMature &&
                               found.isValid() &&
                               (found.ageRating == AgeRating::Mature || found.ageRating == AgeRating::Unknown);
        if (hideThumb) {
            btn->setText(found.ageRating == AgeRating::Mature ? QStringLiteral("18+") : QStringLiteral("?"));
        } else if (found.isValid() && !found.previewPath.isEmpty() && QFileInfo::exists(found.previewPath)) {
            QPixmap px(found.previewPath);
            if (!px.isNull()) {
                btn->setIcon(QIcon(px.scaled(42, 38, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)));
                btn->setIconSize(QSize(42, 38));
            }
        } else {
            btn->setText(QString::number(i + 1));
        }

        btn->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(btn, &QPushButton::customContextMenuRequested, this, [this, key](const QPoint &) {
            m_manager->playlistConfigForScreen(m_screenName).items.removeAll(key);
            m_manager->saveConfig();
            refreshThumbnails();
        });
        connect(btn, &QPushButton::clicked, this, [this, found]() {
            if (found.isValid()) Q_EMIT itemActivated(found);
        });

        m_thumbsLayout->addWidget(btn);
    }
}

void PlaylistBar::onTogglePlay() {
    if (m_manager->isPlaylistRunning(m_screenName)) {
        m_manager->stopPlaylist(m_screenName);
    } else {
        m_manager->startPlaylist(m_screenName);
    }
}

void PlaylistBar::onConfigure() {
    PlaylistConfig &pc = m_manager->playlistConfigForScreen(m_screenName);

    QDialog dlg(this);
    dlg.setWindowTitle(L("pl.title") + QStringLiteral(" — ") + L("pl.config"));
    dlg.setStyleSheet(QStringLiteral(R"qss(
        QDialog, QWidget { background:#181a1f; color:#e5e9f0; font-size:12px; }
        QSpinBox { background:#121316; border:1px solid #2b2f38; border-radius:5px; padding:5px 8px; color:#eceff4; }
        QCheckBox { spacing:8px; color:#d8dde6; }
        QCheckBox::indicator { width:15px; height:15px; border:1px solid #3c424f; border-radius:4px; background:#121316; }
        QCheckBox::indicator:checked { background:#3b82f6; border-color:#3b82f6; image: url(:/icons/check.png); }
        QPushButton { background:#242832; border:none; border-radius:5px; padding:6px 14px; color:#eceff4; font-weight:600; }
        QPushButton:hover { background:#2d323e; }
    )qss"));
    auto *lay = new QFormLayout(&dlg);
    lay->setContentsMargins(16, 16, 16, 16);
    lay->setSpacing(10);

    auto *intervalSpin = new QSpinBox(&dlg);
    intervalSpin->setRange(1, 720);
    intervalSpin->setValue(pc.intervalMinutes);
    intervalSpin->setSuffix(QLatin1Char(' ') + L("pl.minutes"));

    auto *shuffleCheck = new QCheckBox(L("pl.shuffle"), &dlg);
    shuffleCheck->setChecked(pc.shuffle);

    auto *pauseFsCheck = new QCheckBox(L("pl.pause_fs"), &dlg);
    pauseFsCheck->setChecked(pc.pauseOnFullscreen);

    auto *syncAllCheck = new QCheckBox(L("pl.sync_all"), &dlg);
    syncAllCheck->setChecked(m_manager->isPlaylistSyncedAllScreens());
    syncAllCheck->setEnabled(m_manager->displayMode() == DisplayMode::PerMonitor);

    lay->addRow(L("pl.interval"), intervalSpin);
    lay->addRow(shuffleCheck);
    lay->addRow(pauseFsCheck);
    lay->addRow(syncAllCheck);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    if (auto *okB = btns->button(QDialogButtonBox::Ok)) {
        okB->setText(L("btn.ok"));
        okB->setStyleSheet(QStringLiteral("background:#3b82f6; color:#ffffff;"));
    }
    if (auto *canB = btns->button(QDialogButtonBox::Cancel)) {
        canB->setText(L("btn.cancel"));
    }
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addRow(btns);

    if (dlg.exec() == QDialog::Accepted) {
        if (m_manager->displayMode() == DisplayMode::PerMonitor) {
            m_manager->setPlaylistSyncAllScreens(syncAllCheck->isChecked());
        }
        PlaylistConfig &targetPc = m_manager->playlistConfigForScreen(m_screenName);
        targetPc.intervalMinutes = intervalSpin->value();
        targetPc.shuffle = shuffleCheck->isChecked();
        targetPc.pauseOnFullscreen = pauseFsCheck->isChecked();
        m_manager->saveConfig();
        m_manager->updatePlaylistTimer(m_screenName);
        retranslateUi();
        refreshThumbnails();
    }
}

void PlaylistBar::onHotkeys() {
    PlaylistHotkeysDialog dlg(m_manager, m_screenName, this);
    dlg.exec();
    retranslateUi();
    refreshThumbnails();
}

bool PlaylistBar::onSaveNamed() {
    const PlaylistConfig &pc = m_manager->playlistConfigForScreen(m_screenName);
    if (pc.items.isEmpty()) return false;
    bool ok = false;
    const QString name = QInputDialog::getText(this, L("pl.save"), L("pl.save_prompt"),
                                               QLineEdit::Normal, L("pl.default_name"), &ok);
    if (ok && !name.trimmed().isEmpty()) {
        m_manager->config().playlist.savedPlaylists.insert(name.trimmed(), pc.items);
        m_manager->saveConfig();
        return true;
    }
    return false;
}

void PlaylistBar::onLoadNamed() {
    const auto &saved = m_manager->config().playlist.savedPlaylists;
    if (saved.isEmpty()) return;
    const QStringList names = saved.keys();
    QStringList displayItems;
    for (const QString &n : names) {
        const HotkeyBinding hb = m_manager->hotkeyForPlaylist(n);
        if (!hb.keySequence.isEmpty()) {
            displayItems.append(QStringLiteral("%1  [%2]").arg(n, hb.keySequence));
        } else {
            displayItems.append(n);
        }
    }
    bool ok = false;
    const QString choice = QInputDialog::getItem(this, L("pl.load"), L("pl.load_prompt"),
                                                 displayItems, 0, false, &ok);
    const int idx = displayItems.indexOf(choice);
    if (ok && idx >= 0 && idx < names.size()) {
        const QString name = names.at(idx);
        const QStringList &curItems = m_manager->playlistConfigForScreen(m_screenName).items;
        bool hasUnsaved = !curItems.isEmpty();
        if (hasUnsaved) {
            for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
                if (it.value() == curItems) {
                    hasUnsaved = false;
                    break;
                }
            }
        }
        if (hasUnsaved) {
            QMessageBox box(this);
            box.setWindowTitle(L("pl.unsaved_load_title"));
            box.setText(L("pl.unsaved_load_msg"));
            box.setIcon(QMessageBox::Question);
            QPushButton *saveFirstBtn = box.addButton(L("pl.save_first"), QMessageBox::AcceptRole);
            QPushButton *overwriteBtn = box.addButton(L("pl.overwrite"), QMessageBox::DestructiveRole);
            QPushButton *cancelBtn = box.addButton(L("btn.cancel"), QMessageBox::RejectRole);
            box.setDefaultButton(saveFirstBtn);
            box.exec();
            if (box.clickedButton() == cancelBtn) {
                return;
            }
            if (box.clickedButton() == saveFirstBtn) {
                if (!onSaveNamed()) {
                    return;
                }
            }
            Q_UNUSED(overwriteBtn);
        }
        m_manager->playlistConfigForScreen(m_screenName).items = saved.value(name);
        m_manager->saveConfig();
        refreshThumbnails();
    }
}

void PlaylistBar::onClear() {
    m_manager->stopPlaylist(m_screenName);
    m_manager->playlistConfigForScreen(m_screenName).items.clear();
    m_manager->saveConfig();
    refreshThumbnails();
}

} // namespace wayloom
