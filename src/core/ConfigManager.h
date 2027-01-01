#pragma once

#include "WallpaperItem.h"

#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

namespace wayloom {

struct ScreenWallpaperConfig {
    QString wallpaperDir;
    QString filePath;
    BackendMode backendMode = BackendMode::Auto;
    ScaleMode scaleMode = ScaleMode::Fill;
    int volume = 50;
    bool muted = false;
    int fpsLimit = 60;
    double playbackSpeed = 1.0;
    bool flipHorizontal = false;
    bool interactive = false;
};

struct FilterPreferences {
    bool showEveryone = true;
    bool showQuestionable = true;
    bool showMature = false;
    bool showScene = true;
    bool showVideo = true;
    bool showWeb = true;
    bool showApplication = true;
    bool showWorkshop = true;
    bool showDefault = true;
    bool showLocal = true;
    QString sortBy = QStringLiteral("title");
    bool sortAscending = true;
};

struct PlaylistConfig {
    QStringList items; // wallpaper dirPath or filePath
    int intervalMinutes = 15;
    bool shuffle = false;
    bool pauseOnFullscreen = true;
    bool active = false;
    QMap<QString, QStringList> savedPlaylists;
};

struct MonitorProfile {
    DisplayMode displayMode = DisplayMode::PerMonitor;
    QMap<QString, ScreenWallpaperConfig> screens;
};

struct HotkeyBinding {
    QString id;           // Stable unique action ID (e.g. "wp_<hash>", "pl_<hash>", "pl_active_toggle")
    QString kind;         // "wallpaper", "playlist", "playlist_toggle", "playlist_next"
    QString target;       // Wallpaper storageKey(), saved playlist name, or empty
    QString label;        // Human-readable title shown in UI (when allowed by age filter)
    QString screenName;   // Optional target monitor (empty = active/primary or shared)
    QString keySequence;  // Portable QKeySequence string (e.g. "Ctrl+Alt+1")
    bool privacyMasked = false; // Runtime flag: true for 18+/unrated wallpapers (never serialized)
};

struct AppConfig {
    DisplayMode displayMode = DisplayMode::PerMonitor;
    bool playlistSyncAllScreens = false;
    int cardSizeMode = 1; // 0=Small, 1=Medium, 2=Large
    QMap<QString, ScreenWallpaperConfig> screens;
    QMap<QString, PlaylistConfig> screenPlaylists; // Independent playlist per screen
    QMap<QString, MonitorProfile> monitorProfiles; // Saved multi-monitor layouts
    QStringList customDirs;
    QSet<QString> favorites;
    QMap<QString, AgeRating> ageRatingOverrides;    // itemKey -> user age rating override
    QMap<QString, QJsonObject> wallpaperProperties; // itemKey -> user property overrides
    QString language = QStringLiteral("auto");
    QString qualityPreset = QStringLiteral("auto"); // auto, low, medium, high, ultra
    QString sceneQuality = QStringLiteral("auto");  // auto (follow qualityPreset), low, medium, high, ultra
    QString preferredGpuPciId;                      // empty = Auto
    QString onBatteryAction = QStringLiteral("fps30"); // keep, pause, fps30
    QString onFullscreenAction = QStringLiteral("pause"); // keep, pause
    bool muteOnOtherAudio = true; // Mute wallpaper audio when another app plays audio/music
    QString preferredProton;
    bool useHeadlessGamescope = true;
    bool minimizeToTray = true;
    bool autostart = false;
    FilterPreferences filters;
    PlaylistConfig playlist; // Shared/global playlist (used in Clone/Stretch or synced mode)
    QVector<HotkeyBinding> hotkeys;
};

class ConfigManager {
public:
    static QString configFilePath();
    static AppConfig load();
    static bool save(const AppConfig &config);
    static void syncAutostartDesktopFile(bool enabled);
};

} // namespace wayloom
