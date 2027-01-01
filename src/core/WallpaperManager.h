#pragma once

#include "backends/WallpaperBackend.h"
#include "core/AudioActivityMonitor.h"
#include "core/ConfigManager.h"
#include "core/FullscreenMonitor.h"
#include "core/HardwareDetector.h"
#include "core/HotkeyManager.h"
#include "core/ProtonFinder.h"
#include "core/WallpaperItem.h"
#include "wayland/LayerHostWindow.h"

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QVector>

namespace wayloom {

class ProtonGlCanvas;

struct ActiveScreenSession {
    LayerHostWindow *hostWindow = nullptr;
    WallpaperBackend *backend = nullptr;
    QPointer<ProtonGlCanvas> mirrorCanvas; // Non-null when mirroring another screen's ProtonBridgeBackend
    QString mirrorSourceScreen;            // Screen owning the backend when mirrored
    WallpaperItem item;
    BackendMode resolvedMode = BackendMode::Auto;
    bool forceMuted = false;
    bool effectivelyMuted = false;
    bool effectivelyPaused = false;
    bool fpsThrottled = false;
};

struct PlaylistRunner {
    QTimer *timer = nullptr;
    int currentIndex = -1;
    bool advanceDeferred = false;
    QString activeNamedPlaylist; // Non-empty when playing a saved named playlist without overwriting working items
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
    void saveConfig();       // Writes to disk now
    void saveConfigSoon();   // For sliders and spin boxes: writes once, shortly after the last change
    void flushPendingSave(); // Writes now if saveConfigSoon() is still waiting

    void applyAutoHardwarePreset();
    int fpsForQualityPreset(const QString &preset) const;
    QString resolvedSceneQuality() const;
    void applyQualityPreset(const QString &preset);
    void applySceneQuality(const QString &quality);
    void restartActiveProtonSessions();

    // Multi-monitor display modes & profiles
    static QSize physicalResolutionForScreen(QScreen *screen);
    DisplayMode displayMode() const { return m_config.displayMode; }
    void setDisplayMode(DisplayMode mode);
    bool saveMonitorProfile(const QString &name);
    bool loadMonitorProfile(const QString &name);
    void deleteMonitorProfile(const QString &name);

    BackendMode resolveBackendMode(const WallpaperItem &item, BackendMode requested) const;
    QString resolvePreferredGpuPciId() const;
    bool applyWallpaper(QScreen *screen, const WallpaperItem &item, const ScreenWallpaperConfig &cfg);
    void stopScreen(const QString &screenName);
    void stopAll();
    void clearScreenWallpaper(const QString &screenName);
    void clearAllSavedWallpapers();

    // Floating preview window ("Play in Window")
    void openWallpaperInWindow(const WallpaperItem &item, const ScreenWallpaperConfig &cfg);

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

    // Per-monitor & synchronized playlist engine
    bool isPlaylistSyncedAllScreens() const;
    QString playlistKeyForScreen(const QString &screenName) const;
    PlaylistConfig &playlistConfigForScreen(const QString &screenName);
    const PlaylistConfig &playlistConfigForScreen(const QString &screenName) const;
    void setPlaylistSyncAllScreens(bool syncAll);
    void startPlaylist(const QString &screenName = {});
    void stopPlaylist(const QString &screenName = {});
    void stopAllPlaylists();
    void updatePlaylistTimer(const QString &screenName = {});
    void nextPlaylistItem(const QString &screenName = {});
    bool isPlaylistRunning(const QString &screenName = {}) const;
    QString activeNamedPlaylist(const QString &screenName = {}) const;
    bool startNamedPlaylist(const QString &playlistName, const QString &screenName = {});
    void deleteSavedPlaylist(const QString &playlistName);

    // Global & in-app hotkeys for wallpapers and playlists
    HotkeyManager *hotkeyManager() const { return m_hotkeyManager; }
    void setPreferredScreenName(const QString &screenName) { m_preferredScreenName = screenName; }
    void syncHotkeys();
    AgeRating effectiveAgeRatingForKey(const QString &storageKey) const;
    bool isHotkeySensitive(const HotkeyBinding &binding) const;
    QString displayLabelForHotkey(const HotkeyBinding &binding) const;
    HotkeyBinding hotkeyById(const QString &id) const;
    HotkeyBinding hotkeyForWallpaper(const QString &storageKey) const;
    HotkeyBinding hotkeyForPlaylist(const QString &playlistName) const;
    QString hotkeyConflictOwner(const QString &keySequence, const QString &excludeId = {}) const;
    bool setHotkeyBinding(const HotkeyBinding &binding);
    void removeHotkeyById(const QString &id);
    bool triggerHotkeyById(const QString &id);

    void restoreSavedWallpapers();
    void restoreSavedWallpapersDeferred(int initialDelayMs = 1200);
    QString activeBackendLabel(const QString &screenName) const;
    QString activeProtonName(const QString &screenName = {}) const;
    WallpaperItem activeWallpaper(const QString &screenName) const;
    bool isScreenMuted(const QString &screenName) const;

Q_SIGNALS:
    void statusChanged(const QString &message);
    void errorOccurred(const QString &error);
    void playlistStateChanged(const QString &screenKey, bool running, int currentIndex);
    void activeWallpaperChanged(const QString &screenName, const wayloom::WallpaperItem &item);
    void displayModeChanged(wayloom::DisplayMode mode);
    void userPauseChanged(bool paused);
    void hotkeysChanged();

private Q_SLOTS:
    void onPowerMonitorTick();
    void onScreenAdded(QScreen *screen);
    void onScreenRemoved(QScreen *screen);
    void onRestoreReadinessTick();

private:
    bool applySingleScreen(QScreen *screen,
                           WallpaperItem item,
                           ScreenWallpaperConfig cfg,
                           const QRectF &uvCrop,
                           bool forceMuted = false,
                           const QSize &overrideRenderSize = {});
    bool applySharedAcrossAllScreens(WallpaperItem item, ScreenWallpaperConfig cfg);
    QRectF computeStretchCrop(QScreen *screen, const QList<QScreen *> &allScreens) const;
    QSize computeCappedPixelSize(QScreen *screen) const;
    static QSize detectSceneProjectionSize(const WallpaperItem &item);
    QSize adjustRenderSizeForScene(const QSize &baseSize,
                                   const WallpaperItem &item,
                                   bool preferSceneAspect) const;
    void advancePlaylistKey(const QString &plKey, bool manual);
    void haltPlaylistTimers();
    void resumeSavedPlaylist(const QString &screenName = {});
    bool isPlaylistKeyBlocked(const QString &plKey) const;
    bool isPipeWireReady() const;
    void restoreSingleScreenFromConfig(QScreen *scr);

    EnvironmentStatus m_env;
    SystemHardwareProfile m_hw;
    AppConfig m_config;
    QMap<QString, ActiveScreenSession> m_sessions;

    QTimer *m_powerTimer = nullptr;
    FullscreenMonitor *m_fullscreenMonitor = nullptr;
    AudioActivityMonitor *m_audioMonitor = nullptr;
    bool m_pausedByUser = false;
    bool m_pausedByBattery = false;
    bool m_pausedByFullscreen = false;
    bool m_pausedBySession = false;
    bool m_otherAudioPlaying = false;
    bool m_mutedByOtherAudio = false;

    QMap<QString, PlaylistRunner> m_playlistRunners;

    // Deferred boot/autostart restore state
    QTimer *m_restoreTimer = nullptr;
    QTimer *m_saveTimer = nullptr;
    int m_restoreAttempts = 0;
    bool m_restoreCompleted = false;
    bool m_restoreRequested = false;

    // Hotplug re-attach state for Clone/Stretch modes
    quint64 m_sharedHotplugEpoch = 0;
    WallpaperItem m_pendingSharedItem;
    ScreenWallpaperConfig m_pendingSharedCfg;

    // Global & in-app hotkey engine
    HotkeyManager *m_hotkeyManager = nullptr;
    QString m_preferredScreenName;
};

} // namespace wayloom
