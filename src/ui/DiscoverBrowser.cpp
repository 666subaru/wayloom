#include "DiscoverBrowser.h"

#include "core/HostEnv.h"
#include "core/I18n.h"
#include "ui/UiIcons.h"

#include <QFrame>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QUrl>

namespace wayloom {

DiscoverBrowser::DiscoverBrowser(QWidget *parent)
    : QWidget(parent) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Top Discover toolbar
    auto *topBar = new QFrame(this);
    topBar->setObjectName(QStringLiteral("DiscTopBar"));
    topBar->setStyleSheet(QStringLiteral("#DiscTopBar { background:#181a1f; border-bottom:1px solid #282c34; }"));
    auto *barLay = new QHBoxLayout(topBar);
    barLay->setContentsMargins(14, 8, 14, 8);
    barLay->setSpacing(8);

    auto *titleHdr = new QLabel(L("nav.discover"), topBar);
    titleHdr->setStyleSheet(QStringLiteral("font-size:14px; font-weight:700; color:#f1f4f9;"));
    barLay->addWidget(titleHdr);
    barLay->addStretch(1);

    m_ageCombo = new QComboBox(topBar);
    m_ageCombo->addItem(L("age.everyone"), QStringLiteral("Everyone"));
    m_ageCombo->addItem(L("age.questionable"), QStringLiteral("Questionable"));
    m_ageCombo->addItem(L("age.mature"), QStringLiteral("Mature"));
    m_ageCombo->addItem(L("age.all"), QString());
    connect(m_ageCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_loaded) {
            loadAllShelves();
        }
    });

    m_refreshBtn = new QPushButton(L("btn.refresh"), topBar);
    m_refreshBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_refreshBtn->setIcon(UiIcons::icon(UiIcons::Name::Refresh, QColor(0xc8, 0xd0, 0xdc), 14));
    m_refreshBtn->setIconSize(QSize(14, 14));
    connect(m_refreshBtn, &QPushButton::clicked, this, [this]() { loadAllShelves(); });

    barLay->addWidget(m_ageCombo);
    barLay->addWidget(m_refreshBtn);
    root->addWidget(topBar);

    m_loadingBar = new QProgressBar(this);
    m_loadingBar->setFixedHeight(3);
    m_loadingBar->setTextVisible(false);
    m_loadingBar->setRange(0, 0);
    m_loadingBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background:#121316; border:none; }"
        "QProgressBar::chunk { background:#3b82f6; }"));
    m_loadingBar->hide();
    root->addWidget(m_loadingBar);

    // Scrollable vertical list of horizontal shelves
    auto *outerScroll = new QScrollArea(this);
    outerScroll->setWidgetResizable(true);
    outerScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outerScroll->setStyleSheet(QStringLiteral("QScrollArea { background:#121316; border:none; }"));

    auto *body = new QWidget(outerScroll);
    body->setStyleSheet(QStringLiteral("background:#121316;"));
    auto *bodyLay = new QVBoxLayout(body);
    bodyLay->setContentsMargins(16, 14, 16, 20);
    bodyLay->setSpacing(18);

    struct ShelfDef {
        QString titleKey;
        QString sort;
        QString resTag;
    };
    const QVector<ShelfDef> defs = {
        {QStringLiteral("disc.recent_rec"), QStringLiteral("toprated"), QString()},
        {QStringLiteral("disc.trending"),   QStringLiteral("trend"),    QString()},
        {QStringLiteral("disc.most_sub"),   QStringLiteral("totaluniquesubscribers"), QString()},
        {QStringLiteral("disc.uhd"),        QStringLiteral("trend"),    QStringLiteral("3840 x 2160")},
    };

    m_shelves.resize(defs.size());
    for (int i = 0; i < defs.size(); ++i) {
        Shelf &sh = m_shelves[i];
        sh.titleKey = defs[i].titleKey;
        sh.query.sort = defs[i].sort;
        sh.query.resolutionTag = defs[i].resTag;
        sh.query.ageTag = QStringLiteral("Everyone");
        sh.api = new WorkshopApiClient(this);

        auto *secHeader = new QHBoxLayout();
        secHeader->setContentsMargins(0, 0, 0, 2);
        sh.titleLbl = new QLabel(body);
        sh.titleLbl->setStyleSheet(QStringLiteral("font-size:14px; font-weight:700; color:#eceff4;"));
        sh.moreBtn = new QPushButton(body);
        sh.moreBtn->setObjectName(QStringLiteral("GhostBtn"));
        sh.moreBtn->setStyleSheet(QStringLiteral(
            "QPushButton { background:transparent; border:none; color:#7eb6ff; font-size:12px; font-weight:600; padding:4px 8px; }"
            "QPushButton:hover { color:#bfdbfe; background:#1e232e; border-radius:4px; }"));
        connect(sh.moreBtn, &QPushButton::clicked, this, [this, i]() {
            WorkshopQuery q = m_shelves[i].query;
            q.ageTag = m_ageCombo->currentData().toString();
            Q_EMIT seeMoreRequested(q);
        });
        secHeader->addWidget(sh.titleLbl);
        secHeader->addStretch(1);
        secHeader->addWidget(sh.moreBtn);
        bodyLay->addLayout(secHeader);

        auto *rowScroll = new QScrollArea(body);
        rowScroll->setWidgetResizable(true);
        rowScroll->setFixedHeight(192);
        rowScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        rowScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        rowScroll->setStyleSheet(QStringLiteral("QScrollArea { background:transparent; border:none; }"));

        auto *rowWidget = new QWidget(rowScroll);
        rowWidget->setStyleSheet(QStringLiteral("background:transparent;"));
        sh.rowLayout = new QHBoxLayout(rowWidget);
        sh.rowLayout->setContentsMargins(0, 2, 0, 6);
        sh.rowLayout->setSpacing(10);
        sh.rowLayout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

        sh.placeholderLbl = new QLabel(L("disc.loading"), rowWidget);
        sh.placeholderLbl->setStyleSheet(QStringLiteral("color:#6b7280; font-size:12px; padding:12px;"));
        sh.rowLayout->addWidget(sh.placeholderLbl);

        rowScroll->setWidget(rowWidget);
        bodyLay->addWidget(rowScroll);

        connect(sh.api, &WorkshopApiClient::pageLoaded, this,
                [this, i](const QVector<WorkshopRemoteItem> &items, int, int, int) {
                    populateShelf(i, items);
                    if (--m_pendingShelves <= 0) {
                        m_pendingShelves = 0;
                        m_loadingBar->hide();
                    }
                });
        connect(sh.api, &WorkshopApiClient::imageLoaded, this,
                [this, i](const QString &cacheKey, const QPixmap &px) {
                    if (!cacheKey.startsWith(QLatin1String("disc_"))) return;
                    const QString id = cacheKey.mid(5);
                    for (WorkshopTile *tile : m_shelves[i].tiles) {
                        if (tile->item().id == id) {
                            tile->setPixmap(px);
                            break;
                        }
                    }
                });
        connect(sh.api, &WorkshopApiClient::errorOccurred, this,
                [this, i](const QString &err) {
                    if (m_shelves[i].placeholderLbl) {
                        m_shelves[i].placeholderLbl->setText(err);
                        m_shelves[i].placeholderLbl->show();
                    }
                    if (--m_pendingShelves <= 0) {
                        m_pendingShelves = 0;
                        m_loadingBar->hide();
                    }
                });
    }

    bodyLay->addStretch(1);
    outerScroll->setWidget(body);
    root->addWidget(outerScroll, 1);

    retranslateUi();
}

void DiscoverBrowser::retranslateUi() {
    QSignalBlocker b(m_ageCombo);
    m_ageCombo->setItemText(0, L("age.everyone"));
    m_ageCombo->setItemText(1, L("age.questionable"));
    m_ageCombo->setItemText(2, L("age.mature"));
    m_ageCombo->setItemText(3, L("age.all"));
    m_refreshBtn->setText(L("btn.refresh"));
    for (Shelf &sh : m_shelves) {
        sh.titleLbl->setText(I18n::instance().t(sh.titleKey));
        sh.moreBtn->setText(L("disc.see_more") + QStringLiteral(" →"));
    }
}

void DiscoverBrowser::ensureLoaded() {
    if (!m_loaded) {
        m_loaded = true;
        loadAllShelves();
    }
}

void DiscoverBrowser::setInstalledIds(const QSet<QString> &ids) {
    m_installedIds = ids;
    for (Shelf &sh : m_shelves) {
        for (WorkshopTile *tile : sh.tiles) {
            tile->setInstalled(m_installedIds.contains(tile->item().id));
        }
    }
}

void DiscoverBrowser::loadAllShelves() {
    m_pendingShelves = m_shelves.size();
    m_loadingBar->show();
    const QString ageTag = m_ageCombo->currentData().toString();
    for (Shelf &sh : m_shelves) {
        sh.query.ageTag = ageTag;
        sh.query.page = 1;
        sh.api->fetchBrowsePage(sh.query);
    }
}

void DiscoverBrowser::populateShelf(int shelfIdx, const QVector<WorkshopRemoteItem> &items) {
    if (shelfIdx < 0 || shelfIdx >= m_shelves.size()) return;
    Shelf &sh = m_shelves[shelfIdx];

    for (WorkshopTile *t : sh.tiles) {
        sh.rowLayout->removeWidget(t);
        t->deleteLater();
    }
    sh.tiles.clear();

    if (items.isEmpty()) {
        sh.placeholderLbl->setText(L("ws.empty"));
        sh.placeholderLbl->show();
        return;
    }
    sh.placeholderLbl->hide();

    const int count = qMin(items.size(), 16);
    for (int j = 0; j < count; ++j) {
        const auto &item = items[j];
        const bool isInst = m_installedIds.contains(item.id);
        auto *tile = new WorkshopTile(item, isInst, 166, sh.rowLayout->parentWidget());

        const QString thumbKey = QStringLiteral("disc_") + item.id;
        const QPixmap cached = sh.api->cachedImage(thumbKey);
        if (!cached.isNull()) {
            tile->setPixmap(cached);
        } else if (!item.previewUrl.isEmpty()) {
            sh.api->fetchImage(item.previewUrl, thumbKey, true);
        }

        connect(tile, &WorkshopTile::clicked, this, [this](const WorkshopRemoteItem &it) {
            static const QRegularExpression digitsOnly(QStringLiteral("^[0-9]+$"));
            if (!digitsOnly.match(it.id).hasMatch()) return;
            if (m_installedIds.contains(it.id)) {
                Q_EMIT applyInstalledRequested(it.id);
            } else {
                openHostUrl(QUrl(QStringLiteral("steam://url/CommunityFilePage/") + it.id));
                Q_EMIT statusMessage(L("ws.opened_steam").arg(it.id));
            }
        });

        sh.rowLayout->addWidget(tile);
        sh.tiles.append(tile);
    }
}

} // namespace wayloom
