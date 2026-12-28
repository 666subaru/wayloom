#include "PlaylistBar.h"

#include "core/HotkeyManager.h"
#include "core/I18n.h"
#include "ui/HotkeyDialog.h"
#include "ui/UiIcons.h"

#include <QAbstractListModel>
#include <QCache>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QImageReader>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QRunnable>
#include <QScrollBar>
#include <QSet>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <atomic>
#include <memory>

namespace wayloom {

namespace {
constexpr int kTileW = 44;
constexpr int kTileH = 38;
constexpr int kThumbCacheCapacity = 512;

enum ThumbRole {
    KeyRole = Qt::UserRole + 1,
    PreviewPathRole,
    HideThumbRole,
    HiddenLabelRole,
    ActiveRole,
    ValidItemRole
};

class HorizontalThumbListView : public QListView {
public:
    explicit HorizontalThumbListView(QWidget *parent = nullptr)
        : QListView(parent) {
        setViewMode(QListView::IconMode);
        setFlow(QListView::LeftToRight);
        setWrapping(false);
        setMovement(QListView::Static);
        setResizeMode(QListView::Adjust);
        setUniformItemSizes(true);
        setSpacing(4);
        setSelectionMode(QAbstractItemView::NoSelection);
        setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setFrameShape(QFrame::NoFrame);
        setMouseTracking(true);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(46);
        setStyleSheet(QStringLiteral(
            "QListView { background:transparent; border:none; outline:none; }"
            "QListView::item { border:none; padding:0; margin:0; }"
            "QScrollBar:horizontal { height:5px; background:transparent; margin:0; }"
            "QScrollBar::handle:horizontal { background:#353c4a; border-radius:2px; min-width:28px; }"
            "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0; }"));
    }

protected:
    void wheelEvent(QWheelEvent *event) override {
        if (auto *hbar = horizontalScrollBar()) {
            const int delta = (event->angleDelta().x() != 0)
                                  ? event->angleDelta().x()
                                  : event->angleDelta().y();
            if (delta != 0) {
                hbar->setValue(hbar->value() - delta / 2);
                event->accept();
                return;
            }
        }
        QListView::wheelEvent(event);
    }
};

QImage decodeScaledThumb(const QString &path, int targetW, int targetH) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    if (orig.isValid() && orig.width() > 0 && orig.height() > 0) {
        const QSize scaled = orig.scaled(targetW, targetH, Qt::KeepAspectRatioByExpanding);
        reader.setScaledSize(scaled);
    }
    QImage img = reader.read();
    if (img.isNull()) {
        return {};
    }
    if (img.width() != targetW || img.height() != targetH) {
        img = img.scaled(targetW, targetH, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        const int sx = qMax(0, (img.width() - targetW) / 2);
        const int sy = qMax(0, (img.height() - targetH) / 2);
        img = img.copy(sx, sy, qMin(targetW, img.width()), qMin(targetH, img.height()));
    }
    return img;
}
} // namespace

class PlaylistThumbModel : public QAbstractListModel {
public:
    explicit PlaylistThumbModel(QObject *parent = nullptr)
        : QAbstractListModel(parent)
        , m_thumbCache(kThumbCacheCapacity)
        , m_alive(std::make_shared<std::atomic<bool>>(true)) {
        m_pool.setMaxThreadCount(2);
    }

    ~PlaylistThumbModel() override {
        m_alive->store(false, std::memory_order_release);
        m_pool.clear();
        m_pool.waitForDone(1500);
    }

    void setContext(const QVector<WallpaperItem> *library,
                    const QHash<QString, int> *libraryIndex) {
        m_library = library;
        m_libraryIndex = libraryIndex;
    }

    void setEntries(const QStringList &keys,
                    bool showingNamed,
                    const QString &activeNamedTitle,
                    bool showMature,
                    const QString &activeItemKey) {
        beginResetModel();
        m_keys = keys;
        m_showingNamed = showingNamed;
        m_activeNamedTitle = activeNamedTitle;
        m_showMature = showMature;
        m_activeKey = activeItemKey;
        m_keyToRow.clear();
        m_keyToRow.reserve(m_keys.size());
        m_pathToRows.clear();
        for (int i = 0; i < m_keys.size(); ++i) {
            m_keyToRow.insert(m_keys.at(i), i);
        }
        endResetModel();
    }

    int setActiveKey(const QString &newKey) {
        if (m_activeKey == newKey) {
            return m_keyToRow.value(newKey, -1);
        }
        const int oldRow = m_activeKey.isEmpty() ? -1 : m_keyToRow.value(m_activeKey, -1);
        m_activeKey = newKey;
        const int newRow = m_activeKey.isEmpty() ? -1 : m_keyToRow.value(m_activeKey, -1);

        if (oldRow >= 0 && oldRow < m_keys.size()) {
            const QModelIndex idx = index(oldRow);
            Q_EMIT dataChanged(idx, idx, {ActiveRole});
        }
        if (newRow >= 0 && newRow < m_keys.size() && newRow != oldRow) {
            const QModelIndex idx = index(newRow);
            Q_EMIT dataChanged(idx, idx, {ActiveRole});
        }
        return newRow;
    }

    void clearFailedPaths() {
        m_failedPaths.clear();
    }

    void removeRowAt(int row) {
        if (row < 0 || row >= m_keys.size()) return;
        beginRemoveRows(QModelIndex(), row, row);
        m_keys.removeAt(row);
        m_keyToRow.clear();
        m_keyToRow.reserve(m_keys.size());
        for (int i = 0; i < m_keys.size(); ++i) {
            m_keyToRow.insert(m_keys.at(i), i);
        }
        for (auto it = m_pathToRows.begin(); it != m_pathToRows.end();) {
            auto &vec = it.value();
            for (int i = vec.size() - 1; i >= 0; --i) {
                if (vec.at(i) == row) {
                    vec.removeAt(i);
                } else if (vec.at(i) > row) {
                    --vec[i];
                }
            }
            if (vec.isEmpty()) {
                it = m_pathToRows.erase(it);
            } else {
                ++it;
            }
        }
        endRemoveRows();
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_keys.size();
    }

    QString keyAt(int row) const {
        return (row >= 0 && row < m_keys.size()) ? m_keys.at(row) : QString();
    }

    WallpaperItem itemAt(int row) const {
        if (!m_library || !m_libraryIndex || row < 0 || row >= m_keys.size()) {
            return {};
        }
        const auto it = m_libraryIndex->constFind(m_keys.at(row));
        if (it != m_libraryIndex->constEnd() && it.value() >= 0 && it.value() < m_library->size()) {
            return m_library->at(it.value());
        }
        return {};
    }

    QVariant data(const QModelIndex &idx, int role = Qt::DisplayRole) const override {
        if (!idx.isValid() || idx.row() < 0 || idx.row() >= m_keys.size()) {
            return {};
        }
        const int row = idx.row();
        const QString &key = m_keys.at(row);
        const WallpaperItem found = itemAt(row);
        const bool hideThumb = !m_showMature &&
                               found.isValid() &&
                               (found.ageRating == AgeRating::Mature || found.ageRating == AgeRating::Unknown);

        switch (role) {
        case Qt::SizeHintRole:
            return QSize(kTileW, kTileH);
        case Qt::DisplayRole:
            return QString::number(row + 1);
        case Qt::ToolTipRole: {
            const QString tipTitle = hideThumb
                                         ? (found.ageRating == AgeRating::Mature ? L("hk.hidden_mature") : L("hk.hidden_unknown"))
                                         : (found.isValid() ? found.title : QFileInfo(key).fileName());
            return m_showingNamed
                       ? (tipTitle + QLatin1Char('\n') + L("pl.active_named_hint").arg(m_activeNamedTitle))
                       : (tipTitle + QLatin1Char('\n') + L("pl.remove_hint"));
        }
        case KeyRole:
            return key;
        case PreviewPathRole:
            return found.isValid() ? found.previewPath : QString();
        case HideThumbRole:
            return hideThumb;
        case HiddenLabelRole:
            return (found.isValid() && found.ageRating == AgeRating::Mature)
                       ? QStringLiteral("18+")
                       : QStringLiteral("?");
        case ActiveRole:
            return (!m_activeKey.isEmpty() && key == m_activeKey);
        case ValidItemRole:
            return found.isValid();
        default:
            return {};
        }
    }

    const QPixmap *cachedThumb(const QString &previewPath) const {
        return previewPath.isEmpty() ? nullptr : m_thumbCache.object(previewPath);
    }

    void requestThumb(const QString &previewPath, int row, qreal dpr) {
        if (previewPath.isEmpty() || m_thumbCache.contains(previewPath) || m_failedPaths.contains(previewPath)) {
            return;
        }
        auto &rows = m_pathToRows[previewPath];
        if (!rows.contains(row)) {
            rows.append(row);
        }
        if (m_pendingPaths.contains(previewPath)) {
            return;
        }
        m_pendingPaths.insert(previewPath);

        const int tw = qMax(42, qRound(42.0 * qBound(1.0, dpr, 2.0)));
        const int th = qMax(36, qRound(36.0 * qBound(1.0, dpr, 2.0)));
        const qreal safeDpr = qBound(1.0, dpr, 2.0);
        const auto alive = m_alive;
        QPointer<PlaylistThumbModel> guard(this);

        m_pool.start([alive, guard, previewPath, tw, th, safeDpr]() {
            if (!alive->load(std::memory_order_acquire)) return;
            QImage img = decodeScaledThumb(previewPath, tw, th);
            if (!alive->load(std::memory_order_acquire)) return;
            QMetaObject::invokeMethod(guard, [alive, guard, previewPath, img, safeDpr]() {
                if (!alive->load(std::memory_order_acquire) || !guard) return;
                guard->onThumbDecoded(previewPath, img, safeDpr);
            }, Qt::QueuedConnection);
        });
    }

private:
    void onThumbDecoded(const QString &previewPath, const QImage &img, qreal dpr) {
        m_pendingPaths.remove(previewPath);
        if (img.isNull()) {
            m_failedPaths.insert(previewPath);
            m_pathToRows.remove(previewPath);
            return;
        }
        auto *pm = new QPixmap(QPixmap::fromImage(img));
        pm->setDevicePixelRatio(dpr);
        m_thumbCache.insert(previewPath, pm);

        const QVector<int> rows = m_pathToRows.take(previewPath);
        for (int r : rows) {
            if (r >= 0 && r < m_keys.size()) {
                const QModelIndex idx = index(r);
                Q_EMIT dataChanged(idx, idx, {Qt::DecorationRole});
            }
        }
    }

    const QVector<WallpaperItem> *m_library = nullptr;
    const QHash<QString, int> *m_libraryIndex = nullptr;
    QStringList m_keys;
    QHash<QString, int> m_keyToRow;
    bool m_showingNamed = false;
    QString m_activeNamedTitle;
    bool m_showMature = false;
    QString m_activeKey;

    mutable QCache<QString, QPixmap> m_thumbCache;
    QSet<QString> m_pendingPaths;
    QSet<QString> m_failedPaths;
    QHash<QString, QVector<int>> m_pathToRows;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic<bool>> m_alive;
};

class PlaylistThumbDelegate : public QStyledItemDelegate {
public:
    explicit PlaylistThumbDelegate(PlaylistThumbModel *model, QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
        , m_model(model) {}

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override {
        return QSize(kTileW, kTileH);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        p->setRenderHint(QPainter::SmoothPixmapTransform, true);

        const QRectF r = QRectF(opt.rect).adjusted(0.5, 0.5, -0.5, -0.5);
        const bool isActive = idx.data(ActiveRole).toBool();
        const bool isHover = opt.state.testFlag(QStyle::State_MouseOver);
        const bool hideThumb = idx.data(HideThumbRole).toBool();

        QPainterPath clip;
        clip.addRoundedRect(r, 4.0, 4.0);
        p->fillPath(clip, isActive ? QColor(0x1f, 0x24, 0x2e) : QColor(0x18, 0x1a, 0x1f));

        if (hideThumb) {
            p->setPen(QColor(0xd5, 0xdc, 0xe6));
            QFont f = opt.font;
            f.setPointSize(9);
            f.setBold(true);
            p->setFont(f);
            p->drawText(r, Qt::AlignCenter, idx.data(HiddenLabelRole).toString());
        } else {
            const QString previewPath = idx.data(PreviewPathRole).toString();
            const QPixmap *pm = m_model ? m_model->cachedThumb(previewPath) : nullptr;
            if (pm && !pm->isNull()) {
                p->save();
                p->setClipPath(clip);
                p->drawPixmap(r.adjusted(1.0, 1.0, -1.0, -1.0).toRect(), *pm);
                p->restore();
            } else {
                if (m_model && !previewPath.isEmpty()) {
                    const qreal dpr = p->device() ? p->device()->devicePixelRatioF() : 1.0;
                    m_model->requestThumb(previewPath, idx.row(), dpr);
                }
                p->setPen(QColor(0x8b, 0x93, 0xa1));
                QFont f = opt.font;
                f.setPointSize(9);
                f.setWeight(QFont::DemiBold);
                p->setFont(f);
                p->drawText(r, Qt::AlignCenter, idx.data(Qt::DisplayRole).toString());
            }
        }

        if (isActive) {
            p->setPen(QPen(isHover ? QColor(0x93, 0xc5, 0xfd) : QColor(0x5b, 0x9b, 0xf8), 2.0));
        } else {
            p->setPen(QPen(isHover ? QColor(0x5b, 0x9b, 0xf8) : QColor(0x2b, 0x2f, 0x38), 1.0));
        }
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
        p->restore();
    }

private:
    PlaylistThumbModel *m_model = nullptr;
};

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

    auto *stripFrame = new QFrame(this);
    stripFrame->setObjectName(QStringLiteral("PlaylistStrip"));
    stripFrame->setFixedHeight(50);
    stripFrame->setStyleSheet(QStringLiteral(
        "#PlaylistStrip { background:#121316; border:1px solid #242830; border-radius:6px; }"));
    auto *stripLay = new QHBoxLayout(stripFrame);
    stripLay->setContentsMargins(5, 1, 5, 1);
    stripLay->setSpacing(6);

    m_activeNamedBadge = new QLabel(stripFrame);
    m_activeNamedBadge->setStyleSheet(QStringLiteral(
        "background:#1e2d47; border:1px solid #3b82f6; border-radius:4px; "
        "color:#bfdbfe; font-size:11px; font-weight:700; padding:4px 8px;"));
    m_activeNamedBadge->hide();

    m_emptyHint = new QLabel(QStringLiteral("  —"), stripFrame);
    m_emptyHint->setStyleSheet(QStringLiteral("color:#626975; font-size:11px; background:transparent;"));

    m_thumbModel = new PlaylistThumbModel(this);
    m_thumbModel->setContext(&m_library, &m_libraryIndex);

    m_thumbView = new HorizontalThumbListView(stripFrame);
    m_thumbView->setModel(m_thumbModel);
    m_thumbView->setItemDelegate(new PlaylistThumbDelegate(m_thumbModel, m_thumbView));
    m_thumbView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_thumbView->hide();

    connect(m_thumbView, &QListView::clicked, this, [this](const QModelIndex &idx) {
        if (!idx.isValid()) return;
        const WallpaperItem found = m_thumbModel->itemAt(idx.row());
        if (found.isValid()) {
            Q_EMIT itemActivated(found);
        }
    });
    connect(m_thumbView, &QListView::customContextMenuRequested, this, [this](const QPoint &pos) {
        if (m_renderedShowingNamed) return;
        const QModelIndex idx = m_thumbView->indexAt(pos);
        if (!idx.isValid()) return;
        const QString key = m_thumbModel->keyAt(idx.row());
        if (key.isEmpty()) return;
        m_manager->playlistConfigForScreen(m_screenName).items.removeAll(key);
        m_manager->saveConfig();
        m_renderedKeys.removeAll(key);
        if (m_renderedKeys.size() == m_thumbModel->rowCount() - 1) {
            m_thumbModel->removeRowAt(idx.row());
            const bool empty = (m_thumbModel->rowCount() == 0);
            m_emptyHint->setVisible(empty);
            m_thumbView->setVisible(!empty);
        } else {
            refreshThumbnails();
        }
    });

    stripLay->addWidget(m_activeNamedBadge);
    stripLay->addWidget(m_emptyHint);
    stripLay->addWidget(m_thumbView, 1);

    root->addWidget(m_titleLabel);
    root->addWidget(m_playBtn);
    root->addWidget(m_nextBtn);
    root->addWidget(m_addBtn);
    root->addWidget(m_configBtn);
    root->addWidget(m_hotkeysBtn);
    root->addWidget(m_saveBtn);
    root->addWidget(m_loadBtn);
    root->addWidget(m_clearBtn);
    root->addWidget(stripFrame, 1);

    connect(m_manager, &WallpaperManager::playlistStateChanged, this, [this](const QString &, bool, int) {
        const WallpaperItem active = m_manager->activeWallpaper(m_screenName);
        if (active.isValid()) {
            m_activeItemKey = active.storageKey();
        }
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
                updateActiveHighlight();
            }
        }
    });

    retranslateUi();
}

PlaylistBar::~PlaylistBar() = default;

void PlaylistBar::retranslateUi() {
    const QString scope = m_manager->isPlaylistSyncedAllScreens()
                              ? L("pl.all_screens_tag")
                              : m_screenName;
    m_titleLabel->setText(scope.isEmpty()
                              ? L("pl.title")
                              : QStringLiteral("%1 (%2)").arg(L("pl.title"), scope));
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
    if (m_activeNamedBadge && m_activeNamedBadge->isVisible() && !m_renderedNamedTitle.isEmpty()) {
        m_activeNamedBadge->setToolTip(L("pl.active_named_hint").arg(m_renderedNamedTitle));
    }
    if (m_thumbView && m_thumbView->viewport()) {
        m_thumbView->viewport()->update();
    }
}

void PlaylistBar::setLibraryItems(const QVector<WallpaperItem> &items) {
    m_library = items;
    m_libraryIndex.clear();
    m_libraryIndex.reserve(m_library.size());
    for (int i = 0; i < m_library.size(); ++i) {
        m_libraryIndex.insert(m_library.at(i).storageKey(), i);
    }
    ++m_libraryRevision;
    if (m_thumbModel) m_thumbModel->clearFailedPaths();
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

void PlaylistBar::updateActiveHighlight() {
    if (!m_thumbModel || !m_thumbView) return;
    const int activeRow = m_thumbModel->setActiveKey(m_activeItemKey);
    if (activeRow >= 0 && m_thumbView->isVisible()) {
        m_thumbView->scrollTo(m_thumbModel->index(activeRow), QAbstractItemView::EnsureVisible);
    }
}

void PlaylistBar::refreshThumbnails() {
    const QString activeNamed = m_manager->activeNamedPlaylist(m_screenName);
    const bool showingNamed = !activeNamed.isEmpty() &&
                              m_manager->config().playlist.savedPlaylists.contains(activeNamed);
    const QStringList keys = showingNamed
                                 ? m_manager->config().playlist.savedPlaylists.value(activeNamed)
                                 : m_manager->playlistConfigForScreen(m_screenName).items;
    const bool showMature = m_manager->config().filters.showMature;

    const bool unchanged = (m_renderedLibraryRev == m_libraryRevision &&
                            m_renderedShowingNamed == showingNamed &&
                            m_renderedNamedTitle == activeNamed &&
                            m_renderedShowMature == showMature &&
                            m_renderedKeys == keys);
    if (unchanged) {
        updateActiveHighlight();
        return;
    }

    m_renderedLibraryRev = m_libraryRevision;
    m_renderedShowingNamed = showingNamed;
    m_renderedNamedTitle = activeNamed;
    m_renderedShowMature = showMature;
    m_renderedKeys = keys;

    if (showingNamed) {
        m_activeNamedBadge->setText(QStringLiteral("▶ %1").arg(activeNamed));
        m_activeNamedBadge->setToolTip(L("pl.active_named_hint").arg(activeNamed));
        m_activeNamedBadge->show();
    } else {
        m_activeNamedBadge->hide();
    }

    m_thumbModel->setEntries(keys, showingNamed, activeNamed, showMature, m_activeItemKey);

    const bool empty = keys.isEmpty();
    m_emptyHint->setVisible(empty);
    m_thumbView->setVisible(!empty);

    if (!empty) {
        const int activeRow = m_thumbModel->setActiveKey(m_activeItemKey);
        if (activeRow >= 0) {
            m_thumbView->scrollTo(m_thumbModel->index(activeRow), QAbstractItemView::EnsureVisible);
        }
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
            displayItems.append(QStringLiteral("%1  [%2]").arg(n, HotkeyManager::formatForDisplay(hb.keySequence)));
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
    const bool hadNamed = !m_manager->activeNamedPlaylist(m_screenName).isEmpty();
    m_manager->stopPlaylist(m_screenName);
    if (!hadNamed) {
        // Only clear the user's working playlist when it is actually the list being shown
        m_manager->playlistConfigForScreen(m_screenName).items.clear();
        m_manager->saveConfig();
    }
    refreshThumbnails();
}

} // namespace wayloom
