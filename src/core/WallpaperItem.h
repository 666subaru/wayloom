#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <cstdint>

namespace wayloom {

enum class WallpaperType {
    Unknown,
    Video,
    Web,
    Scene,
    Application
};

enum class AgeRating {
    Everyone,     // G - Everyone
    Questionable, // PG-13 - Questionable
    Mature,       // R18 - Mature
    Unknown       // Missing / unspecified contentrating in project.json
};

enum class BackendMode {
    Auto,
    NativeMpv,
    NativeWeb,
    ProtonBridge,
    NativeScene
};

enum class ScaleMode {
    Fill,
    Fit,
    Stretch
};

enum class DisplayMode {
    PerMonitor, // Independent wallpaper & playlist per monitor
    Clone,      // Mirror one wallpaper across all monitors
    Stretch     // Span one wallpaper seamlessly across all monitors
};

enum class WallpaperSource {
    SteamWorkshop,
    DefaultPreset,
    LocalCustom
};

struct WallpaperItem {
    QString id;
    QString title;
    QString description;
    WallpaperType type = WallpaperType::Unknown;
    AgeRating detectedAgeRating = AgeRating::Unknown; // Raw rating from project.json (never mutated)
    AgeRating ageRating = AgeRating::Unknown;         // Effective rating (user override or detected)
    bool ageRatingOverridden = false;                 // True when user explicitly set an override
    WallpaperSource source = WallpaperSource::SteamWorkshop;
    QString dirPath;
    QString projectJsonPath;
    QString filePath;
    QString previewPath;
    QString contentRatingRaw;
    QStringList tags;
    QJsonObject properties;
    qint64 sizeBytes = 0;
    QDateTime subscribedTime;
    QDateTime lastModified;

    bool isValid() const {
        return !id.isEmpty() && (!filePath.isEmpty() || !projectJsonPath.isEmpty());
    }

    // Unique persistent identifier for config maps (favorites, ageRatingOverrides, properties, playlists):
    // - Wallpapers with project.json keep dirPath (100% compatible with existing configs).
    // - Standalone single video files (no project.json) use filePath so multiple videos in the same
    //   custom folder never collide on their shared parent directory.
    QString storageKey() const {
        if (!projectJsonPath.isEmpty() && !dirPath.isEmpty()) {
            return dirPath;
        }
        return !filePath.isEmpty() ? filePath : dirPath;
    }
};

inline QString wallpaperTypeToString(WallpaperType type) {
    switch (type) {
    case WallpaperType::Video: return QStringLiteral("Video");
    case WallpaperType::Web: return QStringLiteral("Web");
    case WallpaperType::Scene: return QStringLiteral("Scene");
    case WallpaperType::Application: return QStringLiteral("Application");
    default: return QStringLiteral("Unknown");
    }
}

inline QString wallpaperTypeToTr(WallpaperType type) {
    switch (type) {
    case WallpaperType::Video: return QStringLiteral("Video");
    case WallpaperType::Web: return QStringLiteral("Web");
    case WallpaperType::Scene: return QStringLiteral("Sahne");
    case WallpaperType::Application: return QStringLiteral("Uygulama");
    default: return QStringLiteral("Diğer");
    }
}

inline WallpaperType wallpaperTypeFromString(const QString &str) {
    const QString lower = str.trimmed().toLower();
    if (lower == QLatin1String("video")) return WallpaperType::Video;
    if (lower == QLatin1String("web")) return WallpaperType::Web;
    if (lower == QLatin1String("scene")) return WallpaperType::Scene;
    if (lower == QLatin1String("application")) return WallpaperType::Application;
    return WallpaperType::Unknown;
}

inline QString ageRatingToString(AgeRating r) {
    switch (r) {
    case AgeRating::Everyone: return QStringLiteral("everyone");
    case AgeRating::Questionable: return QStringLiteral("questionable");
    case AgeRating::Mature: return QStringLiteral("mature");
    case AgeRating::Unknown: return QStringLiteral("unknown");
    }
    return QStringLiteral("unknown");
}

inline AgeRating ageRatingFromString(const QString &str) {
    const QString lower = str.trimmed().toLower();
    if (lower == QLatin1String("everyone") || lower == QLatin1String("g")) return AgeRating::Everyone;
    if (lower == QLatin1String("questionable") || lower == QLatin1String("pg-13")) return AgeRating::Questionable;
    if (lower == QLatin1String("mature") || lower == QLatin1String("18+") || lower == QLatin1String("r18")) return AgeRating::Mature;
    return AgeRating::Unknown;
}

inline QString ageRatingToTr(AgeRating r) {
    switch (r) {
    case AgeRating::Everyone: return QStringLiteral("Herkes (G)");
    case AgeRating::Questionable: return QStringLiteral("Ebeveyn Rehberliği (PG-13)");
    case AgeRating::Mature: return QStringLiteral("Yetişkin (18+)");
    case AgeRating::Unknown: return QStringLiteral("Belirsiz");
    }
    return QStringLiteral("Belirsiz");
}

inline AgeRating inferAgeRating(const QString &rawRating,
                                const QString &title,
                                const QStringList &tags,
                                WallpaperSource source = WallpaperSource::SteamWorkshop) {
    const QString r = rawRating.trimmed().toLower();
    if (r == QLatin1String("mature") || r.contains(QStringLiteral("18")) || r.contains(QStringLiteral("adult"))) {
        return AgeRating::Mature;
    }
    if (r == QLatin1String("questionable") || r.contains(QStringLiteral("pg-13")) || r.contains(QStringLiteral("suggestive"))) {
        return AgeRating::Questionable;
    }
    if (r == QLatin1String("everyone") || r == QLatin1String("g")) {
        return AgeRating::Everyone;
    }

    // Official built-in Wallpaper Engine presets (defaultprojects/) omit contentrating
    // in project.json because they are bundled G-rated presets.
    if (source == WallpaperSource::DefaultPreset) {
        return AgeRating::Everyone;
    }

    // Fallback safety heuristics when project.json omits contentrating
    const QString haystack = (title + QLatin1Char(' ') + tags.join(QLatin1Char(' '))).toLower();
    static const QStringList matureHints = {
        QStringLiteral("r18"), QStringLiteral("r-18"), QStringLiteral("nsfw"),
        QStringLiteral("hentai"), QStringLiteral("18+"), QStringLiteral("mature"),
        QStringLiteral("sex"), QStringLiteral("ntr"), QStringLiteral("ecchi")
    };
    for (const QString &hint : matureHints) {
        if (haystack.contains(hint)) {
            return AgeRating::Mature;
        }
    }
    // Fail-closed: unspecified ratings stay Unknown (hidden when 18+ filter is OFF)
    return AgeRating::Unknown;
}

inline QString formatFileSize(qint64 bytes) {
    if (bytes <= 0) return QStringLiteral("—");
    const double kb = bytes / 1024.0;
    if (kb < 1024.0) return QString::number(kb, 'f', 0) + QStringLiteral(" KB");
    const double mb = kb / 1024.0;
    if (mb < 1024.0) return QString::number(mb, 'f', 1) + QStringLiteral(" MB");
    return QString::number(mb / 1024.0, 'f', 2) + QStringLiteral(" GB");
}

inline QString backendModeToString(BackendMode mode) {
    switch (mode) {
    case BackendMode::Auto: return QStringLiteral("auto");
    case BackendMode::NativeMpv: return QStringLiteral("native_mpv");
    case BackendMode::NativeWeb: return QStringLiteral("native_web");
    case BackendMode::ProtonBridge: return QStringLiteral("proton_bridge");
    case BackendMode::NativeScene: return QStringLiteral("native_scene");
    }
    return QStringLiteral("auto");
}

inline BackendMode backendModeFromString(const QString &str) {
    const QString lower = str.trimmed().toLower();
    if (lower == QLatin1String("native_mpv")) return BackendMode::NativeMpv;
    if (lower == QLatin1String("native_web")) return BackendMode::NativeWeb;
    if (lower == QLatin1String("proton_bridge")) return BackendMode::ProtonBridge;
    if (lower == QLatin1String("native_scene")) return BackendMode::NativeScene;
    return BackendMode::Auto;
}

inline QString scaleModeToString(ScaleMode mode) {
    switch (mode) {
    case ScaleMode::Fill: return QStringLiteral("fill");
    case ScaleMode::Fit: return QStringLiteral("fit");
    case ScaleMode::Stretch: return QStringLiteral("stretch");
    }
    return QStringLiteral("fill");
}

inline ScaleMode scaleModeFromString(const QString &str) {
    const QString lower = str.trimmed().toLower();
    if (lower == QLatin1String("fit")) return ScaleMode::Fit;
    if (lower == QLatin1String("stretch")) return ScaleMode::Stretch;
    return ScaleMode::Fill;
}

inline QString displayModeToString(DisplayMode mode) {
    switch (mode) {
    case DisplayMode::PerMonitor: return QStringLiteral("per_monitor");
    case DisplayMode::Clone: return QStringLiteral("clone");
    case DisplayMode::Stretch: return QStringLiteral("stretch");
    }
    return QStringLiteral("per_monitor");
}

inline DisplayMode displayModeFromString(const QString &str) {
    const QString lower = str.trimmed().toLower();
    if (lower == QLatin1String("clone")) return DisplayMode::Clone;
    if (lower == QLatin1String("stretch")) return DisplayMode::Stretch;
    return DisplayMode::PerMonitor;
}

} // namespace wayloom

Q_DECLARE_METATYPE(wayloom::WallpaperItem)
