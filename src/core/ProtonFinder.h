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
};

} // namespace wayloom
