#include "WallpaperCard.h"
#include "core/I18n.h"

#include "core/I18n.h"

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
    setToolTip(QStringLiteral("%1\n%2 • %3 • %4")
                   .arg(m_item.title,
                        wallpaperTypeToTr(m_item.type),
                        ageRatingToTr(m_item.ageRating),
                        formatFileSize(m_item.sizeBytes)));

    m_hoverAnim->setDuration(160);
    m_hoverAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_hoverAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_hoverProg = v.toReal();
        update();
    });

    m_pressAnim->setDuration(95);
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

void WallpaperCard::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // Tactile press-in scale effect (shrinks slightly to 95.5% when pressed)
    const qreal pressScale = 1.0 - 0.045 * m_pressProg;
    const QPointF center(width() * 0.5, height() * 0.5);
    p.translate(center);
    p.scale(pressScale, pressScale);
    p.translate(-center);

    const QRectF r = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    QPainterPath clip;
    clip.addRoundedRect(r, 5.0, 5.0);
    p.setClipPath(clip);

    // Smooth hover zoom inside tile (1.00 -> 1.07)
    if (!m_cover.isNull()) {
        const qreal zoom = 1.0 + 0.07 * m_hoverProg;
        const qreal dw = r.width() * zoom;
        const qreal dh = r.height() * zoom;
        const QRectF target(r.center().x() - dw * 0.5, r.center().y() - dh * 0.5, dw, dh);
        p.drawPixmap(target, m_cover, m_cover.rect());
    } else {
        p.fillRect(r, QColor(0x14, 0x18, 0x1f));
        p.setPen(QColor(0x63, 0x70, 0x82));
        QFont f = font();
        f.setPointSize(11);
        f.setBold(true);
        p.setFont(f);
        const auto locType = [](WallpaperType t) {
            switch (t) {
            case WallpaperType::Video: return L("type.video");
            case WallpaperType::Web: return L("type.web");
            case WallpaperType::Scene: return L("type.scene");
            case WallpaperType::Application: return L("type.app");
            default: return wallpaperTypeToTr(t);
            }
        };
        p.drawText(r, Qt::AlignCenter, locType(m_item.type).toUpper());
    }

    // Subtle luminous hover wash
    if (m_hoverProg > 0.01) {
        p.fillRect(r, QColor(70, 190, 235, static_cast<int>(18 * m_hoverProg)));
    }

    // Subtle animated bottom gradient title bar
    const qreal barH = 38.0 + 4.0 * m_hoverProg;
    QLinearGradient grad(0, r.bottom() - barH - 12.0, 0, r.bottom());
    grad.setColorAt(0.0, QColor(8, 12, 18, 0));
    grad.setColorAt(0.45, QColor(10, 15, 22, 185));
    grad.setColorAt(1.0, QColor(8, 12, 18, 238));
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

    // Subtle floating play hint in center on hover
    if (m_hoverProg > 0.05) {
        const qreal radius = 15.0 + 2.0 * m_hoverProg;
        const QPointF c(r.center().x(), r.center().y() - 6.0);
        p.setPen(QPen(QColor(110, 215, 245, static_cast<int>(170 * m_hoverProg)), 1.2));
        p.setBrush(QColor(12, 18, 28, static_cast<int>(145 * m_hoverProg)));
        p.drawEllipse(c, radius, radius);

        QPainterPath tri;
        tri.moveTo(c.x() - 4.0, c.y() - 6.0);
        tri.lineTo(c.x() + 7.0, c.y());
        tri.lineTo(c.x() - 4.0, c.y() + 6.0);
        tri.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(235, 250, 255, static_cast<int>(230 * m_hoverProg)));
        p.drawPath(tri);
    }

    // Top-left type badge + customizable indicator dot
    QFont tagFont = font();
    tagFont.setPointSize(7);
    tagFont.setBold(true);
    p.setFont(tagFont);
    const auto locTypeBadge = [](WallpaperType t) {
        switch (t) {
        case WallpaperType::Video: return L("type.video");
        case WallpaperType::Web: return L("type.web");
        case WallpaperType::Scene: return L("type.scene");
        case WallpaperType::Application: return L("type.app");
        default: return wallpaperTypeToTr(t);
        }
    };
    const QString typeTxt = locTypeBadge(m_item.type).toUpper();
    QFontMetrics tfm(tagFont);
    const int tw = tfm.horizontalAdvance(typeTxt) + 10;
    const QRectF tagRect(r.left() + 6, r.top() + 6, tw, 16);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(12, 17, 24, 195));
    p.drawRoundedRect(tagRect, 3, 3);

    QColor tagTextColor(0x7d, 0xd3, 0xfc);
    if (m_item.type == WallpaperType::Scene) tagTextColor = QColor(0xc4, 0xb5, 0xfd);
    else if (m_item.type == WallpaperType::Web) tagTextColor = QColor(0x6e, 0xe7, 0xb7);
    else if (m_item.type == WallpaperType::Application) tagTextColor = QColor(0xfd, 0xba, 0x74);
    p.setPen(tagTextColor);
    p.drawText(tagRect, Qt::AlignCenter, typeTxt);

    // Top-right favorite star / 18+ badge / customizable indicator
    qreal rightX = r.right() - 6;
    if (m_favorite) {
        const QRectF starRect(rightX - 18, r.top() + 6, 18, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(12, 17, 24, 200));
        p.drawRoundedRect(starRect, 3, 3);
        p.setPen(QColor(0xfb, 0xbf, 0x24));
        p.drawText(starRect, Qt::AlignCenter, QStringLiteral("★"));
        rightX -= 22;
    }
    if (m_item.ageRating == AgeRating::Mature) {
        const QRectF r18Rect(rightX - 24, r.top() + 6, 24, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(155, 28, 36, 220));
        p.drawRoundedRect(r18Rect, 3, 3);
        p.setPen(Qt::white);
        p.drawText(r18Rect, Qt::AlignCenter, QStringLiteral("18+"));
        rightX -= 28;
    }
    if (!m_item.properties.isEmpty()) {
        const QRectF gearRect(rightX - 16, r.top() + 6, 16, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(12, 17, 24, 190));
        p.drawRoundedRect(gearRect, 3, 3);
        p.setPen(QColor(0x56, 0xd4, 0xee));
        p.drawText(gearRect, Qt::AlignCenter, QStringLiteral("⚙"));
    }

    // Smooth animated border glow
    p.setClipping(false);
    if (m_selected) {
        p.setPen(QPen(QColor(0x38, 0xbd, 0xf8), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
    } else if (m_hoverProg > 0.01) {
        QColor hoverBorder(0x38, 0xbd, 0xf8, static_cast<int>(70 + 145 * m_hoverProg));
        p.setPen(QPen(hoverBorder, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 5.0, 5.0);
    } else {
        p.setPen(QPen(QColor(0x27, 0x30, 0x3d), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 5.0, 5.0);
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
    menu.setStyleSheet(QStringLiteral(
        "QMenu { background:#181e27; border:1px solid #2e3b4e; padding:4px; color:#e2e8f0; }"
        "QMenu::item { padding:6px 18px; border-radius:3px; }"
        "QMenu::item:selected { background:#255a85; color:#ffffff; }"
    ));
    auto *applyAct = menu.addAction(L("btn.apply"));
    auto *plAct = menu.addAction(L("pl.add"));
    auto *favAct = menu.addAction(m_favorite ? L("btn.fav_rem") : L("btn.fav_add"));
    menu.addSeparator();
    auto *openAct = menu.addAction(L("btn.open_dir"));

    connect(applyAct, &QAction::triggered, this, [this]() { Q_EMIT doubleClicked(m_item); });
    connect(plAct, &QAction::triggered, this, [this]() { Q_EMIT addToPlaylistRequested(m_item); });
    connect(favAct, &QAction::triggered, this, [this]() { Q_EMIT toggleFavoriteRequested(m_item); });
    connect(openAct, &QAction::triggered, this, [this]() { Q_EMIT openFolderRequested(m_item); });

    menu.exec(event->globalPos());
}

} // namespace wayloom
