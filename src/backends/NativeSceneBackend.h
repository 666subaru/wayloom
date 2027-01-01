#pragma once

#include "WallpaperBackend.h"

#include <QLabel>
#include <QProcess>
#include <QTimer>

namespace wayloom {

class NativeSceneBackend : public WallpaperBackend {
    Q_OBJECT

public:
    NativeSceneBackend(const QString &binaryPath, const QString &screenName, QObject *parent = nullptr);
    ~NativeSceneBackend() override;

    QString backendName() const override { return QStringLiteral("Native Scene (linux-wallpaperengine)"); }
    QWidget *widget() override { return nullptr; } // linux-wallpaperengine manages its own Wayland layer surface

    bool start(const WallpaperItem &item, const QSize &targetSize) override;
    void stop() override;
    void setPaused(bool paused) override;
    void setVolume(int volume) override;
    void setMuted(bool muted) override;
    void setScaleMode(ScaleMode mode) override;
    void setFpsLimit(int fps) override;
    QVector<qint64> ownedAudioPids() const override;

private:
    void relaunch();
    void applyProcessAudioMute(bool mute);

    bool m_launchedSilent = false;

    QString m_binaryPath;
    QString m_screenName;
    WallpaperItem m_currentItem;
    QProcess *m_process = nullptr;
    QTimer *m_fpsApplyTimer = nullptr;
    int m_volume = 0;
    bool m_muted = true;
    bool m_paused = false;
    int m_fpsLimit = 60;
    int m_appliedFpsLimit = 0;
    bool m_fpsDeferredWhilePaused = false;
    ScaleMode m_scaleMode = ScaleMode::Fill;
};

} // namespace wayloom
