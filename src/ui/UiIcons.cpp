#include "UiIcons.h"

#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace wayloom {

namespace {
QPixmap renderGlyph(UiIcons::Name name, const QColor &color, int size, qreal dpr) {
    QPixmap pm(qRound(size * dpr), qRound(size * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(size / 24.0, size / 24.0);

    QPen pen(color, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (name) {
    case UiIcons::Name::FolderPlus: {
        QPainterPath path;
        path.moveTo(3, 7);
        path.lineTo(3, 18.5);
        path.quadTo(3, 20, 4.5, 20);
        path.lineTo(19.5, 20);
        path.quadTo(21, 20, 21, 18.5);
        path.lineTo(21, 9.5);
        path.quadTo(21, 8, 19.5, 8);
        path.lineTo(11.5, 8);
        path.lineTo(9.5, 5.5);
        path.lineTo(4.5, 5.5);
        path.quadTo(3, 5.5, 3, 7);
        p.drawPath(path);
        p.drawLine(QPointF(12, 11.5), QPointF(12, 16.5));
        p.drawLine(QPointF(9.5, 14), QPointF(14.5, 14));
        break;
    }
    case UiIcons::Name::FolderOpen: {
        QPainterPath path;
        path.moveTo(3, 7);
        path.lineTo(3, 18.5);
        path.quadTo(3, 20, 4.5, 20);
        path.lineTo(18.5, 20);
        path.quadTo(20, 20, 20.5, 18.5);
        path.lineTo(22, 12);
        path.quadTo(22.3, 10.5, 20.8, 10.5);
        path.lineTo(7, 10.5);
        path.lineTo(4.5, 18.5);
        p.drawPath(path);
        QPainterPath top;
        top.moveTo(3, 10);
        top.lineTo(3, 6.5);
        top.quadTo(3, 5, 4.5, 5);
        top.lineTo(9.5, 5);
        top.lineTo(11.5, 7.5);
        top.lineTo(18.5, 7.5);
        top.quadTo(20, 7.5, 20, 9);
        top.lineTo(20, 10.5);
        p.drawPath(top);
        break;
    }
    case UiIcons::Name::Refresh: {
        p.drawArc(QRectF(4.5, 4.5, 15, 15), 35 * 16, 290 * 16);
        QPainterPath arrow;
        arrow.moveTo(19.5, 4.5);
        arrow.lineTo(19.5, 9.5);
        arrow.lineTo(14.5, 9.5);
        p.drawPath(arrow);
        break;
    }
    case UiIcons::Name::Settings: {
        p.drawEllipse(QPointF(12, 12), 3.3, 3.3);
        for (int i = 0; i < 8; ++i) {
            p.save();
            p.translate(12, 12);
            p.rotate(i * 45.0);
            p.drawLine(QPointF(0, -6.5), QPointF(0, -9.0));
            p.restore();
        }
        p.drawEllipse(QPointF(12, 12), 6.5, 6.5);
        break;
    }
    case UiIcons::Name::Sliders: {
        p.drawLine(QPointF(4, 6), QPointF(20, 6));
        p.drawLine(QPointF(4, 12), QPointF(20, 12));
        p.drawLine(QPointF(4, 18), QPointF(20, 18));
        p.setBrush(color);
        p.drawEllipse(QPointF(9, 6), 2.1, 2.1);
        p.drawEllipse(QPointF(16, 12), 2.1, 2.1);
        p.drawEllipse(QPointF(10, 18), 2.1, 2.1);
        break;
    }
    case UiIcons::Name::Play: {
        QPainterPath tri;
        tri.moveTo(7.5, 5.2);
        tri.lineTo(19.0, 12.0);
        tri.lineTo(7.5, 18.8);
        tri.closeSubpath();
        p.setBrush(color);
        p.drawPath(tri);
        break;
    }
    case UiIcons::Name::Pause: {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(6.5, 5.0, 4.0, 14.0), 1.2, 1.2);
        p.drawRoundedRect(QRectF(13.5, 5.0, 4.0, 14.0), 1.2, 1.2);
        break;
    }
    case UiIcons::Name::Stop: {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(6.0, 6.0, 12.0, 12.0), 2.0, 2.0);
        break;
    }
    case UiIcons::Name::SkipNext: {
        QPainterPath tri;
        tri.moveTo(5.5, 6.0);
        tri.lineTo(14.5, 12.0);
        tri.lineTo(5.5, 18.0);
        tri.closeSubpath();
        p.setBrush(color);
        p.drawPath(tri);
        p.drawLine(QPointF(18.0, 6.0), QPointF(18.0, 18.0));
        break;
    }
    case UiIcons::Name::StarOutline:
    case UiIcons::Name::StarFilled: {
        QPainterPath star;
        const QPointF pts[10] = {
            {12.0, 3.2}, {14.6, 8.6}, {20.5, 9.4}, {16.2, 13.5}, {17.3, 19.4},
            {12.0, 16.5}, {6.7, 19.4}, {7.8, 13.5}, {3.5, 9.4}, {9.4, 8.6}
        };
        star.moveTo(pts[0]);
        for (int i = 1; i < 10; ++i) star.lineTo(pts[i]);
        star.closeSubpath();
        if (name == UiIcons::Name::StarFilled) {
            p.setBrush(color);
        }
        p.drawPath(star);
        break;
    }
    case UiIcons::Name::Plus: {
        p.drawLine(QPointF(12, 5), QPointF(12, 19));
        p.drawLine(QPointF(5, 12), QPointF(19, 12));
        break;
    }
    case UiIcons::Name::Tune: {
        p.drawLine(QPointF(4, 8), QPointF(10, 8));
        p.drawLine(QPointF(14, 8), QPointF(20, 8));
        p.drawEllipse(QPointF(12, 8), 2.2, 2.2);
        p.drawLine(QPointF(4, 16), QPointF(6, 16));
        p.drawLine(QPointF(10, 16), QPointF(20, 16));
        p.drawEllipse(QPointF(8, 16), 2.2, 2.2);
        break;
    }
    case UiIcons::Name::Save: {
        p.drawRoundedRect(QRectF(4.5, 4.5, 15, 15), 2.0, 2.0);
        p.drawRect(QRectF(8, 4.5, 7, 5));
        p.drawRect(QRectF(7.5, 13.5, 9, 6));
        break;
    }
    case UiIcons::Name::Upload: {
        p.drawLine(QPointF(12, 15.5), QPointF(12, 5));
        p.drawLine(QPointF(8, 9), QPointF(12, 5));
        p.drawLine(QPointF(16, 9), QPointF(12, 5));
        QPainterPath tray;
        tray.moveTo(4.5, 15.5);
        tray.lineTo(4.5, 18.5);
        tray.quadTo(4.5, 19.5, 5.5, 19.5);
        tray.lineTo(18.5, 19.5);
        tray.quadTo(19.5, 19.5, 19.5, 18.5);
        tray.lineTo(19.5, 15.5);
        p.drawPath(tray);
        break;
    }
    case UiIcons::Name::Trash: {
        p.drawLine(QPointF(4.5, 6.5), QPointF(19.5, 6.5));
        p.drawLine(QPointF(9, 6.5), QPointF(9.5, 4.5));
        p.drawLine(QPointF(9.5, 4.5), QPointF(14.5, 4.5));
        p.drawLine(QPointF(14.5, 4.5), QPointF(15, 6.5));
        QPainterPath body;
        body.moveTo(6.5, 6.5);
        body.lineTo(7.5, 19.0);
        body.quadTo(7.6, 20.0, 8.6, 20.0);
        body.lineTo(15.4, 20.0);
        body.quadTo(16.4, 20.0, 16.5, 19.0);
        body.lineTo(17.5, 6.5);
        p.drawPath(body);
        p.drawLine(QPointF(10.2, 10.2), QPointF(10.5, 16.5));
        p.drawLine(QPointF(13.8, 10.2), QPointF(13.5, 16.5));
        break;
    }
    case UiIcons::Name::Copy: {
        p.drawRoundedRect(QRectF(9, 9, 10.5, 10.5), 1.8, 1.8);
        QPainterPath back;
        back.moveTo(15, 9);
        back.lineTo(15, 6.3);
        back.quadTo(15, 4.5, 13.2, 4.5);
        back.lineTo(6.3, 4.5);
        back.quadTo(4.5, 4.5, 4.5, 6.3);
        back.lineTo(4.5, 13.2);
        back.quadTo(4.5, 15, 6.3, 15);
        back.lineTo(9, 15);
        p.drawPath(back);
        break;
    }
    case UiIcons::Name::Reset: {
        p.drawArc(QRectF(4.5, 4.5, 15, 15), 145 * 16, -290 * 16);
        QPainterPath arrow;
        arrow.moveTo(4.5, 4.5);
        arrow.lineTo(4.5, 9.5);
        arrow.lineTo(9.5, 9.5);
        p.drawPath(arrow);
        break;
    }
    case UiIcons::Name::AutoTune: {
        // Clean hardware gauge / performance dial
        p.drawArc(QRectF(3.5, 4.5, 17, 17), -30 * 16, 240 * 16);
        p.drawLine(QPointF(12, 13.5), QPointF(16.8, 8.8));
        p.setBrush(color);
        p.drawEllipse(QPointF(12, 13.5), 1.8, 1.8);
        break;
    }
    case UiIcons::Name::Search: {
        p.drawEllipse(QPointF(10.5, 10.5), 6.0, 6.0);
        p.drawLine(QPointF(15.0, 15.0), QPointF(19.8, 19.8));
        break;
    }
    case UiIcons::Name::ExternalLink: {
        QPainterPath box;
        box.moveTo(14.5, 5.0);
        box.lineTo(19.0, 5.0);
        box.lineTo(19.0, 9.5);
        p.drawPath(box);
        p.drawLine(QPointF(11.5, 12.5), QPointF(19.0, 5.0));
        QPainterPath frame;
        frame.moveTo(11.5, 5.5);
        frame.lineTo(6.5, 5.5);
        frame.quadTo(5.0, 5.5, 5.0, 7.0);
        frame.lineTo(5.0, 17.5);
        frame.quadTo(5.0, 19.0, 6.5, 19.0);
        frame.lineTo(17.0, 19.0);
        frame.quadTo(18.5, 19.0, 18.5, 17.5);
        frame.lineTo(18.5, 12.5);
        p.drawPath(frame);
        break;
    }
    case UiIcons::Name::Download: {
        p.drawLine(QPointF(12, 4.5), QPointF(12, 15));
        p.drawLine(QPointF(8, 11), QPointF(12, 15));
        p.drawLine(QPointF(16, 11), QPointF(12, 15));
        QPainterPath tray;
        tray.moveTo(4.5, 15.5);
        tray.lineTo(4.5, 18.5);
        tray.quadTo(4.5, 19.5, 5.5, 19.5);
        tray.lineTo(18.5, 19.5);
        tray.quadTo(19.5, 19.5, 19.5, 18.5);
        tray.lineTo(19.5, 15.5);
        p.drawPath(tray);
        break;
    }
    case UiIcons::Name::SortAsc: {
        p.drawLine(QPointF(12, 18.5), QPointF(12, 5.5));
        p.drawLine(QPointF(7.5, 10.0), QPointF(12, 5.5));
        p.drawLine(QPointF(16.5, 10.0), QPointF(12, 5.5));
        break;
    }
    case UiIcons::Name::SortDesc: {
        p.drawLine(QPointF(12, 5.5), QPointF(12, 18.5));
        p.drawLine(QPointF(7.5, 14.0), QPointF(12, 18.5));
        p.drawLine(QPointF(16.5, 14.0), QPointF(12, 18.5));
        break;
    }
    case UiIcons::Name::Monitor: {
        p.drawRoundedRect(QRectF(3.0, 4.5, 18.0, 12.0), 2.0, 2.0);
        p.drawLine(QPointF(8.5, 19.8), QPointF(15.5, 19.8));
        p.drawLine(QPointF(12.0, 16.5), QPointF(12.0, 19.8));
        break;
    }
    case UiIcons::Name::VolumeOn: {
        QPainterPath spk;
        spk.moveTo(4.0, 9.5);
        spk.lineTo(8.0, 9.5);
        spk.lineTo(13.0, 5.5);
        spk.lineTo(13.0, 18.5);
        spk.lineTo(8.0, 14.5);
        spk.lineTo(4.0, 14.5);
        spk.closeSubpath();
        p.drawPath(spk);
        p.drawArc(QRectF(12.5, 8.0, 5.5, 8.0), -55 * 16, 110 * 16);
        p.drawArc(QRectF(14.0, 5.5, 7.5, 13.0), -55 * 16, 110 * 16);
        break;
    }
    case UiIcons::Name::VolumeOff: {
        QPainterPath spk;
        spk.moveTo(4.0, 9.5);
        spk.lineTo(8.0, 9.5);
        spk.lineTo(13.0, 5.5);
        spk.lineTo(13.0, 18.5);
        spk.lineTo(8.0, 14.5);
        spk.lineTo(4.0, 14.5);
        spk.closeSubpath();
        p.drawPath(spk);
        p.drawLine(QPointF(16.0, 9.0), QPointF(20.5, 15.0));
        p.drawLine(QPointF(20.5, 9.0), QPointF(16.0, 15.0));
        break;
    }
    case UiIcons::Name::WindowPlay: {
        p.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 2.2, 2.2);
        p.drawLine(QPointF(3.5, 8.5), QPointF(20.5, 8.5));
        QPainterPath tri;
        tri.moveTo(10.0, 11.0);
        tri.lineTo(15.2, 14.0);
        tri.lineTo(10.0, 17.0);
        tri.closeSubpath();
        p.setBrush(color);
        p.drawPath(tri);
        break;
    }
    case UiIcons::Name::Tag: {
        QPainterPath tag;
        tag.moveTo(4.5, 11.5);
        tag.lineTo(4.5, 5.5);
        tag.quadTo(4.5, 4.5, 5.5, 4.5);
        tag.lineTo(11.5, 4.5);
        tag.lineTo(19.5, 12.5);
        tag.lineTo(12.5, 19.5);
        tag.closeSubpath();
        p.drawPath(tag);
        p.setBrush(color);
        p.drawEllipse(QPointF(8.3, 8.3), 1.2, 1.2);
        break;
    }
    case UiIcons::Name::Grid: {
        p.drawRoundedRect(QRectF(4.0, 4.0, 6.8, 6.8), 1.4, 1.4);
        p.drawRoundedRect(QRectF(13.2, 4.0, 6.8, 6.8), 1.4, 1.4);
        p.drawRoundedRect(QRectF(4.0, 13.2, 6.8, 6.8), 1.4, 1.4);
        p.drawRoundedRect(QRectF(13.2, 13.2, 6.8, 6.8), 1.4, 1.4);
        break;
    }
    case UiIcons::Name::Keyboard: {
        p.drawRoundedRect(QRectF(2.5, 5.5, 19.0, 13.0), 2.2, 2.2);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        for (int i = 0; i < 5; ++i) {
            p.drawRoundedRect(QRectF(5.0 + i * 3.0, 8.3, 1.9, 1.9), 0.5, 0.5);
        }
        for (int i = 0; i < 4; ++i) {
            p.drawRoundedRect(QRectF(6.3 + i * 3.0, 11.4, 1.9, 1.9), 0.5, 0.5);
        }
        p.drawRoundedRect(QRectF(7.2, 14.6, 9.6, 1.8), 0.7, 0.7);
        break;
    }
    }
    return pm;
}
} // namespace

QIcon UiIcons::icon(Name name, const QColor &color, int size) {
    static QHash<QString, QIcon> cache;
    const QString key = QStringLiteral("%1_%2_%3")
                            .arg(static_cast<int>(name))
                            .arg(color.rgba())
                            .arg(size);
    auto it = cache.find(key);
    if (it != cache.end()) {
        return it.value();
    }
    QIcon ic;
    ic.addPixmap(renderGlyph(name, color, size, 1.0));
    ic.addPixmap(renderGlyph(name, color, size, 2.0));
    const QColor dis(color.red(), color.green(), color.blue(), 100);
    ic.addPixmap(renderGlyph(name, dis, size, 1.0), QIcon::Disabled);
    ic.addPixmap(renderGlyph(name, dis, size, 2.0), QIcon::Disabled);
    cache.insert(key, ic);
    return ic;
}

} // namespace wayloom
