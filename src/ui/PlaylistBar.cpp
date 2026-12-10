#include "PlaylistBar.h"

#include "core/I18n.h"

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
    setFixedHeight(68);
    setStyleSheet(QStringLiteral(
        "#PlaylistBar { background:#141921; border-top:1px solid #263140; }"
    ));

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(12, 6, 12, 6);
    root->setSpacing(8);

    m_titleLabel = new QLabel(this);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size:13px; font-weight:700; color:#d8e4f0; padding-right:4px;"));

    m_playBtn = new QPushButton(this);
    m_playBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_nextBtn = new QPushButton(QStringLiteral("⏭"), this);
    m_nextBtn->setFixedWidth(34);
    m_nextBtn->setToolTip(QStringLiteral("Sonraki duvar kağıdı"));
    m_addBtn = new QPushButton(this);
    m_configBtn = new QPushButton(this);
    m_saveBtn = new QPushButton(this);
    m_loadBtn = new QPushButton(this);
    m_clearBtn = new QPushButton(this);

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
    scroll->setFixedHeight(54);
    scroll->setStyleSheet(QStringLiteral("background:#0f131a; border:1px solid #232d3b; border-radius:4px;"));

    m_thumbsContainer = new QWidget(scroll);
    m_thumbsContainer->setStyleSheet(QStringLiteral("background:transparent;"));
    m_thumbsLayout = new QHBoxLayout(m_thumbsContainer);
    m_thumbsLayout->setContentsMargins(4, 3, 4, 3);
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
    m_playBtn->setText(m_manager->isPlaylistRunning() ? L("pl.stop") : L("pl.play"));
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
        lbl->setStyleSheet(QStringLiteral("color:#556275; font-size:11px;"));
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
        btn->setFixedSize(46, 44);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip((found.isValid() ? found.title : QFileInfo(key).fileName()) + QStringLiteral("\n(Sağ tık: Kaldır)"));
        const bool isActive = (!m_activeItemKey.isEmpty() && key == m_activeItemKey);
        btn->setStyleSheet(isActive
            ? QStringLiteral(
                "QPushButton { padding:0; border:2px solid #38bdf8; border-radius:3px; background:#1c2c3d; }"
                "QPushButton:hover { border-color:#7dd3fc; }")
            : QStringLiteral(
                "QPushButton { padding:0; border:1px solid #2e3b4e; border-radius:3px; background:#18202c; }"
                "QPushButton:hover { border-color:#38bdf8; }"));

        if (found.isValid() && !found.previewPath.isEmpty() && QFileInfo::exists(found.previewPath)) {
            QPixmap px(found.previewPath);
            if (!px.isNull()) {
                btn->setIcon(QIcon(px.scaled(44, 42, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)));
                btn->setIconSize(QSize(44, 42));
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
    dlg.setStyleSheet(QStringLiteral("QDialog, QWidget { background:#181e26; color:#e2e8f0; }"));
    auto *lay = new QFormLayout(&dlg);

    auto *intervalSpin = new QSpinBox(&dlg);
    intervalSpin->setRange(1, 720);
    intervalSpin->setValue(m_manager->config().playlist.intervalMinutes);
    intervalSpin->setSuffix(QStringLiteral(" dk"));

    auto *shuffleCheck = new QCheckBox(QStringLiteral("Rastgele sıra (Shuffle)"), &dlg);
    shuffleCheck->setChecked(m_manager->config().playlist.shuffle);

    auto *pauseFsCheck = new QCheckBox(QStringLiteral("Tam ekran uygulama varken otomatik geçişi duraklat"), &dlg);
    pauseFsCheck->setChecked(m_manager->config().playlist.pauseOnFullscreen);

    lay->addRow(QStringLiteral("Değiştirme süresi:"), intervalSpin);
    lay->addRow(QString(), shuffleCheck);
    lay->addRow(QString(), pauseFsCheck);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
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
    const QString name = QInputDialog::getText(this, L("pl.save"), QStringLiteral("Oynatma listesi adı:"),
                                               QLineEdit::Normal, QStringLiteral("Favori Listem"), &ok);
    if (ok && !name.trimmed().isEmpty()) {
        m_manager->config().playlist.savedPlaylists.insert(name.trimmed(), m_manager->config().playlist.items);
        m_manager->saveConfig();
    }
}

void PlaylistBar::onLoadNamed() {
    const auto &saved = m_manager->config().playlist.savedPlaylists;
    if (saved.isEmpty()) return;
    bool ok = false;
    const QString choice = QInputDialog::getItem(this, L("pl.load"), QStringLiteral("Kayıtlı liste seçin:"),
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
