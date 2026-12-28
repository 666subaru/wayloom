#include "WorkshopBrowser.h"
#include "core/HostEnv.h"
#include "core/I18n.h"
#include "ui/UiIcons.h"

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
#include <QSignalBlocker>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace wayloom {

namespace {
QString wsTypeLabel(WallpaperType t) {
    switch (t) {
    case WallpaperType::Video: return L("type.video");
    case WallpaperType::Web: return L("type.web");
    case WallpaperType::Scene: return L("type.scene");
    case WallpaperType::Application: return L("type.app");
    default: return L("type.other");
    }
}

QString wsAgeLabel(AgeRating r) {
    switch (r) {
    case AgeRating::Everyone: return L("age.everyone");
    case AgeRating::Questionable: return L("age.questionable");
    case AgeRating::Mature: return L("age.mature");
    case AgeRating::Unknown: return L("age.unknown");
    }
    return L("age.unknown");
}
} // namespace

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
    setToolTip(QStringLiteral("%1\n%2 • %3 • %4")
                   .arg(m_item.title,
                        wsTypeLabel(m_item.type),
                        formatFileSize(m_item.fileSizeBytes),
                        L("ws.subscribers").arg(I18n::instance().activeLocale().toString(m_item.subscriptions))));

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

    const qreal pressScale = 1.0 - 0.035 * m_pressProg;
    const QPointF center(width() * 0.5, height() * 0.5);
    p.translate(center);
    p.scale(pressScale, pressScale);
    p.translate(-center);

    const QRectF r = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    QPainterPath clip;
    clip.addRoundedRect(r, 6.0, 6.0);
    p.setClipPath(clip);

    if (!m_cover.isNull()) {
        const qreal zoom = 1.0 + 0.055 * m_hoverProg;
        const qreal dw = r.width() * zoom;
        const qreal dh = r.height() * zoom;
        const QRectF target(r.center().x() - dw * 0.5, r.center().y() - dh * 0.5, dw, dh);
        p.drawPixmap(target, m_cover, m_cover.rect());
    } else {
        p.fillRect(r, QColor(0x1b, 0x1e, 0x24));
        p.setPen(QColor(0x6b, 0x72, 0x80));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("…"));
    }

    if (m_hoverProg > 0.01) {
        p.fillRect(r, QColor(255, 255, 255, static_cast<int>(12 * m_hoverProg)));
    }

    const qreal barH = 38.0 + 3.0 * m_hoverProg;
    QLinearGradient grad(0, r.bottom() - barH - 14.0, 0, r.bottom());
    grad.setColorAt(0.0, QColor(12, 13, 16, 0));
    grad.setColorAt(0.5, QColor(14, 15, 19, 190));
    grad.setColorAt(1.0, QColor(12, 13, 16, 242));
    p.fillRect(QRectF(r.left(), r.bottom() - barH - 14.0, r.width(), barH + 16.0), grad);

    QFont titleFont = font();
    titleFont.setPointSize(9);
    titleFont.setWeight(QFont::DemiBold);
    p.setFont(titleFont);
    QFontMetrics fm(titleFont);
    const QString elided = fm.elidedText(m_item.title, Qt::ElideRight, static_cast<int>(r.width()) - 14);
    p.setPen(QColor(238, 241, 246));
    p.drawText(QRectF(r.left() + 8, r.bottom() - 24 - 1.0 * m_hoverProg, r.width() - 16, 20),
               Qt::AlignLeft | Qt::AlignVCenter, elided);

    // Top-left type badge (locale-aware uppercase)
    QFont tagFont = font();
    tagFont.setPointSize(7);
    tagFont.setBold(true);
    p.setFont(tagFont);
    const QString typeTxt = I18n::instance().toUpper(wsTypeLabel(m_item.type));
    QFontMetrics tfm(tagFont);
    const int tw = tfm.horizontalAdvance(typeTxt) + 10;
    const QRectF tagRect(r.left() + 6, r.top() + 6, tw, 16);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(16, 18, 22, 205));
    p.drawRoundedRect(tagRect, 4, 4);
    p.setPen(QColor(0xa8, 0xc7, 0xfa));
    p.drawText(tagRect, Qt::AlignCenter, typeTxt);

    // Top-right Installed badge or star rating
    if (m_installed) {
        const QString instTxt = QStringLiteral("✓ ") + I18n::instance().toUpper(L("ws.installed_badge"));
        const int iw = tfm.horizontalAdvance(instTxt) + 10;
        const QRectF instRect(r.right() - iw - 6, r.top() + 6, iw, 16);
        p.setBrush(QColor(22, 130, 74, 225));
        p.drawRoundedRect(instRect, 4, 4);
        p.setPen(Qt::white);
        p.drawText(instRect, Qt::AlignCenter, instTxt);
    } else if (m_item.starRating > 0) {
        const QString stars = QString(qBound(1, m_item.starRating, 5), QChar(0x2605));
        const int sw = tfm.horizontalAdvance(stars) + 8;
        const QRectF starRect(r.right() - sw - 6, r.top() + 6, sw, 16);
        p.setBrush(QColor(16, 18, 22, 205));
        p.drawRoundedRect(starRect, 4, 4);
        p.setPen(QColor(0xfb, 0xbf, 0x24));
        p.drawText(starRect, Qt::AlignCenter, stars);
    }

    p.setClipping(false);
    if (m_selected) {
        p.setPen(QPen(QColor(0x5b, 0x9b, 0xf8), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 6.0, 6.0);
    } else if (m_hoverProg > 0.01) {
        p.setPen(QPen(QColor(0x93, 0xc5, 0xfd, static_cast<int>(55 + 125 * m_hoverProg)), 1.3));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 6.0, 6.0);
    } else {
        p.setPen(QPen(QColor(0x26, 0x2a, 0x33), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 6.0, 6.0);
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
    filterBar->setStyleSheet(QStringLiteral("#WsFilterBar { background:#181a1f; border-bottom:1px solid #282c34; }"));
    auto *barLayout = new QHBoxLayout(filterBar);
    barLayout->setContentsMargins(10, 8, 10, 8);
    barLayout->setSpacing(6);

    m_searchEdit = new QLineEdit(filterBar);
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this]() { runQuery(1); });

    m_searchBtn = new QPushButton(filterBar);
    m_searchBtn->setIcon(UiIcons::icon(UiIcons::Name::Search, QColor(0xd5, 0xdb, 0xe5), 14));
    m_searchBtn->setIconSize(QSize(14, 14));
    connect(m_searchBtn, &QPushButton::clicked, this, [this]() { runQuery(1); });

    m_sortCombo = new QComboBox(filterBar);
    m_sortCombo->addItem(QString(), QStringLiteral("trend"));
    m_sortCombo->addItem(QString(), QStringLiteral("toprated"));
    m_sortCombo->addItem(QString(), QStringLiteral("totaluniquesubscribers"));
    m_sortCombo->addItem(QString(), QStringLiteral("mostrecent"));

    m_typeCombo = new QComboBox(filterBar);
    m_typeCombo->addItem(QString(), QString());
    m_typeCombo->addItem(QString(), QStringLiteral("Scene"));
    m_typeCombo->addItem(QString(), QStringLiteral("Video"));
    m_typeCombo->addItem(QString(), QStringLiteral("Web"));
    m_typeCombo->addItem(QString(), QStringLiteral("Application"));

    m_categoryCombo = new QComboBox(filterBar);
    const QStringList rawCats = {
        QString(),
        QStringLiteral("Abstract"), QStringLiteral("Animal"), QStringLiteral("Anime"),
        QStringLiteral("Cartoon"), QStringLiteral("CGI"), QStringLiteral("Cyberpunk"),
        QStringLiteral("Fantasy"), QStringLiteral("Game"), QStringLiteral("Girls"),
        QStringLiteral("Guys"), QStringLiteral("Landscape"), QStringLiteral("Medieval"),
        QStringLiteral("Memes"), QStringLiteral("MMD"), QStringLiteral("Music"),
        QStringLiteral("Nature"), QStringLiteral("Pixel art"), QStringLiteral("Relaxing"),
        QStringLiteral("Retro"), QStringLiteral("Sci-Fi"), QStringLiteral("Sports"),
        QStringLiteral("Technology"), QStringLiteral("Television"), QStringLiteral("Vehicle"),
        QStringLiteral("Unspecified")
    };
    for (const QString &cat : rawCats) {
        m_categoryCombo->addItem(cat, cat);
    }

    m_ageCombo = new QComboBox(filterBar);
    m_ageCombo->addItem(QString(), QStringLiteral("Everyone"));
    m_ageCombo->addItem(QString(), QStringLiteral("Questionable"));
    m_ageCombo->addItem(QString(), QStringLiteral("Mature"));
    m_ageCombo->addItem(QString(), QString());

    m_resCombo = new QComboBox(filterBar);
    m_resCombo->addItem(QString(), QString());
    m_resCombo->addItem(QStringLiteral("4K (3840x2160)"), QStringLiteral("3840 x 2160"));
    m_resCombo->addItem(QStringLiteral("1440p (2560x1440)"), QStringLiteral("2560 x 1440"));
    m_resCombo->addItem(QStringLiteral("1080p (1920x1080)"), QStringLiteral("1920 x 1080"));

    auto triggerFirstPage = [this]() {
        if (m_loaded) {
            runQuery(1);
        }
    };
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

    // Slim indeterminate progress bar for immediate visual loading feedback
    m_loadingBar = new QProgressBar(this);
    m_loadingBar->setFixedHeight(3);
    m_loadingBar->setTextVisible(false);
    m_loadingBar->setRange(0, 0);
    m_loadingBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background:#121316; border:none; }"
        "QProgressBar::chunk { background:#3b82f6; }"));
    m_loadingBar->hide();
    root->addWidget(m_loadingBar);

    // --- Split Body: Grid + Right Detail Panel ---
    auto *body = new QHBoxLayout();
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);

    auto *centerCol = new QWidget(this);
    auto *centerLay = new QVBoxLayout(centerCol);
    centerLay->setContentsMargins(0, 0, 0, 0);
    centerLay->setSpacing(0);

    m_centerStack = new QStackedWidget(centerCol);

    // Page 0: Centered status / loading / retry view
    m_statusPage = new QWidget(m_centerStack);
    m_statusPage->setObjectName(QStringLiteral("WsStatusPage"));
    m_statusPage->setStyleSheet(QStringLiteral("#WsStatusPage { background:#121316; }"));
    auto *stLay = new QVBoxLayout(m_statusPage);
    stLay->setAlignment(Qt::AlignCenter);
    stLay->setSpacing(12);

    m_statusLabel = new QLabel(m_statusPage);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setStyleSheet(QStringLiteral("color:#8f96a3; font-size:13px; padding:12px 32px;"));

    m_retryBtn = new QPushButton(m_statusPage);
    m_retryBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_retryBtn->setIcon(UiIcons::icon(UiIcons::Name::Refresh, Qt::white, 14));
    m_retryBtn->setIconSize(QSize(14, 14));
    m_retryBtn->setFixedWidth(150);
    m_retryBtn->hide();
    connect(m_retryBtn, &QPushButton::clicked, this, [this]() { runQuery(m_currentPage); });

    stLay->addWidget(m_statusLabel, 0, Qt::AlignCenter);
    stLay->addWidget(m_retryBtn, 0, Qt::AlignCenter);
    m_centerStack->addWidget(m_statusPage);

    // Page 1: Scrollable Workshop Grid
    m_gridScroll = new QScrollArea(m_centerStack);
    m_gridScroll->setWidgetResizable(true);
    m_gridScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_gridScroll->setStyleSheet(QStringLiteral("QScrollArea { background:#121316; border:none; }"));

    m_gridContainer = new QWidget(m_gridScroll);
    m_gridContainer->setStyleSheet(QStringLiteral("background:#121316;"));
    m_gridLayout = new QGridLayout(m_gridContainer);
    m_gridLayout->setContentsMargins(12, 12, 12, 12);
    m_gridLayout->setSpacing(10);
    m_gridLayout->setAlignment(Qt::AlignTop | Qt::AlignLeft);

    m_gridScroll->setWidget(m_gridContainer);
    m_centerStack->addWidget(m_gridScroll);

    centerLay->addWidget(m_centerStack, 1);

    m_paginationBar = new QWidget(centerCol);
    m_paginationBar->setFixedHeight(38);
    m_paginationBar->setStyleSheet(QStringLiteral("background:#16181d; border-top:1px solid #262a32;"));
    m_paginationLayout = new QHBoxLayout(m_paginationBar);
    m_paginationLayout->setContentsMargins(8, 4, 8, 4);
    m_paginationLayout->setSpacing(4);
    m_paginationLayout->setAlignment(Qt::AlignCenter);
    m_paginationBar->hide();
    centerLay->addWidget(m_paginationBar);

    body->addWidget(centerCol, 1);

    // Right Detail Pane
    auto *detailFrame = new QFrame(this);
    detailFrame->setObjectName(QStringLiteral("WsDetailPane"));
    detailFrame->setFixedWidth(342);
    detailFrame->setStyleSheet(QStringLiteral("#WsDetailPane { background:#181a1f; border-left:1px solid #282c34; }"));

    auto *detailScroll = new QScrollArea(detailFrame);
    detailScroll->setWidgetResizable(true);
    detailScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *detailInner = new QWidget(detailScroll);
    detailInner->setObjectName(QStringLiteral("WsDetailInner"));
    detailInner->setMaximumWidth(322);
    detailInner->setStyleSheet(QStringLiteral("#WsDetailInner { background:#181a1f; }"));

    auto *dLay = new QVBoxLayout(detailInner);
    dLay->setContentsMargins(12, 12, 12, 12);
    dLay->setSpacing(8);

    m_previewLabel = new QLabel(detailInner);
    m_previewLabel->setFixedSize(296, 172);
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setStyleSheet(QStringLiteral("background:#121316; border:1px solid #262a32; border-radius:6px; color:#6b7280;"));
    dLay->addWidget(m_previewLabel);

    m_titleLabel = new QLabel(detailInner);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size:15px; font-weight:700; color:#f1f4f9;"));
    dLay->addWidget(m_titleLabel);

    m_authorLabel = new QLabel(detailInner);
    m_authorLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#93c5fd;"));
    dLay->addWidget(m_authorLabel);

    m_statsLabel = new QLabel(detailInner);
    m_statsLabel->setWordWrap(true);
    m_statsLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#9aa1ad;"));
    dLay->addWidget(m_statsLabel);

    m_tagsLabel = new QLabel(detailInner);
    m_tagsLabel->setWordWrap(true);
    m_tagsLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#7eb6ff;"));
    dLay->addWidget(m_tagsLabel);

    m_primaryBtn = new QPushButton(detailInner);
    m_primaryBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_primaryBtn->setIconSize(QSize(15, 15));
    m_primaryBtn->setEnabled(false);
    connect(m_primaryBtn, &QPushButton::clicked, this, &WorkshopBrowser::onPrimaryActionClicked);
    dLay->addWidget(m_primaryBtn);

    m_webBtn = new QPushButton(detailInner);
    m_webBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_webBtn->setIcon(UiIcons::icon(UiIcons::Name::ExternalLink, QColor(0xc8, 0xd0, 0xdc), 14));
    m_webBtn->setIconSize(QSize(14, 14));
    m_webBtn->setEnabled(false);
    connect(m_webBtn, &QPushButton::clicked, this, &WorkshopBrowser::onOpenInWebBrowser);
    dLay->addWidget(m_webBtn);

    m_descLabel = new QLabel(detailInner);
    m_descLabel->setWordWrap(true);
    m_descLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#9aa1ad; padding-top:6px;"));
    dLay->addWidget(m_descLabel);

    dLay->addStretch(1);

    m_hintLabel = new QLabel(detailInner);
    m_hintLabel->setWordWrap(true);
    m_hintLabel->setStyleSheet(QStringLiteral(
        "background:#14171d; border:1px solid #262b36; border-radius:6px; padding:10px; color:#94a3b8; font-size:11px;"));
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
        m_loading = false;
        m_loaded = false; // Allow automatic retry next time tab is opened
        setLoadingState(false, err, true);
        Q_EMIT statusMessage(err);
    });

    m_resizeTimer = new QTimer(this);
    m_resizeTimer->setSingleShot(true);
    m_resizeTimer->setInterval(100);
    connect(m_resizeTimer, &QTimer::timeout, this, &WorkshopBrowser::rebuildGrid);

    retranslateUi();
}

void WorkshopBrowser::setLoadingState(bool loading, const QString &message, bool showRetry) {
    m_loading = loading;
    m_loadingBar->setVisible(loading);
    m_searchBtn->setEnabled(!loading);

    if (!message.isEmpty()) {
        m_statusLabel->setText(message);
        m_retryBtn->setVisible(showRetry);
        if (m_items.isEmpty() || showRetry) {
            m_centerStack->setCurrentWidget(m_statusPage);
            m_paginationBar->hide();
        }
    }
}

void WorkshopBrowser::retranslateUi() {
    QSignalBlocker b1(m_sortCombo), b2(m_typeCombo), b3(m_categoryCombo), b4(m_ageCombo), b5(m_resCombo);

    m_searchEdit->setPlaceholderText(L("ws.search_placeholder"));
    m_searchBtn->setText(L("btn.search"));
    m_retryBtn->setText(L("btn.retry"));
    m_webBtn->setText(L("ws.open_browser"));
    m_hintLabel->setText(L("ws.hint"));

    m_sortCombo->setItemText(0, L("ws.popular"));
    m_sortCombo->setItemText(1, L("ws.top_rated"));
    m_sortCombo->setItemText(2, L("ws.most_subscribed"));
    m_sortCombo->setItemText(3, L("ws.recent"));

    m_typeCombo->setItemText(0, L("ws.all_types"));
    m_typeCombo->setItemText(1, L("type.scene"));
    m_typeCombo->setItemText(2, L("type.video"));
    m_typeCombo->setItemText(3, L("type.web"));
    m_typeCombo->setItemText(4, L("type.app"));

    m_categoryCombo->setItemText(0, L("ws.all_categories"));
    for (int i = 1; i < m_categoryCombo->count(); ++i) {
        const QString raw = m_categoryCombo->itemData(i).toString();
        m_categoryCombo->setItemText(i, I18n::instance().translateTag(raw));
    }

    m_ageCombo->setItemText(0, L("age.everyone"));
    m_ageCombo->setItemText(1, L("age.questionable"));
    m_ageCombo->setItemText(2, L("age.mature"));
    m_ageCombo->setItemText(3, L("age.all"));

    m_resCombo->setItemText(0, L("ws.all_resolutions"));

    if (m_selected.isValid()) {
        updateDetailPane(m_selected);
    } else {
        m_previewLabel->setText(L("ws.select_hint"));
        m_titleLabel->setText(L("src.workshop"));
        m_primaryBtn->setText(L("ws.subscribe_steam").replace(QStringLiteral("&"), QStringLiteral("&&")));
        m_primaryBtn->setIcon(UiIcons::icon(UiIcons::Name::Download, Qt::white, 15));
    }
    if (!m_loaded && !m_loading) {
        m_statusLabel->setText(L("ws.loading"));
    }
}

void WorkshopBrowser::ensureLoaded() {
    if (!m_loaded && !m_loading) {
        m_loaded = true;
        runQuery(1);
    }
}

void WorkshopBrowser::applyExternalFilter(const WorkshopQuery &query) {
    {
        QSignalBlocker b1(m_searchEdit), b2(m_sortCombo), b3(m_typeCombo),
                       b4(m_categoryCombo), b5(m_ageCombo), b6(m_resCombo);
        m_searchEdit->setText(query.searchText);
        auto setComboData = [](QComboBox *cb, const QString &val) {
            const int idx = cb->findData(val);
            if (idx >= 0) cb->setCurrentIndex(idx);
        };
        if (!query.sort.isEmpty()) setComboData(m_sortCombo, query.sort);
        setComboData(m_typeCombo, query.typeTag);
        setComboData(m_categoryCombo, query.categoryTag);
        if (!query.ageTag.isEmpty()) setComboData(m_ageCombo, query.ageTag);
        setComboData(m_resCombo, query.resolutionTag);
    }
    m_loaded = true;
    runQuery(qMax(1, query.page));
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

    const QString msg = L("ws.loading_page").arg(m_currentPage);
    setLoadingState(true, msg, false);
    Q_EMIT statusMessage(msg);
    m_api->fetchBrowsePage(q);
}

void WorkshopBrowser::onPageLoaded(const QVector<WorkshopRemoteItem> &items,
                                   int currentPage,
                                   int totalPages,
                                   int totalCount) {
    m_loaded = true;
    m_loading = false;
    m_loadingBar->hide();
    m_searchBtn->setEnabled(true);

    m_items = items;
    m_currentPage = currentPage;
    m_totalPages = qMax(1, totalPages);
    m_totalCount = totalCount;

    m_gridScroll->verticalScrollBar()->setValue(0);
    rebuildGrid();
    if (!m_items.isEmpty()) {
        onTileClicked(m_items.first());
    }
    Q_EMIT statusMessage(L("ws.results_status")
                             .arg(I18n::instance().activeLocale().toString(m_totalCount))
                             .arg(m_currentPage)
                             .arg(m_totalPages));
}

void WorkshopBrowser::rebuildGrid() {
    for (WorkshopTile *t : m_tiles) {
        m_gridLayout->removeWidget(t);
        t->hide();
        t->setParent(nullptr);
        t->deleteLater();
    }
    m_tiles.clear();

    if (m_items.isEmpty()) {
        setLoadingState(false, L("ws.empty"), false);
        return;
    }

    m_centerStack->setCurrentWidget(m_gridScroll);
    const int vpW = m_gridScroll->viewport()->width();
    const int availW = qMax(360, (vpW > 200 ? vpW : width() - 342) - 36);
    m_lastViewportW = availW;
    constexpr int kSpacing = 10;
    const int cols = qMax(2, (availW + kSpacing) / 186);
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

    if (m_totalPages > 1) {
        m_paginationBar->show();
        auto addBtn = [&](const QString &txt, int page, bool active, bool enabled) {
            auto *b = new QPushButton(txt, m_paginationBar);
            b->setFixedHeight(26);
            b->setMinimumWidth(28);
            b->setEnabled(enabled);
            if (active) b->setObjectName(QStringLiteral("PrimaryBtn"));
            else b->setObjectName(QStringLiteral("GhostBtn"));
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
    } else {
        m_paginationBar->hide();
    }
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
    m_authorLabel->setText(item.author.isEmpty() ? QString() : L("ws.author").arg(item.author));

    const QString stars = item.starRating > 0
                              ? QString(qBound(1, item.starRating, 5), QChar(0x2605)) + QLatin1Char(' ')
                                    + QStringLiteral("(%1)").arg(L("ws.votes").arg(item.totalVotes))
                              : L("ws.new");
    m_statsLabel->setText(QStringLiteral("%1  •  %2  •  %3\n%4  •  %5")
                              .arg(wsTypeLabel(item.type),
                                   formatFileSize(item.fileSizeBytes),
                                   wsAgeLabel(item.ageRating),
                                   stars,
                                   L("ws.subscribers").arg(I18n::instance().activeLocale().toString(item.subscriptions))));

    if (!item.tags.isEmpty()) {
        QStringList locTags;
        for (const QString &t : item.tags) {
            locTags.append(I18n::instance().translateTag(t));
        }
        m_tagsLabel->setText(locTags.join(QStringLiteral("  •  ")));
        m_tagsLabel->show();
    } else {
        m_tagsLabel->hide();
    }

    m_descLabel->setText(item.description.left(340));

    const bool installed = m_installedIds.contains(item.id);
    m_primaryBtn->setEnabled(true);
    m_webBtn->setEnabled(true);
    m_primaryBtn->setText(installed ? L("btn.apply")
                                    : L("ws.subscribe_steam").replace(QStringLiteral("&"), QStringLiteral("&&")));
    m_primaryBtn->setIcon(UiIcons::icon(installed ? UiIcons::Name::Play : UiIcons::Name::Download, Qt::white, 15));

    const QString hdKey = QStringLiteral("hd_") + item.id;
    const QString thumbKey = QStringLiteral("thumb_") + item.id;
    QPixmap px = m_api->cachedImage(hdKey);
    if (px.isNull()) px = m_api->cachedImage(thumbKey);
    if (!px.isNull()) {
        onImageLoaded(hdKey, px);
    } else {
        m_previewLabel->setPixmap(QPixmap());
        m_previewLabel->setText(L("ws.loading"));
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
        Q_EMIT statusMessage(L("ws.opened_steam").arg(m_selected.id));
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
