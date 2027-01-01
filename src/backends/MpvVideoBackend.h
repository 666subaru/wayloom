#pragma once

#include "WallpaperBackend.h"

#include <QOpenGLWidget>
#include <mpv/client.h>
#include <mpv/render_gl.h>

namespace wayloom {

class MpvGlWidget : public QOpenGLWidget {
    Q_OBJECT

public:
    explicit MpvGlWidget(QWidget *parent = nullptr);
    ~MpvGlWidget() override;

    bool loadFile(const QString &filePath);
    void stopPlayback();
    void setPaused(bool paused);
    void setVolume(int volume);
    void setMuted(bool muted);
    void setScaleMode(ScaleMode mode);
    void setFpsLimit(int fps);
    void setPlaybackSpeed(double speed);
    void setFlipHorizontal(bool flip);
    void setUvCrop(const QRectF &crop);

Q_SIGNALS:
    void mpvError(const QString &msg);

protected:
    void initializeGL() override;
    void paintGL() override;

private Q_SLOTS:
    void onMpvUpdate();
    void cleanupGl();

private:
    static void *getProcAddress(void *ctx, const char *name);
    static void onRenderUpdateCallback(void *ctx);
    void applyPendingLoad();

    mpv_handle *m_mpv = nullptr;
    mpv_render_context *m_mpvGl = nullptr;
    QString m_pendingFile;
    bool m_glInitialized = false;
    bool m_fileLoaded = false;
    ScaleMode m_scaleMode = ScaleMode::Fill;
    bool m_flipHorizontal = false;
    QRectF m_uvCrop{0.0, 0.0, 1.0, 1.0};
    int m_volume = 0;
    bool m_muted = true;
    bool m_paused = false;
};

class MpvVideoBackend : public WallpaperBackend {
    Q_OBJECT

public:
    explicit MpvVideoBackend(QObject *parent = nullptr);
    ~MpvVideoBackend() override;

    QString backendName() const override { return QStringLiteral("Native Video (libmpv OpenGL)"); }
    QWidget *widget() override { return m_widget; }

    bool start(const WallpaperItem &item, const QSize &targetSize) override;
    void stop() override;
    void setPaused(bool paused) override;
    void setVolume(int volume) override;
    void setMuted(bool muted) override;
    void setScaleMode(ScaleMode mode) override;
    void setFpsLimit(int fps) override;
    void setPlaybackSpeed(double speed) override;
    void setFlipHorizontal(bool flip) override;
    void setUvCrop(const QRectF &crop) override;

private:
    MpvGlWidget *m_widget = nullptr;
};

} // namespace wayloom
