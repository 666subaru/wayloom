#pragma once

#include "WallpaperBackend.h"

#include <QJsonObject>
#include <QWebEngineProfile>
#include <QWebEngineView>

namespace wayloom {

class WallpaperRequestInterceptor;

class WebEngineBackend : public WallpaperBackend {
    Q_OBJECT

public:
    explicit WebEngineBackend(QObject *parent = nullptr);
    ~WebEngineBackend() override;

    QString backendName() const override { return QStringLiteral("Native Web (Qt6 Chromium)"); }
    QWidget *widget() override { return m_view; }

    bool start(const WallpaperItem &item, const QSize &targetSize) override;
    void stop() override;
    void setPaused(bool paused) override;
    void setVolume(int volume) override;
    void setMuted(bool muted) override;
    void setScaleMode(ScaleMode mode) override;
    void setFpsLimit(int fps) override;
    void setFlipHorizontal(bool flip) override;
    void setUvCrop(const QRectF &crop) override;
    void applyCustomProperties(const QJsonObject &props) override;

private:
    void installWallpaperEngineShim();
    void dispatchProperties();

    QWebEngineProfile *m_profile = nullptr;
    WallpaperRequestInterceptor *m_interceptor = nullptr;
    QWebEngineView *m_view = nullptr;
    QJsonObject m_properties;
    int m_fpsLimit = 60;
    bool m_muted = true;
    bool m_flipHorizontal = false;
    QRectF m_uvCrop{0.0, 0.0, 1.0, 1.0};
};

} // namespace wayloom
