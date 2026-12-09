#include "WorkshopBrowser.h"
#include "core/HostEnv.h"

#include "core/I18n.h"

#include <QDesktopServices>
#include <QEasingCurve>
#include <QFontMetrics>
#include <QFrame>
#include <QLinearGradient>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace wayloom {

// ================= WorkshopTile =================

WorkshopTile::WorkshopTile(const WorkshopRemoteItem &item, bool installed, int tileSize, QWidget *parent)
    : QWidget(parent)
    , m_item(item)
    , m_installed(installed)
    , m_hoverAnim(new QVariantAnimation(this))
    , m_pressAnim(new QVariantAnimation(this)) {
    setFixedSize(tileSize, tileSize);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
    setToolTip(QStringLiteral("%1\n%2 • %3 • %4 abone")
                   .arg(m_item.title,
                        wallpaperTypeToTr(m_item.type),
                        formatFileSize(m_item.fileSizeBytes))
                   .arg(m_item.subscriptions));

    m_hoverAnim->setDuration(150);
    m_hoverAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_hoverAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_hoverProg = v.toReal();
        update();
    });

    m_pressAnim->setDuration(90);
    m_pressAnim->setEasingCurve(QEasingCurve::OutQuad);
    connect(m_pressAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_pressProg = v.toReal();
        update();
    });
}

void WorkshopTile::setPixmap(const QPixmap &px) {
    if (px.isNull()) return;
    const QSize hiSize(240, 240);
    const QPixmap scaled = px.scaled(hiSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const int x = qMax(0, (scaled.width() - hiSize.width()) / 2);
    const int y = qMax(0, (scaled.height() - hiSize.height()) / 2);
    m_cover = scaled.copy(x, y, qMin(hiSize.width(), scaled.width()), qMin(hiSize.height(), scaled.height()));
    update();
}

void WorkshopTile::setSelected(bool selected) {
    if (m_selected != selected) {
        m_selected = selected;
        update();
    }
}

void WorkshopTile::setInstalled(bool installed) {
    if (m_installed != installed) {
        m_installed = installed;
        update();
    }
}

void WorkshopTile::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const qreal pressScale = 1.0 - 0.045 * m_pressProg;
    const QPointF center(width() * 0.5, height() * 0.5);
    p.translate(center);
    p.scale(pressScale, pressScale);
    p.translate(-center);

    const QRectF r = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    QPainterPath clip;
    clip.addRoundedRect(r, 5.0, 5.0);
    p.setClipPath(clip);

    if (!m_cover.isNull()) {
        const qreal zoom = 1.0 + 0.07 * m_hoverProg;
        const qreal dw = r.width() * zoom;
        const qreal dh = r.height() * zoom;
        const QRectF target(r.center().x() - dw * 0.5, r.center().y() - dh * 0.5, dw, dh);
        p.drawPixmap(target, m_cover, m_cover.rect());
    } else {
        p.fillRect(r, QColor(0x14, 0x1a, 0x24));
        p.setPen(QColor(0x52, 0x62, 0x77));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("…"));
    }

    if (m_hoverProg > 0.01) {
        p.fillRect(r, QColor(56, 189, 248, static_cast<int>(18 * m_hoverProg)));
    }

    const qreal barH = 38.0 + 4.0 * m_hoverProg;
    QLinearGradient grad(0, r.bottom() - barH - 12.0, 0, r.bottom());
    grad.setColorAt(0.0, QColor(8, 12, 18, 0));
    grad.setColorAt(0.45, QColor(10, 15, 22, 185));
    grad.setColorAt(1.0, QColor(8, 12, 18, 240));
    p.fillRect(QRectF(r.left(), r.bottom() - barH - 12.0, r.width(), barH + 14.0), grad);

    QFont titleFont = font();
    titleFont.setPointSize(9);
    titleFont.setWeight(QFont::DemiBold);
    p.setFont(titleFont);
    QFontMetrics fm(titleFont);
    const QString elided = fm.elidedText(m_item.title, Qt::ElideRight, static_cast<int>(r.width()) - 14);
    p.setPen(QColor(240, 246, 252));
    p.drawText(QRectF(r.left() + 7, r.bottom() - 24 - 1.5 * m_hoverProg, r.width() - 14, 20),
               Qt::AlignLeft | Qt::AlignVCenter, elided);

    // Top-left type badge
    QFont tagFont = font();
    tagFont.setPointSize(7);
    tagFont.setBold(true);
    p.setFont(tagFont);
    const QString typeTxt = wallpaperTypeToTr(m_item.type).toUpper();
    QFontMetrics tfm(tagFont);
    const int tw = tfm.horizontalAdvance(typeTxt) + 10;
    const QRectF tagRect(r.left() + 6, r.top() + 6, tw, 16);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(12, 17, 24, 195));
    p.drawRoundedRect(tagRect, 3, 3);
    p.setPen(QColor(0x7d, 0xd3, 0xfc));
    p.drawText(tagRect, Qt::AlignCenter, typeTxt);

    // Top-right Installed badge or star rating
    if (m_installed) {
        const QString instTxt = QStringLiteral("✓ YÜKLÜ");
        const int iw = tfm.horizontalAdvance(instTxt) + 10;
        const QRectF instRect(r.right() - iw - 6, r.top() + 6, iw, 16);
        p.setBrush(QColor(16, 125, 68, 225));
        p.drawRoundedRect(instRect, 3, 3);
        p.setPen(Qt::white);
        p.drawText(instRect, Qt::AlignCenter, instTxt);
    } else if (m_item.starRating > 0) {
        const QString stars = QString(qBound(1, m_item.starRating, 5), QChar(0x2605));
        const int sw = tfm.horizontalAdvance(stars) + 8;
        const QRectF starRect(r.right() - sw - 6, r.top() + 6, sw, 16);
        p.setBrush(QColor(12, 17, 24, 195));
        p.drawRoundedRect(starRect, 3, 3);
        p.setPen(QColor(0xfb, 0xbf, 0x24));
        p.drawText(starRect, Qt::AlignCenter, stars);
    }

    p.setClipping(false);
    if (m_selected) {
        p.setPen(QPen(QColor(0x38, 0xbd, 0xf8), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
    } else if (m_hoverProg > 0.01) {
        p.setPen(QPen(QColor(0x38, 0xbd, 0xf8, static_cast<int>(70 + 145 * m_hoverProg)), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 5.0, 5.0);
    } else {
        p.setPen(QPen(QColor(0x27, 0x30, 0x3d), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 5.0, 5.0);
    }
}

void WorkshopTile::enterEvent(QEnterEvent *event) {
    m_hoverAnim->stop();
    m_hoverAnim->setStartValue(m_hoverProg);
    m_hoverAnim->setEndValue(1.0);
    m_hoverAnim->start();
    QWidget::enterEvent(event);
}

void WorkshopTile::leaveEvent(QEvent *event) {
    m_hoverAnim->stop();
    m_hoverAnim->setStartValue(m_hoverProg);
    m_hoverAnim->setEndValue(0.0);
    m_hoverAnim->start();
    QWidget::leaveEvent(event);
}

void WorkshopTile::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        m_pressAnim->stop();
        m_pressAnim->setStartValue(m_pressProg);
        m_pressAnim->setEndValue(1.0);
        m_pressAnim->start();
        Q_EMIT clicked(m_item);
    }
    QWidget::mousePressEvent(event);
}

void WorkshopTile::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        m_pressAnim->stop();
        m_pressAnim->setStartValue(m_pressProg);
        m_pressAnim->setEndValue(0.0);
        m_pressAnim->start();
    }
    QWidget::mouseReleaseEvent(event);
}

void WorkshopTile::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        Q_EMIT doubleClicked(m_item);
    }
    QWidget::mouseDoubleClickEvent(event);
}

// ================= WorkshopBrowser =================

WorkshopBrowser::WorkshopBrowser(QWidget *parent)
    : QWidget(parent)
    , m_api(new WorkshopApiClient(this)) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // --- Top Native Filter Strip ---
    auto *filterBar = new QFrame(this);
    filterBar->setObjectName(QStringLiteral("WsFilterBar"));
    filterBar->setStyleSheet(QStringLiteral("#WsFilterBar { background:#151b24; border-bottom:1px solid #242f3e; }"));
    auto *barLayout = new QHBoxLayout(filterBar);
    barLayout->setContentsMargins(10, 8, 10, 8);
    barLayout->setSpacing(6);

    m_searchEdit = new QLineEdit(filterBar);
    m_searchEdit->setPlaceholderText(QStringLiteral("Steam Atölyesi'nde ara..."));
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this]() { runQuery(1); });

    m_searchBtn = new QPushButton(QStringLiteral("Ara"), filterBar);
    connect(m_searchBtn, &QPushButton::clicked, this, [this]() { runQuery(1); });

    m_sortCombo = new QComboBox(filterBar);
    m_sortCombo->addItem(QStringLiteral("Popüler (Haftalık)"), QStringLiteral("trend"));
    m_sortCombo->addItem(QStringLiteral("En Çok Puan Alanlar"), QStringLiteral("toprated"));
    m_sortCombo->addItem(QStringLiteral("En Çok Abone Olunan"), QStringLiteral("totaluniquesubscribers"));
    m_sortCombo->addItem(QStringLiteral("En Yeniler"), QStringLiteral("mostrecent"));

    m_typeCombo = new QComboBox(filterBar);
    m_typeCombo->addItem(QStringLiteral("Tüm Türler"), QString());
    m_typeCombo->addItem(QStringLiteral("Sahne"), QStringLiteral("Scene"));
    m_typeCombo->addItem(QStringLiteral("Video"), QStringLiteral("Video"));
    m_typeCombo->addItem(QStringLiteral("Web"), QStringLiteral("Web"));
    m_typeCombo->addItem(QStringLiteral("Uygulama"), QStringLiteral("Application"));

    m_categoryCombo = new QComboBox(filterBar);
    m_categoryCombo->addItem(QStringLiteral("Tüm Kategoriler"), QString());
    m_categoryCombo->addItem(QStringLiteral("Soyut"), QStringLiteral("Abstract"));
    m_categoryCombo->addItem(QStringLiteral("Hayvan"), QStringLiteral("Animal"));
    m_categoryCombo->addItem(QStringLiteral("Anime"), QStringLiteral("Anime"));
    m_categoryCombo->addItem(QStringLiteral("Çizgi Film"), QStringLiteral("Cartoon"));
    m_categoryCombo->addItem(QStringLiteral("CGI"), QStringLiteral("CGI"));
    m_categoryCombo->addItem(QStringLiteral("Cyberpunk"), QStringLiteral("Cyberpunk"));
    m_categoryCombo->addItem(QStringLiteral("Fantastik"), QStringLiteral("Fantasy"));
    m_categoryCombo->addItem(QStringLiteral("Oyun"), QStringLiteral("Game"));
    m_categoryCombo->addItem(QStringLiteral("Kızlar"), QStringLiteral("Girls"));
    m_categoryCombo->addItem(QStringLiteral("Erkekler"), QStringLiteral("Guys"));
    m_categoryCombo->addItem(QStringLiteral("Manzara"), QStringLiteral("Landscape"));
    m_categoryCombo->addItem(QStringLiteral("Orta Çağ"), QStringLiteral("Medieval"));
    m_categoryCombo->addItem(QStringLiteral("Mizah"), QStringLiteral("Memes"));
    m_categoryCombo->addItem(QStringLiteral("MMD"), QStringLiteral("MMD"));
    m_categoryCombo->addItem(QStringLiteral("Müzik"), QStringLiteral("Music"));
    m_categoryCombo->addItem(QStringLiteral("Doğa"), QStringLiteral("Nature"));
    m_categoryCombo->addItem(QStringLiteral("Piksel Sanatı"), QStringLiteral("Pixel art"));
    m_categoryCombo->addItem(QStringLiteral("Rahatlatıcı"), QStringLiteral("Relaxing"));
    m_categoryCombo->addItem(QStringLiteral("Retro"), QStringLiteral("Retro"));
    m_categoryCombo->addItem(QStringLiteral("Bilim Kurgu"), QStringLiteral("Sci-Fi"));
    m_categoryCombo->addItem(QStringLiteral("Spor"), QStringLiteral("Sports"));
    m_categoryCombo->addItem(QStringLiteral("Teknoloji"), QStringLiteral("Technology"));
    m_categoryCombo->addItem(QStringLiteral("Televizyon"), QStringLiteral("Television"));
    m_categoryCombo->addItem(QStringLiteral("Araba"), QStringLiteral("Vehicle"));
    m_categoryCombo->addItem(QStringLiteral("Belirtilmemiş"), QStringLiteral("Unspecified"));

    m_ageCombo = new QComboBox(filterBar);
    m_ageCombo->addItem(QStringLiteral("G - Tüm yaşlar"), QStringLiteral("Everyone"));
    m_ageCombo->addItem(QStringLiteral("PG13 - Şüpheli"), QStringLiteral("Questionable"));
    m_ageCombo->addItem(QStringLiteral("R - Yetişkin (18+)"), QStringLiteral("Mature"));
    m_ageCombo->addItem(QStringLiteral("Tüm Yaşlar"), QString());

    m_resCombo = new QComboBox(filterBar);
    m_resCombo->addItem(QStringLiteral("Tüm Çözünürlükler"), QString());
    m_resCombo->addItem(QStringLiteral("4K (3840x2160)"), QStringLiteral("3840 x 2160"));
    m_resCombo->addItem(QStringLiteral("1440p (2560x1440)"), QStringLiteral("2560 x 1440"));
    m_resCombo->addItem(QStringLiteral("1080p (1920x1080)"), QStringLiteral("1920 x 1080"));

    auto triggerFirstPage = [this]() { runQuery(1); };
    connect(m_sortCombo, &QComboBox::currentIndexChanged, this, triggerFirstPage);
    connect(m_typeCombo, &QComboBox::currentIndexChanged, this, triggerFirstPage);
    connect(m_categoryCombo, &QComboBox::currentIndexChanged, this, triggerFirstPage);
    connect(m_ageCombo, &QComboBox::currentIndexChanged, this, triggerFirstPage);
    connect(m_resCombo, &QComboBox::currentIndexChanged, this, triggerFirstPage);

    barLayout->addWidget(m_searchEdit, 1);
    barLayout->addWidget(m_searchBtn);
    barLayout->addWidget(m_sortCombo);
    barLayout->addWidget(m_typeCombo);
    barLayout->addWidget(m_categoryCombo);
    barLayout->addWidget(m_ageCombo);
    barLayout->addWidget(m_resCombo);
    root->addWidget(filterBar);

    // --- Split Body: Grid + Right Detail Panel ---
    auto *body = new QHBoxLayout();
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);

    auto *centerCol = new QWidget(this);
    auto *centerLay = new QVBoxLayout(centerCol);
    centerLay->setContentsMargins(0, 0, 0, 0);
    centerLay->setSpacing(0);

    m_gridScroll = new QScrollArea(centerCol);
    m_gridScroll->setWidgetResizable(true);
    m_gridScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_gridScroll->setStyleSheet(QStringLiteral("QScrollArea { background:#0e1218; border:none; }"));

    m_gridContainer = new QWidget(m_gridScroll);
    m_gridContainer->setStyleSheet(QStringLiteral("background:#0e1218;"));
    m_gridLayout = new QGridLayout(m_gridContainer);
    m_gridLayout->setContentsMargins(10, 10, 10, 10);
    m_gridLayout->setSpacing(8);
    m_gridLayout->setAlignment(Qt::AlignTop | Qt::AlignLeft);

    m_statusLabel = new QLabel(QStringLiteral("Steam Atölyesi yükleniyor..."), m_gridContainer);
    m_statusLabel->setStyleSheet(QStringLiteral("color:#8b9cb0; font-size:13px; padding:48px;"));
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_gridLayout->addWidget(m_statusLabel, 0, 0);

    m_gridScroll->setWidget(m_gridContainer);
    centerLay->addWidget(m_gridScroll, 1);

    m_paginationBar = new QWidget(centerCol);
    m_paginationBar->setFixedHeight(36);
    m_paginationBar->setStyleSheet(QStringLiteral("background:#11161d; border-top:1px solid #1f2835;"));
    m_paginationLayout = new QHBoxLayout(m_paginationBar);
    m_paginationLayout->setContentsMargins(8, 4, 8, 4);
    m_paginationLayout->setSpacing(4);
    m_paginationLayout->setAlignment(Qt::AlignCenter);
    centerLay->addWidget(m_paginationBar);

    body->addWidget(centerCol, 1);

    // Right Detail Pane
    auto *detailFrame = new QFrame(this);
    detailFrame->setObjectName(QStringLiteral("WsDetailPane"));
    detailFrame->setFixedWidth(338);
    detailFrame->setStyleSheet(QStringLiteral("#WsDetailPane { background:#151b23; border-left:1px solid #232d3b; }"));

    auto *detailScroll = new QScrollArea(detailFrame);
    detailScroll->setWidgetResizable(true);
    detailScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *detailInner = new QWidget(detailScroll);
    detailInner->setObjectName(QStringLiteral("WsDetailInner"));
    detailInner->setMaximumWidth(318);
    detailInner->setStyleSheet(QStringLiteral("#WsDetailInner { background:#151b23; }"));

    auto *dLay = new QVBoxLayout(detailInner);
    dLay->setContentsMargins(10, 10, 10, 10);
    dLay->setSpacing(8);

    m_previewLabel = new QLabel(QStringLiteral("Bir Atölye duvar kağıdı seçin"), detailInner);
    m_previewLabel->setFixedSize(294, 174);
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setStyleSheet(QStringLiteral("background:#0c1016; border:1px solid #263140; border-radius:4px; color:#64758a;"));
    dLay->addWidget(m_previewLabel);

    m_titleLabel = new QLabel(QStringLiteral("Steam Atölyesi"), detailInner);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size:15px; font-weight:700; color:#f1f5f9;"));
    dLay->addWidget(m_titleLabel);

    m_authorLabel = new QLabel(detailInner);
    m_authorLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#8ecae6;"));
    dLay->addWidget(m_authorLabel);

    m_statsLabel = new QLabel(detailInner);
    m_statsLabel->setWordWrap(true);
    m_statsLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#94a3b8;"));
    dLay->addWidget(m_statsLabel);

    m_tagsLabel = new QLabel(detailInner);
    m_tagsLabel->setWordWrap(true);
    m_tagsLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#38bdf8;"));
    dLay->addWidget(m_tagsLabel);

    m_primaryBtn = new QPushButton(detailInner);
    m_primaryBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_primaryBtn->setEnabled(false);
    connect(m_primaryBtn, &QPushButton::clicked, this, &WorkshopBrowser::onPrimaryActionClicked);
    dLay->addWidget(m_primaryBtn);

    m_webBtn = new QPushButton(QStringLiteral("Tarayıcıda Aç"), detailInner);
    m_webBtn->setEnabled(false);
    connect(m_webBtn, &QPushButton::clicked, this, &WorkshopBrowser::onOpenInWebBrowser);
    dLay->addWidget(m_webBtn);

    m_descLabel = new QLabel(detailInner);
    m_descLabel->setWordWrap(true);
    m_descLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#8b9cb0; padding-top:6px;"));
    dLay->addWidget(m_descLabel);

    dLay->addStretch(1);

    m_hintLabel = new QLabel(detailInner);
    m_hintLabel->setWordWrap(true);
    m_hintLabel->setStyleSheet(QStringLiteral(
        "background:#111924; border:1px solid #223447; border-radius:4px; padding:8px; color:#7db6d4; font-size:11px;"));
    dLay->addWidget(m_hintLabel);

    detailScroll->setWidget(detailInner);
    auto *dWrap = new QVBoxLayout(detailFrame);
    dWrap->setContentsMargins(0, 0, 0, 0);
    dWrap->addWidget(detailScroll);
    body->addWidget(detailFrame);

    root->addLayout(body, 1);

    connect(m_api, &WorkshopApiClient::pageLoaded, this, &WorkshopBrowser::onPageLoaded);
    connect(m_api, &WorkshopApiClient::imageLoaded, this, &WorkshopBrowser::onImageLoaded);
    connect(m_api, &WorkshopApiClient::errorOccurred, this, [this](const QString &err) {
        m_statusLabel->setText(err);
        m_statusLabel->show();
        Q_EMIT statusMessage(err);
    });

    m_resizeTimer = new QTimer(this);
    m_resizeTimer->setSingleShot(true);
    m_resizeTimer->setInterval(100);
    connect(m_resizeTimer, &QTimer::timeout, this, &WorkshopBrowser::rebuildGrid);

    retranslateUi();
}

void WorkshopBrowser::retranslateUi() {
    m_hintLabel->setText(L("ws.hint"));
    if (m_selected.isValid()) {
        updateDetailPane(m_selected);
    } else {
        m_primaryBtn->setText(L("ws.subscribe_steam").replace(QStringLiteral("&"), QStringLiteral("&&")));
    }
}

void WorkshopBrowser::ensureLoaded() {
    if (!m_loaded) {
        m_loaded = true;
        runQuery(1);
    }
}

void WorkshopBrowser::setInstalledIds(const QSet<QString> &ids) {
    m_installedIds = ids;
    for (WorkshopTile *tile : m_tiles) {
        tile->setInstalled(m_installedIds.contains(tile->item().id));
    }
    if (m_selected.isValid()) {
        updateDetailPane(m_selected);
    }
}

void WorkshopBrowser::runQuery(int page) {
    m_currentPage = qMax(1, page);
    WorkshopQuery q;
    q.searchText = m_searchEdit->text().trimmed();
    q.sort = m_sortCombo->currentData().toString();
    q.typeTag = m_typeCombo->currentData().toString();
    q.categoryTag = m_categoryCombo->currentData().toString();
    q.ageTag = m_ageCombo->currentData().toString();
    q.resolutionTag = m_resCombo->currentData().toString();
    q.page = m_currentPage;

    m_statusLabel->setText(QStringLiteral("Steam Atölyesi yükleniyor (Sayfa %1)...").arg(m_currentPage));
    m_statusLabel->show();
    m_api->fetchBrowsePage(q);
}

void WorkshopBrowser::onPageLoaded(const QVector<WorkshopRemoteItem> &items,
                                   int currentPage,
                                   int totalPages,
                                   int totalCount) {
    m_items = items;
    m_currentPage = currentPage;
    m_totalPages = qMax(1, totalPages);
    m_totalCount = totalCount;

    m_gridScroll->verticalScrollBar()->setValue(0);
    rebuildGrid();
    if (!m_items.isEmpty()) {
        onTileClicked(m_items.first());
    }
    Q_EMIT statusMessage(QStringLiteral("Atölye: %1 sonuç (Sayfa %2/%3)")
                             .arg(QLocale().toString(m_totalCount))
                             .arg(m_currentPage)
                             .arg(m_totalPages));
}

void WorkshopBrowser::rebuildGrid() {
    for (WorkshopTile *t : m_tiles) {
        m_gridLayout->removeWidget(t);
        t->deleteLater();
    }
    m_tiles.clear();
    m_gridLayout->removeWidget(m_statusLabel);

    if (m_items.isEmpty()) {
        m_statusLabel->setText(QStringLiteral("Bu filtrelere uygun Atölye duvar kağıdı bulunamadı."));
        m_statusLabel->show();
        m_gridLayout->addWidget(m_statusLabel, 0, 0);
        return;
    }

    m_statusLabel->hide();
    const int vpW = m_gridScroll->viewport()->width();
    const int availW = qMax(360, (vpW > 200 ? vpW : width() - 338) - 34);
    m_lastViewportW = availW;
    constexpr int kSpacing = 8;
    const int cols = qMax(2, (availW + kSpacing) / 184);
    const int tileSize = qBound(148, (availW - (cols - 1) * kSpacing) / cols, 236);

    for (int i = 0; i < m_items.size(); ++i) {
        const auto &item = m_items[i];
        const bool isInst = m_installedIds.contains(item.id);
        auto *tile = new WorkshopTile(item, isInst, tileSize, m_gridContainer);
        if (m_selected.isValid() && m_selected.id == item.id) {
            tile->setSelected(true);
        }

        const QString thumbKey = QStringLiteral("thumb_") + item.id;
        const QPixmap cached = m_api->cachedImage(thumbKey);
        if (!cached.isNull()) {
            tile->setPixmap(cached);
        } else if (!item.previewUrl.isEmpty()) {
            m_api->fetchImage(item.previewUrl, thumbKey, true);
        }

        connect(tile, &WorkshopTile::clicked, this, &WorkshopBrowser::onTileClicked);
        connect(tile, &WorkshopTile::doubleClicked, this, [this](const WorkshopRemoteItem &it) {
            onTileClicked(it);
            onPrimaryActionClicked();
        });

        m_gridLayout->addWidget(tile, i / cols, i % cols);
        m_tiles.append(tile);
    }

    // Pagination buttons
    while (QLayoutItem *child = m_paginationLayout->takeAt(0)) {
        if (child->widget()) child->widget()->deleteLater();
        delete child;
    }

    auto addBtn = [&](const QString &txt, int page, bool active, bool enabled) {
        auto *b = new QPushButton(txt, m_paginationBar);
        b->setFixedHeight(26);
        b->setMinimumWidth(28);
        b->setEnabled(enabled);
        if (active) b->setObjectName(QStringLiteral("PrimaryBtn"));
        connect(b, &QPushButton::clicked, this, [this, page]() { runQuery(page); });
        m_paginationLayout->addWidget(b);
    };

    addBtn(QStringLiteral("«"), qMax(1, m_currentPage - 1), false, m_currentPage > 1);
    const int startP = qMax(1, m_currentPage - 3);
    const int endP = qMin(m_totalPages, m_currentPage + 3);
    for (int p = startP; p <= endP; ++p) {
        addBtn(QString::number(p), p, p == m_currentPage, true);
    }
    addBtn(QStringLiteral("»"), qMin(m_totalPages, m_currentPage + 1), false, m_currentPage < m_totalPages);
}

void WorkshopBrowser::onImageLoaded(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey.startsWith(QLatin1String("thumb_"))) {
        const QString id = cacheKey.mid(6);
        for (WorkshopTile *tile : m_tiles) {
            if (tile->item().id == id) {
                tile->setPixmap(pixmap);
                break;
            }
        }
    }
    if (m_selected.isValid() && (cacheKey == QStringLiteral("hd_") + m_selected.id ||
                                 cacheKey == QStringLiteral("thumb_") + m_selected.id)) {
        const QPixmap scaled = pixmap.scaled(m_previewLabel->size(),
                                             Qt::KeepAspectRatioByExpanding,
                                             Qt::SmoothTransformation);
        const int x = qMax(0, (scaled.width() - m_previewLabel->width()) / 2);
        const int y = qMax(0, (scaled.height() - m_previewLabel->height()) / 2);
        m_previewLabel->setPixmap(scaled.copy(x, y,
                                              qMin(m_previewLabel->width(), scaled.width()),
                                              qMin(m_previewLabel->height(), scaled.height())));
    }
}

void WorkshopBrowser::onTileClicked(const WorkshopRemoteItem &item) {
    m_selected = item;
    for (WorkshopTile *tile : m_tiles) {
        tile->setSelected(tile->item().id == item.id);
    }
    updateDetailPane(item);
}

void WorkshopBrowser::updateDetailPane(const WorkshopRemoteItem &item) {
    m_titleLabel->setText(item.title);
    m_authorLabel->setText(item.author.isEmpty() ? QString() : QStringLiteral("Yapan: ") + item.author);

    const QString stars = item.starRating > 0
                              ? QString(qBound(1, item.starRating, 5), QChar(0x2605)) + QStringLiteral(" (%1 oy)").arg(item.totalVotes)
                              : QStringLiteral("Yeni");
    m_statsLabel->setText(QStringLiteral("%1  •  %2  •  %3\n%4  •  %5 abone")
                              .arg(wallpaperTypeToTr(item.type),
                                   formatFileSize(item.fileSizeBytes),
                                   ageRatingToTr(item.ageRating),
                                   stars,
                                   QLocale().toString(item.subscriptions)));

    if (!item.tags.isEmpty()) {
        m_tagsLabel->setText(item.tags.join(QStringLiteral("  •  ")));
        m_tagsLabel->show();
    } else {
        m_tagsLabel->hide();
    }

    m_descLabel->setText(item.description.left(340));

    const bool installed = m_installedIds.contains(item.id);
    m_primaryBtn->setEnabled(true);
    m_webBtn->setEnabled(true);
    m_primaryBtn->setText(installed ? QStringLiteral("▶ ") + L("btn.apply")
                                    : QStringLiteral("⬇ ") + L("ws.subscribe_steam").replace(QStringLiteral("&"), QStringLiteral("&&")));

    const QString hdKey = QStringLiteral("hd_") + item.id;
    const QString thumbKey = QStringLiteral("thumb_") + item.id;
    QPixmap px = m_api->cachedImage(hdKey);
    if (px.isNull()) px = m_api->cachedImage(thumbKey);
    if (!px.isNull()) {
        onImageLoaded(hdKey, px);
    } else {
        m_previewLabel->setPixmap(QPixmap());
        m_previewLabel->setText(QStringLiteral("Yükleniyor..."));
    }
    if (!item.previewUrl.isEmpty()) {
        m_api->fetchImage(item.previewUrl, hdKey, false);
    }
}

void WorkshopBrowser::onPrimaryActionClicked() {
    if (!m_selected.isValid()) return;
    static const QRegularExpression digitsOnly(QStringLiteral("^[0-9]+$"));
    if (!digitsOnly.match(m_selected.id).hasMatch()) return;

    if (m_installedIds.contains(m_selected.id)) {
        Q_EMIT applyInstalledRequested(m_selected.id);
    } else {
        openHostUrl(QUrl(QStringLiteral("steam://url/CommunityFilePage/") + m_selected.id));
        Q_EMIT statusMessage(QStringLiteral("Steam'de açıldı (#%1) — abone olunca otomatik kütüphaneye eklenecek.")
                                 .arg(m_selected.id));
    }
}

void WorkshopBrowser::onOpenInWebBrowser() {
    if (!m_selected.isValid()) return;
    static const QRegularExpression digitsOnly(QStringLiteral("^[0-9]+$"));
    if (!digitsOnly.match(m_selected.id).hasMatch()) return;
    openHostUrl(QUrl(QStringLiteral("https://steamcommunity.com/sharedfiles/filedetails/?id=") + m_selected.id));
}

void WorkshopBrowser::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (!m_items.isEmpty() && m_resizeTimer) {
        const int vpW = m_gridScroll->viewport()->width();
        if (qAbs(vpW - m_lastViewportW) > 12) {
            m_resizeTimer->start();
        }
    }
}

} // namespace wayloom
