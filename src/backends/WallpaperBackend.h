#pragma once

#include "core/WallpaperItem.h"

#include <QJsonObject>
#include <QObject>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QWidget>

namespace wayloom {

class WallpaperBackend : public QObject {
    Q_OBJECT

public:
    explicit WallpaperBackend(QObject *parent = nullptr) : QObject(parent) {}
    ~WallpaperBackend() override = default;

    virtual QString backendName() const = 0;
    virtual QWidget *widget() = 0;

    virtual bool start(const WallpaperItem &item, const QSize &targetSize) = 0;
    virtual void stop() = 0;
    virtual void setPaused(bool paused) = 0;
    virtual void setVolume(int volume) = 0;
    virtual void setMuted(bool muted) = 0;
    virtual void setScaleMode(ScaleMode mode) = 0;
    virtual void setFpsLimit(int fps) { Q_UNUSED(fps); }
    virtual void setQualityPreset(const QString &preset) { Q_UNUSED(preset); }
    virtual void setPlaybackSpeed(double speed) { Q_UNUSED(speed); }
    virtual void setFlipHorizontal(bool flip) { Q_UNUSED(flip); }
    virtual void setInteractive(bool interactive) { Q_UNUSED(interactive); }
    virtual void setUvCrop(const QRectF &crop) { Q_UNUSED(crop); }
    virtual void applyCustomProperties(const QJsonObject &props) { Q_UNUSED(props); }
    virtual QVector<qint64> ownedAudioPids() const { return {}; }

Q_SIGNALS:
    void statusMessage(const QString &msg);
    void errorOccurred(const QString &err);
};

} // namespace wayloom
