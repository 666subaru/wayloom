#include "WallpaperCard.h"
#include "core/I18n.h"
#include "ui/UiIcons.h"

#include <QContextMenuEvent>
#include <QEasingCurve>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHash>
#include <QLinearGradient>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

namespace wayloom {

namespace {
QHash<QString, QPixmap> &thumbCache() {
    static QHash<QString, QPixmap> cache;
    return cache;
}

QString localizedTypeName(WallpaperType t) {
    switch (t) {
    case WallpaperType::Video: return L("type.video");
    case WallpaperType::Web: return L("type.web");
    case WallpaperType::Scene: return L("type.scene");
    case WallpaperType::Application: return L("type.app");
    default: return L("type.other");
    }
}

QString localizedAgeName(AgeRating r) {
    switch (r) {
    case AgeRating::Everyone: return L("age.everyone");
    case AgeRating::Questionable: return L("age.questionable");
    case AgeRating::Mature: return L("age.mature");
    case AgeRating::Unknown: return L("age.unknown");
    }
    return L("age.unknown");
}
} // namespace

WallpaperCard::WallpaperCard(const WallpaperItem &item, bool favorite, int tileSize, QWidget *parent)
    : QWidget(parent)
    , m_item(item)
    , m_favorite(favorite)
    , m_hoverAnim(new QVariantAnimation(this))
    , m_pressAnim(new QVariantAnimation(this)) {
    setFixedSize(tileSize, tileSize);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
    QString tip = QStringLiteral("%1\n%2 • %3 • %4")
                      .arg(m_item.title,
                           localizedTypeName(m_item.type),
                           localizedAgeName(m_item.ageRating),
                           formatFileSize(m_item.sizeBytes));
    if (m_item.ageRating == AgeRating::Unknown) {
        tip += QLatin1Char('\n') + L("age.unknown_hint");
    } else if (m_item.ageRatingOverridden) {
        tip += QStringLiteral(" (%1)").arg(L("age.manual_tag"));
    }
    setToolTip(tip);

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

    if (!m_item.previewPath.isEmpty()) {
        auto &cache = thumbCache();
        auto it = cache.find(m_item.previewPath);
        if (it != cache.end()) {
            m_cover = it.value();
        } else if (QFileInfo::exists(m_item.previewPath)) {
            QPixmap raw(m_item.previewPath);
            if (!raw.isNull()) {
                const QSize hiSize(240, 240);
                const QPixmap scaled = raw.scaled(hiSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                const int x = qMax(0, (scaled.width() - hiSize.width()) / 2);
                const int y = qMax(0, (scaled.height() - hiSize.height()) / 2);
                m_cover = scaled.copy(x, y, qMin(hiSize.width(), scaled.width()), qMin(hiSize.height(), scaled.height()));
                cache.insert(m_item.previewPath, m_cover);
            }
        }
    }
}

void WallpaperCard::setSelected(bool selected) {
    if (m_selected != selected) {
        m_selected = selected;
        update();
    }
}

void WallpaperCard::setFavorite(bool favorite) {
    if (m_favorite != favorite) {
        m_favorite = favorite;
        update();
    }
}

void WallpaperCard::setHotkeyText(const QString &hotkeyText) {
    if (m_hotkeyText != hotkeyText) {
        m_hotkeyText = hotkeyText;
        update();
    }
}

void WallpaperCard::paintEvent(QPaintEvent *) {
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
        QFont f = font();
        f.setPointSize(10);
        f.setBold(true);
        p.setFont(f);
        p.drawText(r, Qt::AlignCenter, I18n::instance().toUpper(localizedTypeName(m_item.type)));
    }

    if (m_hoverProg > 0.01) {
        p.fillRect(r, QColor(255, 255, 255, static_cast<int>(12 * m_hoverProg)));
    }

    // Smooth bottom gradient for crisp title legibility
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

    // Subtle centered play indicator on hover
    if (m_hoverProg > 0.05) {
        const qreal radius = 15.0 + 1.5 * m_hoverProg;
        const QPointF c(r.center().x(), r.center().y() - 6.0);
        p.setPen(QPen(QColor(255, 255, 255, static_cast<int>(140 * m_hoverProg)), 1.2));
        p.setBrush(QColor(18, 20, 26, static_cast<int>(165 * m_hoverProg)));
        p.drawEllipse(c, radius, radius);

        QPainterPath tri;
        tri.moveTo(c.x() - 4.0, c.y() - 6.0);
        tri.lineTo(c.x() + 7.0, c.y());
        tri.lineTo(c.x() - 4.0, c.y() + 6.0);
        tri.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(248, 250, 252, static_cast<int>(235 * m_hoverProg)));
        p.drawPath(tri);
    }

    // Top-left muted type badge (locale-aware uppercase!)
    QFont tagFont = font();
    tagFont.setPointSize(7);
    tagFont.setBold(true);
    p.setFont(tagFont);
    const QString typeTxt = I18n::instance().toUpper(localizedTypeName(m_item.type));
    QFontMetrics tfm(tagFont);
    const int tw = tfm.horizontalAdvance(typeTxt) + 10;
    const QRectF tagRect(r.left() + 6, r.top() + 6, tw, 16);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(16, 18, 22, 205));
    p.drawRoundedRect(tagRect, 4, 4);

    QColor tagTextColor(0xd5, 0xdc, 0xe6);
    if (m_item.type == WallpaperType::Scene) tagTextColor = QColor(0xa8, 0xc7, 0xfa);
    else if (m_item.type == WallpaperType::Web) tagTextColor = QColor(0x86, 0xef, 0xac);
    else if (m_item.type == WallpaperType::Application) tagTextColor = QColor(0xfc, 0xd3, 0x4d);
    p.setPen(tagTextColor);
    p.drawText(tagRect, Qt::AlignCenter, typeTxt);

    // Subtle keycap badge right below the type pill when a hotkey is assigned
    if (!m_hotkeyText.isEmpty()) {
        const QString hkElided = tfm.elidedText(m_hotkeyText, Qt::ElideRight, qMax(40, static_cast<int>(r.width()) - 24));
        const int kw = tfm.horizontalAdvance(hkElided) + 12;
        const QRectF hkRect(r.left() + 6, r.top() + 25, kw, 16);
        p.setPen(QPen(QColor(0x5b, 0x9b, 0xf8, 190), 1.0));
        p.setBrush(QColor(18, 28, 46, 220));
        p.drawRoundedRect(hkRect, 4, 4);
        p.setPen(QColor(0xbf, 0xdb, 0xfe));
        p.drawText(hkRect, Qt::AlignCenter, hkElided);
    }

    // Top-right favorite star / 18+ / customizable indicator
    qreal rightX = r.right() - 6;
    if (m_favorite) {
        const QRectF starRect(rightX - 18, r.top() + 6, 18, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(16, 18, 22, 205));
        p.drawRoundedRect(starRect, 4, 4);
        p.setPen(QColor(0xfb, 0xbf, 0x24));
        p.drawText(starRect, Qt::AlignCenter, QStringLiteral("★"));
        rightX -= 22;
    }
    if (m_item.ageRating == AgeRating::Mature) {
        const QRectF r18Rect(rightX - 24, r.top() + 6, 24, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(153, 27, 27, 225));
        p.drawRoundedRect(r18Rect, 4, 4);
        p.setPen(Qt::white);
        p.drawText(r18Rect, Qt::AlignCenter, QStringLiteral("18+"));
        rightX -= 28;
    } else if (m_item.ageRating == AgeRating::Unknown) {
        const QString unkTxt = L("age.badge_unknown");
        const int uw = qMax(26, tfm.horizontalAdvance(unkTxt) + 10);
        const QRectF unkRect(rightX - uw, r.top() + 6, uw, 16);
        p.setPen(QPen(QColor(0xf5, 0x9e, 0x0b, 220), 1.0));
        p.setBrush(QColor(146, 64, 14, 232));
        p.drawRoundedRect(unkRect, 4, 4);
        p.setPen(QColor(0xfe, 0xf3, 0xc7));
        p.drawText(unkRect, Qt::AlignCenter, unkTxt);
        rightX -= (uw + 4);
    }
    if (!m_item.properties.isEmpty()) {
        const QRectF gearRect(rightX - 16, r.top() + 6, 16, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(16, 18, 22, 205));
        p.drawRoundedRect(gearRect, 4, 4);
        p.setPen(QColor(0x9a, 0xa5, 0xb6));
        p.drawText(gearRect, Qt::AlignCenter, QStringLiteral("⚙"));
    }

    // Subtle neutral / cobalt selection ring
    p.setClipping(false);
    if (m_selected) {
        p.setPen(QPen(QColor(0x5b, 0x9b, 0xf8), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 6.0, 6.0);
    } else if (m_hoverProg > 0.01) {
        QColor hoverBorder(0x93, 0xc5, 0xfd, static_cast<int>(55 + 125 * m_hoverProg));
        p.setPen(QPen(hoverBorder, 1.3));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 6.0, 6.0);
    } else {
        p.setPen(QPen(QColor(0x26, 0x2a, 0x33), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 6.0, 6.0);
    }
}

void WallpaperCard::enterEvent(QEnterEvent *event) {
    m_hovered = true;
    m_hoverAnim->stop();
    m_hoverAnim->setStartValue(m_hoverProg);
    m_hoverAnim->setEndValue(1.0);
    m_hoverAnim->start();
    QWidget::enterEvent(event);
}

void WallpaperCard::leaveEvent(QEvent *event) {
    m_hovered = false;
    m_hoverAnim->stop();
    m_hoverAnim->setStartValue(m_hoverProg);
    m_hoverAnim->setEndValue(0.0);
    m_hoverAnim->start();
    QWidget::leaveEvent(event);
}

void WallpaperCard::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        m_pressAnim->stop();
        m_pressAnim->setStartValue(m_pressProg);
        m_pressAnim->setEndValue(1.0);
        m_pressAnim->start();
        Q_EMIT clicked(m_item);
    }
    QWidget::mousePressEvent(event);
}

void WallpaperCard::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        m_pressAnim->stop();
        m_pressAnim->setStartValue(m_pressProg);
        m_pressAnim->setEndValue(0.0);
        m_pressAnim->start();
    }
    QWidget::mouseReleaseEvent(event);
}

void WallpaperCard::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        Q_EMIT doubleClicked(m_item);
    }
    QWidget::mouseDoubleClickEvent(event);
}

void WallpaperCard::contextMenuEvent(QContextMenuEvent *event) {
    QMenu menu(this);
    const QString menuStyle = QStringLiteral(
        "QMenu { background:#1e2128; border:1px solid #2e333e; border-radius:6px; padding:4px; color:#e5e9f0; }"
        "QMenu::item { padding:6px 20px 6px 12px; border-radius:4px; }"
        "QMenu::item:selected { background:#2c3548; color:#ffffff; }"
        "QMenu::item:disabled { color:#6b7280; }"
        "QMenu::separator { height:1px; background:#2b303b; margin:4px 8px; }"
    );
    menu.setStyleSheet(menuStyle);

    const QColor ink(0xd2, 0xd9, 0xe5);
    const QColor accent(0x60, 0xa5, 0xfa);
    const QColor starGold(0xfb, 0xbf, 0x24);

    auto *applyAct = menu.addAction(UiIcons::icon(UiIcons::Name::Play, accent, 14), L("btn.apply"));
    auto *plAct = menu.addAction(UiIcons::icon(UiIcons::Name::Plus, ink, 14), L("pl.add"));
    auto *favAct = menu.addAction(
        UiIcons::icon(m_favorite ? UiIcons::Name::StarFilled : UiIcons::Name::StarOutline,
                      m_favorite ? starGold : ink, 14),
        m_favorite ? L("btn.fav_rem") : L("btn.fav_add"));

    menu.addSeparator();

    bool isWorkshopDigits = (m_item.source == WallpaperSource::SteamWorkshop && !m_item.id.isEmpty());
    if (isWorkshopDigits) {
        for (const QChar c : m_item.id) {
            if (!c.isDigit()) { isWorkshopDigits = false; break; }
        }
    }
    QAction *wsAct = nullptr;
    if (isWorkshopDigits) {
        wsAct = menu.addAction(UiIcons::icon(UiIcons::Name::ExternalLink, ink, 14), L("ctx.open_workshop"));
    }
    auto *relatedAct = menu.addAction(UiIcons::icon(UiIcons::Name::Tag, ink, 14), L("ctx.related"));

    menu.addSeparator();

    auto *playWinAct = menu.addAction(UiIcons::icon(UiIcons::Name::WindowPlay, ink, 14), L("ctx.play_window"));
    auto *openAct = menu.addAction(UiIcons::icon(UiIcons::Name::FolderOpen, ink, 14), L("btn.open_dir"));
    openAct->setEnabled(!m_item.dirPath.isEmpty());

    const QString hkLabel = m_hotkeyText.isEmpty()
                                ? L("ctx.assign_hotkey")
                                : L("ctx.edit_hotkey").arg(m_hotkeyText);
    auto *hotkeyAct = menu.addAction(UiIcons::icon(UiIcons::Name::Keyboard, accent, 14), hkLabel);
    QAction *clearHotkeyAct = nullptr;
    if (!m_hotkeyText.isEmpty()) {
        clearHotkeyAct = menu.addAction(UiIcons::icon(UiIcons::Name::Reset, QColor(0xfc, 0xa5, 0xa5), 14),
                                        L("ctx.clear_hotkey"));
    }

    menu.addSeparator();

    auto *ageMenu = menu.addMenu(UiIcons::icon(UiIcons::Name::Tag, ink, 14), L("ctx.set_age_rating"));
    ageMenu->setStyleSheet(menuStyle);
    auto *ageEveryoneAct = ageMenu->addAction(L("age.everyone"));
    ageEveryoneAct->setCheckable(true);
    ageEveryoneAct->setChecked(m_item.ageRating == AgeRating::Everyone);
    auto *ageQuestionableAct = ageMenu->addAction(L("age.questionable"));
    ageQuestionableAct->setCheckable(true);
    ageQuestionableAct->setChecked(m_item.ageRating == AgeRating::Questionable);
    auto *ageMatureAct = ageMenu->addAction(L("age.mature"));
    ageMatureAct->setCheckable(true);
    ageMatureAct->setChecked(m_item.ageRating == AgeRating::Mature);
    ageMenu->addSeparator();
    QString detectedLabel;
    switch (m_item.detectedAgeRating) {
    case AgeRating::Everyone:     detectedLabel = L("age.everyone"); break;
    case AgeRating::Questionable: detectedLabel = L("age.questionable"); break;
    case AgeRating::Mature:       detectedLabel = L("age.mature"); break;
    case AgeRating::Unknown:      detectedLabel = L("age.unknown"); break;
    }
    auto *ageResetAct = ageMenu->addAction(
        UiIcons::icon(UiIcons::Name::Reset, m_item.ageRatingOverridden ? accent : QColor(0x6b, 0x72, 0x80), 14),
        QStringLiteral("%1 — %2").arg(L("ctx.age_reset"), detectedLabel));
    ageResetAct->setEnabled(m_item.ageRatingOverridden);

    auto *viewMenu = menu.addMenu(UiIcons::icon(UiIcons::Name::Grid, ink, 14), L("ctx.view"));
    viewMenu->setStyleSheet(menuStyle);
    auto *szSmall = viewMenu->addAction(L("ctx.size_small"));
    auto *szMed = viewMenu->addAction(L("ctx.size_medium"));
    auto *szLarge = viewMenu->addAction(L("ctx.size_large"));

    connect(applyAct, &QAction::triggered, this, [this]() { Q_EMIT doubleClicked(m_item); });
    connect(plAct, &QAction::triggered, this, [this]() { Q_EMIT addToPlaylistRequested(m_item); });
    connect(favAct, &QAction::triggered, this, [this]() { Q_EMIT toggleFavoriteRequested(m_item); });
    if (wsAct) {
        connect(wsAct, &QAction::triggered, this, [this]() { Q_EMIT openInWorkshopRequested(m_item); });
    }
    connect(relatedAct, &QAction::triggered, this, [this]() { Q_EMIT findRelatedRequested(m_item); });
    connect(playWinAct, &QAction::triggered, this, [this]() { Q_EMIT playInWindowRequested(m_item); });
    connect(openAct, &QAction::triggered, this, [this]() { Q_EMIT openFolderRequested(m_item); });
    connect(hotkeyAct, &QAction::triggered, this, [this]() { Q_EMIT assignHotkeyRequested(m_item); });
    if (clearHotkeyAct) {
        connect(clearHotkeyAct, &QAction::triggered, this, [this]() { Q_EMIT clearHotkeyRequested(m_item); });
    }
    connect(ageEveryoneAct, &QAction::triggered, this, [this]() {
        Q_EMIT ageRatingOverrideRequested(m_item, static_cast<int>(AgeRating::Everyone));
    });
    connect(ageQuestionableAct, &QAction::triggered, this, [this]() {
        Q_EMIT ageRatingOverrideRequested(m_item, static_cast<int>(AgeRating::Questionable));
    });
    connect(ageMatureAct, &QAction::triggered, this, [this]() {
        Q_EMIT ageRatingOverrideRequested(m_item, static_cast<int>(AgeRating::Mature));
    });
    connect(ageResetAct, &QAction::triggered, this, [this]() {
        Q_EMIT ageRatingOverrideRequested(m_item, -1);
    });
    connect(szSmall, &QAction::triggered, this, [this]() { Q_EMIT cardSizeChanged(0); });
    connect(szMed, &QAction::triggered, this, [this]() { Q_EMIT cardSizeChanged(1); });
    connect(szLarge, &QAction::triggered, this, [this]() { Q_EMIT cardSizeChanged(2); });

    menu.exec(event->globalPos());
}

} // namespace wayloom
