#include "PlaylistBar.h"

#include "core/I18n.h"
#include "ui/UiIcons.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QMenu>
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
    connect(m_nextBtn, &QPushButton::clicked, m_manager, &WallpaperManager::nextPlaylistItem);
    connect(m_addBtn, &QPushButton::clicked, this, &PlaylistBar::addSelectedRequested);
    connect(m_configBtn, &QPushButton::clicked, this, &PlaylistBar::onConfigure);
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
    root->addWidget(m_saveBtn);
    root->addWidget(m_loadBtn);
    root->addWidget(m_clearBtn);
    root->addWidget(scroll, 1);

    connect(m_manager, &WallpaperManager::playlistStateChanged, this, [this](bool running, int) {
        m_playBtn->setText(running ? L("pl.stop") : L("pl.play"));
        m_playBtn->setIcon(UiIcons::icon(running ? UiIcons::Name::Stop : UiIcons::Name::Play, Qt::white, 14));
        refreshThumbnails();
    });
    connect(m_manager, &WallpaperManager::activeWallpaperChanged, this, [this](const QString &, const WallpaperItem &item) {
        const QString key = !item.dirPath.isEmpty() ? item.dirPath : item.filePath;
        if (key != m_activeItemKey) {
            m_activeItemKey = key;
            refreshThumbnails();
        }
    });

    retranslateUi();
}

void PlaylistBar::retranslateUi() {
    m_titleLabel->setText(L("pl.title"));
    const bool running = m_manager->isPlaylistRunning();
    m_playBtn->setText(running ? L("pl.stop") : L("pl.play"));
    m_playBtn->setIcon(UiIcons::icon(running ? UiIcons::Name::Stop : UiIcons::Name::Play, Qt::white, 14));
    m_nextBtn->setToolTip(L("pl.next"));
    m_addBtn->setText(L("pl.add"));
    m_configBtn->setText(L("pl.config"));
    m_saveBtn->setText(L("pl.save"));
    m_loadBtn->setText(L("pl.load"));
    m_clearBtn->setText(L("pl.clear"));
}

void PlaylistBar::setLibraryItems(const QVector<WallpaperItem> &items) {
    m_library = items;
    refreshThumbnails();
}

void PlaylistBar::setActiveScreenName(const QString &screenName) {
    m_screenName = screenName;
}

void PlaylistBar::addItem(const WallpaperItem &item) {
    const QString key = !item.dirPath.isEmpty() ? item.dirPath : item.filePath;
    if (key.isEmpty()) return;
    if (!m_manager->config().playlist.items.contains(key)) {
        m_manager->config().playlist.items.append(key);
        m_manager->saveConfig();
        refreshThumbnails();
    }
}

void PlaylistBar::refreshThumbnails() {
    while (QLayoutItem *child = m_thumbsLayout->takeAt(0)) {
        if (child->widget()) child->widget()->deleteLater();
        delete child;
    }

    const QStringList &keys = m_manager->config().playlist.items;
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
            const QString k = !it.dirPath.isEmpty() ? it.dirPath : it.filePath;
            if (k == key) {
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

        if (found.isValid() && !found.previewPath.isEmpty() && QFileInfo::exists(found.previewPath)) {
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
            m_manager->config().playlist.items.removeAll(key);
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
    if (m_manager->isPlaylistRunning()) {
        m_manager->stopPlaylist();
    } else {
        m_manager->startPlaylist(m_screenName);
    }
}

void PlaylistBar::onConfigure() {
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
    intervalSpin->setValue(m_manager->config().playlist.intervalMinutes);
    intervalSpin->setSuffix(QLatin1Char(' ') + L("pl.minutes"));

    auto *shuffleCheck = new QCheckBox(L("pl.shuffle"), &dlg);
    shuffleCheck->setChecked(m_manager->config().playlist.shuffle);

    auto *pauseFsCheck = new QCheckBox(L("pl.pause_fs"), &dlg);
    pauseFsCheck->setChecked(m_manager->config().playlist.pauseOnFullscreen);

    lay->addRow(L("pl.interval"), intervalSpin);
    lay->addRow(shuffleCheck);
    lay->addRow(pauseFsCheck);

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
        m_manager->config().playlist.intervalMinutes = intervalSpin->value();
        m_manager->config().playlist.shuffle = shuffleCheck->isChecked();
        m_manager->config().playlist.pauseOnFullscreen = pauseFsCheck->isChecked();
        m_manager->saveConfig();
        m_manager->updatePlaylistTimer();
    }
}

void PlaylistBar::onSaveNamed() {
    if (m_manager->config().playlist.items.isEmpty()) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, L("pl.save"), L("pl.save_prompt"),
                                               QLineEdit::Normal, L("pl.default_name"), &ok);
    if (ok && !name.trimmed().isEmpty()) {
        m_manager->config().playlist.savedPlaylists.insert(name.trimmed(), m_manager->config().playlist.items);
        m_manager->saveConfig();
    }
}

void PlaylistBar::onLoadNamed() {
    const auto &saved = m_manager->config().playlist.savedPlaylists;
    if (saved.isEmpty()) return;
    bool ok = false;
    const QString choice = QInputDialog::getItem(this, L("pl.load"), L("pl.load_prompt"),
                                                 saved.keys(), 0, false, &ok);
    if (ok && saved.contains(choice)) {
        m_manager->config().playlist.items = saved.value(choice);
        m_manager->saveConfig();
        refreshThumbnails();
    }
}

void PlaylistBar::onClear() {
    m_manager->stopPlaylist();
    m_manager->config().playlist.items.clear();
    m_manager->saveConfig();
    refreshThumbnails();
}

} // namespace wayloom
