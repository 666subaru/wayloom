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
#include <QFocusEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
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
#include <functional>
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
    std::function<void(const QModelIndex &)> onKeyActivate;

    explicit HorizontalThumbListView(QWidget *parent = nullptr)
        : QListView(parent) {
        setViewMode(QListView::IconMode);
        setFlow(QListView::LeftToRight);
        setWrapping(false);
        setMovement(QListView::Static);
        setResizeMode(QListView::Adjust);
        setUniformItemSizes(true);
        setSpacing(4);
        setFocusPolicy(Qt::StrongFocus);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setFrameShape(QFrame::NoFrame);
        setMouseTracking(true);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(46);
        setStyleSheet(QStringLiteral(
            "QListView { background:transparent; border:none; outline:none; }"
            "QListView:focus { outline:none; }"
            "QListView::item { border:none; padding:0; margin:0; }"
            "QScrollBar:horizontal { height:5px; background:transparent; margin:0; }"
            "QScrollBar::handle:horizontal { background:#353c4a; border-radius:2px; min-width:28px; }"
            "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0; }"));
    }

protected:
    void focusInEvent(QFocusEvent *event) override {
        QListView::focusInEvent(event);
        if (model() && model()->rowCount() > 0) {
            const bool tabEnter = (event->reason() == Qt::TabFocusReason ||
                                   event->reason() == Qt::BacktabFocusReason);
            const bool curVisible = currentIndex().isValid() && viewport() &&
                                    viewport()->rect().intersects(visualRect(currentIndex()));
            if (!currentIndex().isValid() || (tabEnter && !curVisible)) {
                // A single sample point can land in the gap between two tiles, so step across one gap
                QModelIndex firstVis;
                const int midY = viewport() ? viewport()->height() / 2 : 18;
                for (int x = 8; x <= 8 + 2 * spacing() && !firstVis.isValid(); ++x) {
                    firstVis = indexAt(QPoint(x, midY));
                }
                if (firstVis.isValid() && viewport() && visualRect(firstVis).left() < spacing() &&
                    firstVis.row() + 1 < model()->rowCount()) {
                    const QModelIndex nextIdx = model()->index(firstVis.row() + 1, 0);
                    const QRect nr = visualRect(nextIdx);
                    if (nr.left() >= 0 && nr.right() <= viewport()->width()) {
                        firstVis = nextIdx;
                    }
                }
                if (!firstVis.isValid()) {
                    firstVis = model()->index(0, 0);
                }
                if (auto *sm = selectionModel()) {
                    sm->setCurrentIndex(firstVis, QItemSelectionModel::ClearAndSelect);
                } else {
                    setCurrentIndex(firstVis);
                }
            }
        }
        if (viewport()) viewport()->update();
    }

    void focusOutEvent(QFocusEvent *event) override {
        QListView::focusOutEvent(event);
        if (viewport()) viewport()->update();
    }

    void keyPressEvent(QKeyEvent *event) override {
        if ((event->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier &&
            (event->key() == Qt::Key_Space ||
             event->key() == Qt::Key_Return ||
             event->key() == Qt::Key_Enter)) {
            const QModelIndex idx = currentIndex();
            if (idx.isValid() && onKeyActivate) {
                onKeyActivate(idx);
                event->accept();
                return;
            }
        }
        QListView::keyPressEvent(event);
    }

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
    struct CachedThumb {
        QPixmap pixmap;
        quint64 epoch = 0;
    };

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
        rebuildKeyIndex();
        m_pathToRows.clear();
        endResetModel();
    }

    void updateDisplayFlags(bool showingNamed,
                            const QString &activeNamedTitle,
                            bool showMature) {
        m_showingNamed = showingNamed;
        m_activeNamedTitle = activeNamedTitle;
        m_showMature = showMature;
        if (!m_keys.isEmpty()) {
            Q_EMIT dataChanged(index(0), index(m_keys.size() - 1));
        }
    }

    int setActiveKey(const QString &newKey) {
        if (m_activeKey == newKey) {
            const auto rows = m_keyToRows.value(newKey);
            return rows.isEmpty() ? -1 : rows.first();
        }
        const QVector<int> oldRows = m_activeKey.isEmpty() ? QVector<int>{} : m_keyToRows.value(m_activeKey);
        m_activeKey = newKey;
        const QVector<int> newRows = m_activeKey.isEmpty() ? QVector<int>{} : m_keyToRows.value(m_activeKey);

        for (int r : oldRows) {
            if (r >= 0 && r < m_keys.size()) {
                const QModelIndex idx = index(r);
                Q_EMIT dataChanged(idx, idx, {ActiveRole});
            }
        }
        for (int r : newRows) {
            if (r >= 0 && r < m_keys.size() && !oldRows.contains(r)) {
                const QModelIndex idx = index(r);
                Q_EMIT dataChanged(idx, idx, {ActiveRole});
            }
        }
        return newRows.isEmpty() ? -1 : newRows.first();
    }

    int appendKey(const QString &key) {
        const int row = m_keys.size();
        beginInsertRows(QModelIndex(), row, row);
        m_keys.append(key);
        m_keyToRows[key].append(row);
        endInsertRows();
        return row;
    }

    void invalidateThumbCache() {
        ++m_cacheEpoch;
        m_failedPaths.clear();
        if (!m_keys.isEmpty()) {
            Q_EMIT dataChanged(index(0), index(m_keys.size() - 1), {Qt::DecorationRole});
        }
    }

    int removeAllKey(const QString &key) {
        if (key.isEmpty()) return 0;
        int removed = 0;
        for (int row = m_keys.size() - 1; row >= 0; --row) {
            if (m_keys.at(row) != key) continue;
            beginRemoveRows(QModelIndex(), row, row);
            m_keys.removeAt(row);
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
            ++removed;
        }
        if (removed > 0) {
            rebuildKeyIndex();
        }
        return removed;
    }

    const QStringList &keys() const {
        return m_keys;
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

    const QPixmap *cachedThumb(const QString &previewPath, bool *needsRefresh = nullptr) const {
        if (previewPath.isEmpty()) {
            if (needsRefresh) *needsRefresh = false;
            return nullptr;
        }
        const CachedThumb *entry = m_thumbCache.object(previewPath);
        if (!entry) {
            if (needsRefresh) *needsRefresh = true;
            return nullptr;
        }
        if (needsRefresh) {
            *needsRefresh = (entry->epoch < m_cacheEpoch);
        }
        return &entry->pixmap;
    }

    void requestThumb(const QString &previewPath, int row, qreal dpr) {
        if (previewPath.isEmpty() || m_failedPaths.contains(previewPath)) {
            return;
        }
        if (const CachedThumb *entry = m_thumbCache.object(previewPath)) {
            if (entry->epoch >= m_cacheEpoch) {
                return;
            }
        }
        auto &rows = m_pathToRows[previewPath];
        if (!rows.contains(row)) {
            rows.append(row);
        }
        if (m_pendingEpochs.value(previewPath, 0) >= m_cacheEpoch) {
            return;
        }
        const quint64 reqEpoch = m_cacheEpoch;
        m_pendingEpochs.insert(previewPath, reqEpoch);

        const int tw = qMax(42, qRound(42.0 * qBound(1.0, dpr, 2.0)));
        const int th = qMax(36, qRound(36.0 * qBound(1.0, dpr, 2.0)));
        const qreal safeDpr = qBound(1.0, dpr, 2.0);
        const auto alive = m_alive;
        QPointer<PlaylistThumbModel> guard(this);

        m_pool.start([alive, guard, reqEpoch, previewPath, tw, th, safeDpr]() {
            if (!alive->load(std::memory_order_acquire)) return;
            QImage img = decodeScaledThumb(previewPath, tw, th);
            if (!alive->load(std::memory_order_acquire)) return;
            QMetaObject::invokeMethod(guard, [alive, guard, reqEpoch, previewPath, img, safeDpr]() {
                if (!alive->load(std::memory_order_acquire) || !guard) return;
                guard->onThumbDecoded(reqEpoch, previewPath, img, safeDpr);
            }, Qt::QueuedConnection);
        });
    }

private:
    void rebuildKeyIndex() {
        m_keyToRows.clear();
        m_keyToRows.reserve(m_keys.size());
        for (int i = 0; i < m_keys.size(); ++i) {
            m_keyToRows[m_keys.at(i)].append(i);
        }
    }

    void onThumbDecoded(quint64 epoch, const QString &previewPath, const QImage &img, qreal dpr) {
        if (m_pendingEpochs.value(previewPath, 0) == epoch) {
            m_pendingEpochs.remove(previewPath);
        }
        if (epoch < m_cacheEpoch) {
            return;
        }
        if (img.isNull()) {
            m_thumbCache.remove(previewPath);
            m_failedPaths.insert(previewPath);
            const QVector<int> rows = m_pathToRows.take(previewPath);
            for (int r : rows) {
                if (r >= 0 && r < m_keys.size()) {
                    const QModelIndex idx = index(r);
                    Q_EMIT dataChanged(idx, idx, {Qt::DecorationRole});
                }
            }
            return;
        }
        auto *entry = new CachedThumb{QPixmap::fromImage(img), epoch};
        entry->pixmap.setDevicePixelRatio(dpr);
        m_thumbCache.insert(previewPath, entry);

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
    QHash<QString, QVector<int>> m_keyToRows;
    bool m_showingNamed = false;
    QString m_activeNamedTitle;
    bool m_showMature = false;
    QString m_activeKey;

    mutable QCache<QString, CachedThumb> m_thumbCache;
    quint64 m_cacheEpoch = 1;
    QHash<QString, quint64> m_pendingEpochs;
    QSet<QString> m_failedPaths;
    QHash<QString, QVector<int>> m_pathToRows;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic<bool>> m_alive;
};

class PlaylistThumbDelegate : public QStyledItemDelegate {
public:
    explicit PlaylistThumbDelegate(PlaylistThumbModel *model, QListView *view, QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
        , m_model(model)
        , m_view(view) {}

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
        const bool isFocused = opt.state.testFlag(QStyle::State_HasFocus) ||
                               (m_view && m_view->hasFocus() && m_view->currentIndex() == idx);
        const bool hideThumb = idx.data(HideThumbRole).toBool();

        QPainterPath clip;
        clip.addRoundedRect(r, 4.0, 4.0);
        p->fillPath(clip, (isActive || isFocused) ? QColor(0x1f, 0x24, 0x2e) : QColor(0x18, 0x1a, 0x1f));

        if (hideThumb) {
            p->setPen(QColor(0xd5, 0xdc, 0xe6));
            QFont f = opt.font;
            f.setPointSize(9);
            f.setBold(true);
            p->setFont(f);
            p->drawText(r, Qt::AlignCenter, idx.data(HiddenLabelRole).toString());
        } else {
            const QString previewPath = idx.data(PreviewPathRole).toString();
            bool needsRefresh = false;
            const QPixmap *pm = m_model ? m_model->cachedThumb(previewPath, &needsRefresh) : nullptr;
            if (pm && !pm->isNull()) {
                p->save();
                p->setClipPath(clip);
                p->drawPixmap(r.adjusted(1.0, 1.0, -1.0, -1.0).toRect(), *pm);
                p->restore();
                if (needsRefresh && m_model && !previewPath.isEmpty()) {
                    const qreal dpr = p->device() ? p->device()->devicePixelRatioF() : 1.0;
                    m_model->requestThumb(previewPath, idx.row(), dpr);
                }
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

        if (isFocused) {
            p->fillPath(clip, QColor(255, 255, 255, 22));
            p->setBrush(Qt::NoBrush);
            if (isActive) {
                p->setPen(QPen(QColor(0x3b, 0x82, 0xf6), 2.0));
                p->drawRoundedRect(r.adjusted(2.0, 2.0, -2.0, -2.0), 3.0, 3.0);
            } else {
                p->setPen(QPen(QColor(0x38, 0xbd, 0xf8), 1.5));
                p->drawRoundedRect(r.adjusted(2.0, 2.0, -2.0, -2.0), 3.0, 3.0);
            }
            p->setPen(QPen(QColor(0xf8, 0xfa, 0xfc), 2.0));
            p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
        } else if (isActive) {
            p->setPen(QPen(isHover ? QColor(0x93, 0xc5, 0xfd) : QColor(0x5b, 0x9b, 0xf8), 2.0));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
        } else {
            p->setPen(QPen(isHover ? QColor(0x5b, 0x9b, 0xf8) : QColor(0x2b, 0x2f, 0x38), 1.0));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
        }
        p->restore();
    }

private:
    PlaylistThumbModel *m_model = nullptr;
    QListView *m_view = nullptr;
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

    auto *thumbView = new HorizontalThumbListView(stripFrame);
    m_thumbView = thumbView;
    m_thumbView->setModel(m_thumbModel);
    m_thumbView->setItemDelegate(new PlaylistThumbDelegate(m_thumbModel, m_thumbView, m_thumbView));
    m_thumbView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_thumbView->hide();

    auto activateIndex = [this](const QModelIndex &idx) {
        if (!idx.isValid()) return;
        const WallpaperItem found = m_thumbModel->itemAt(idx.row());
        if (found.isValid()) {
            Q_EMIT itemActivated(found);
        }
    };
    thumbView->onKeyActivate = activateIndex;
    connect(m_thumbView, &QListView::clicked, this, activateIndex);
    connect(m_thumbView, &QListView::customContextMenuRequested, this, [this](const QPoint &pos) {
        if (m_renderedShowingNamed) return;
        const QModelIndex idx = m_thumbView->indexAt(pos);
        if (!idx.isValid()) return;
        const QString key = m_thumbModel->keyAt(idx.row());
        if (key.isEmpty()) return;
        m_manager->playlistConfigForScreen(m_screenName).items.removeAll(key);
        m_manager->saveConfig();
        m_thumbModel->removeAllKey(key);
        m_renderedKeys = m_thumbModel->keys();
        const bool empty = (m_thumbModel->rowCount() == 0);
        m_emptyHint->setVisible(empty);
        m_thumbView->setVisible(!empty);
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
        const QString newKey = active.isValid() ? active.storageKey() : QString();
        const bool activeChanged = (active.isValid() && newKey != m_activeItemKey);
        if (active.isValid()) {
            m_activeItemKey = newKey;
        }
        retranslateUi();
        refreshThumbnails(activeChanged);
    });
    connect(m_manager, &WallpaperManager::displayModeChanged, this, [this](DisplayMode) {
        retranslateUi();
        refreshThumbnails(false);
    });
    connect(m_manager, &WallpaperManager::hotkeysChanged, this, &PlaylistBar::retranslateUi);
    connect(m_manager, &WallpaperManager::activeWallpaperChanged, this, [this](const QString &scr, const WallpaperItem &item) {
        if (m_manager->isPlaylistSyncedAllScreens() || scr == m_screenName || m_screenName.isEmpty()) {
            const QString key = item.storageKey();
            if (key != m_activeItemKey) {
                m_activeItemKey = key;
                updateActiveHighlight(true);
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
    if (m_thumbModel) m_thumbModel->invalidateThumbCache();
    refreshThumbnails(false);
}

void PlaylistBar::setActiveScreenName(const QString &screenName) {
    if (m_screenName != screenName) {
        m_screenName = screenName;
        const WallpaperItem active = m_manager->activeWallpaper(m_screenName);
        m_activeItemKey = active.isValid() ? active.storageKey() : QString();
        retranslateUi();
        refreshThumbnails(false);
    }
}

void PlaylistBar::addItem(const WallpaperItem &item) {
    const QString key = item.storageKey();
    if (key.isEmpty()) return;
    PlaylistConfig &pc = m_manager->playlistConfigForScreen(m_screenName);
    if (!pc.items.contains(key)) {
        pc.items.append(key);
        m_manager->saveConfig();
        const bool showingNamed = !m_manager->activeNamedPlaylist(m_screenName).isEmpty() &&
                                  m_manager->config().playlist.savedPlaylists.contains(
                                      m_manager->activeNamedPlaylist(m_screenName));
        if (!showingNamed && !m_renderedShowingNamed && m_thumbModel &&
            m_renderedKeys.size() == m_thumbModel->rowCount() &&
            m_renderedKeys.size() + 1 == pc.items.size()) {
            const int newRow = m_thumbModel->appendKey(key);
            m_renderedKeys.append(key);
            m_emptyHint->setVisible(false);
            m_thumbView->setVisible(true);
            m_thumbView->doItemsLayout();
            m_thumbView->scrollTo(m_thumbModel->index(newRow), QAbstractItemView::EnsureVisible);
        } else {
            refreshThumbnails(false);
            if (!showingNamed && m_thumbModel && m_thumbModel->rowCount() > 0) {
                const int lastRow = m_thumbModel->rowCount() - 1;
                m_thumbView->scrollTo(m_thumbModel->index(lastRow), QAbstractItemView::EnsureVisible);
            }
        }
    }
}

void PlaylistBar::updateActiveHighlight(bool scrollToActive) {
    if (!m_thumbModel || !m_thumbView) return;
    const int activeRow = m_thumbModel->setActiveKey(m_activeItemKey);
    if (scrollToActive && activeRow >= 0 && m_thumbView->isVisible()) {
        m_thumbView->scrollTo(m_thumbModel->index(activeRow), QAbstractItemView::EnsureVisible);
    }
}

void PlaylistBar::refreshThumbnails(bool scrollToActive) {
    const QString activeNamed = m_manager->activeNamedPlaylist(m_screenName);
    const bool showingNamed = !activeNamed.isEmpty() &&
                              m_manager->config().playlist.savedPlaylists.contains(activeNamed);
    const QStringList keys = showingNamed
                                 ? m_manager->config().playlist.savedPlaylists.value(activeNamed)
                                 : m_manager->playlistConfigForScreen(m_screenName).items;
    const bool showMature = m_manager->config().filters.showMature;

    const bool sameKeys = (m_renderedKeys == keys && m_thumbModel->rowCount() == keys.size());
    const bool unchanged = (m_renderedLibraryRev == m_libraryRevision &&
                            m_renderedShowingNamed == showingNamed &&
                            m_renderedNamedTitle == activeNamed &&
                            m_renderedShowMature == showMature &&
                            sameKeys);
    if (unchanged) {
        updateActiveHighlight(scrollToActive);
        return;
    }

    const bool switchedList = (m_renderedShowingNamed != showingNamed) ||
                              (showingNamed && m_renderedNamedTitle != activeNamed);

    m_renderedLibraryRev = m_libraryRevision;
    m_renderedShowingNamed = showingNamed;
    m_renderedNamedTitle = activeNamed;
    m_renderedShowMature = showMature;

    if (showingNamed) {
        m_activeNamedBadge->setText(QStringLiteral("▶ %1").arg(activeNamed));
        m_activeNamedBadge->setToolTip(L("pl.active_named_hint").arg(activeNamed));
        m_activeNamedBadge->show();
    } else {
        m_activeNamedBadge->hide();
    }

    if (sameKeys && !switchedList) {
        // In-place update (e.g. 18+ filter toggled or library refreshed): preserves scroll & focus!
        m_thumbModel->updateDisplayFlags(showingNamed, activeNamed, showMature);
        updateActiveHighlight(scrollToActive);
        return;
    }

    const int prevScroll = m_thumbView->horizontalScrollBar()
                               ? m_thumbView->horizontalScrollBar()->value()
                               : 0;
    const int prevCurRow = m_thumbView->currentIndex().row();

    m_renderedKeys = keys;
    m_thumbModel->setEntries(keys, showingNamed, activeNamed, showMature, m_activeItemKey);

    const bool empty = keys.isEmpty();
    m_emptyHint->setVisible(empty);
    m_thumbView->setVisible(!empty);

    if (!empty) {
        const int activeRow = m_thumbModel->setActiveKey(m_activeItemKey);
        if ((scrollToActive || (switchedList && showingNamed)) && activeRow >= 0) {
            m_thumbView->scrollTo(m_thumbModel->index(activeRow), QAbstractItemView::EnsureVisible);
        } else if (!switchedList) {
            if (prevCurRow >= 0 && prevCurRow < keys.size()) {
                m_thumbView->setCurrentIndex(m_thumbModel->index(prevCurRow));
            }
            if (auto *hbar = m_thumbView->horizontalScrollBar()) {
                m_thumbView->doItemsLayout();
                hbar->setValue(qMin(prevScroll, hbar->maximum()));
            }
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
