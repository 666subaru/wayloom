#pragma once

#include "backends/WallpaperBackend.h"
#include "core/ConfigManager.h"
#include "core/FullscreenMonitor.h"
#include "core/HardwareDetector.h"
#include "core/ProtonFinder.h"
#include "core/WallpaperItem.h"
#include "wayland/LayerHostWindow.h"

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QScreen>
#include <QTimer>

namespace wayloom {

struct ActiveScreenSession {
    LayerHostWindow *hostWindow = nullptr;
    WallpaperBackend *backend = nullptr;
    WallpaperItem item;
    BackendMode resolvedMode = BackendMode::Auto;
    bool effectivelyPaused = false;
    bool fpsThrottled = false;
};

class WallpaperManager : public QObject {
    Q_OBJECT

public:
    explicit WallpaperManager(QObject *parent = nullptr);
    ~WallpaperManager() override;

    const EnvironmentStatus &environment() const { return m_env; }
    const SystemHardwareProfile &hardware() const { return m_hw; }
    AppConfig &config() { return m_config; }
    const AppConfig &config() const { return m_config; }
    void saveConfig();

    void applyAutoHardwarePreset();
    int fpsForQualityPreset(const QString &preset) const;
    void applyQualityPreset(const QString &preset);
    void restartActiveProtonSessions();

    BackendMode resolveBackendMode(const WallpaperItem &item, BackendMode requested) const;
    QString resolvePreferredGpuPciId() const;
    bool applyWallpaper(QScreen *screen, const WallpaperItem &item, const ScreenWallpaperConfig &cfg);
    void stopScreen(const QString &screenName);
    void stopAll();

    void setPausedAll(bool paused);
    void reapplyPowerPolicy();
    void setMuted(const QString &screenName, bool muted);
    void setVolume(const QString &screenName, int volume);
    void setScaleMode(const QString &screenName, ScaleMode mode);
    void setFpsLimit(const QString &screenName, int fps);
    void setPlaybackSpeed(const QString &screenName, double speed);
    void setFlipHorizontal(const QString &screenName, bool flip);
    void setInteractive(const QString &screenName, bool interactive);
    void applyCustomProperties(const QString &screenName, const QString &itemKey, const QJsonObject &props);

    // Playlist engine
    void startPlaylist(const QString &screenName);
    void stopPlaylist();
    void updatePlaylistTimer();
    void nextPlaylistItem();
    bool isPlaylistRunning() const { return m_playlistTimer->isActive(); }

    void restoreSavedWallpapers();
    QString activeBackendLabel(const QString &screenName) const;
    QString activeProtonName(const QString &screenName = {}) const;
    WallpaperItem activeWallpaper(const QString &screenName) const;

Q_SIGNALS:
    void statusChanged(const QString &message);
    void errorOccurred(const QString &error);
    void playlistStateChanged(bool running, int currentIndex);
    void activeWallpaperChanged(const QString &screenName, const wayloom::WallpaperItem &item);

private Q_SLOTS:
    void onPowerMonitorTick();
    void onPlaylistTimerTick();

private:
    void advancePlaylist(bool manual);
    bool isPlaylistScreenBlocked() const;
    EnvironmentStatus m_env;
    SystemHardwareProfile m_hw;
    AppConfig m_config;
    QMap<QString, ActiveScreenSession> m_sessions;

    QTimer *m_powerTimer = nullptr;
    FullscreenMonitor *m_fullscreenMonitor = nullptr;
    bool m_pausedByUser = false;
    bool m_pausedByBattery = false;
    bool m_pausedByFullscreen = false;
    bool m_pausedBySession = false;

    QTimer *m_playlistTimer = nullptr;
    QString m_playlistScreen;
    int m_playlistIndex = -1;
    bool m_playlistAdvanceDeferred = false;
};

} // namespace wayloom
