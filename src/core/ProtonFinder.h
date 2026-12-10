#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace wayloom {

struct ProtonRuntime {
    QString name;
    QString dirPath;      // directory containing "proton" (for PROTONPATH / umu-run)
    QString protonScript; // full path to "proton" executable script
    bool requiresSlr = false;
    int majorVersion = 0;        // parsed from <dir>/version or folder name (e.g. 9, 10, 11)
    bool hasFullMediaCodecs = false; // GE-Proton / Proton-GE / CachyOS / DW-Proton with full GStreamer/FFmpeg codecs

    bool isVideoTextureSafe() const {
        return majorVersion > 0 && majorVersion <= 10;
    }
};

struct EnvironmentStatus {
    QString steamRoot;
    QString wallpaperEngineExe;
    QString compatDataPath;
    QString umuRunPath;
    QString sniperEntryPoint;
    QVector<ProtonRuntime> protonRuntimes;
    QString gamescopePath;
    QString linuxWallpaperEnginePath;

    bool hasProtonBridgePrereqs() const {
        return !wallpaperEngineExe.isEmpty() && !protonRuntimes.isEmpty();
    }
};

class ProtonFinder {
public:
    static EnvironmentStatus detect();
    static QString toWinePath(const QString &linuxPath);
    static ProtonRuntime findBestVideoTextureSafeRuntime(const QVector<ProtonRuntime> &runtimes);
};

} // namespace wayloom
