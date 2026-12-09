#include "ProtonFinder.h"
#include "WorkshopScanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>

namespace wayloom {

EnvironmentStatus ProtonFinder::detect() {
    EnvironmentStatus status;

    const QStringList roots = WorkshopScanner::discoverSteamRoots();
    if (!roots.isEmpty()) {
        status.steamRoot = roots.first();
    }

    const QStringList libs = WorkshopScanner::discoverSteamLibraries();
    QSet<QString> seenProton;

    auto registerProtonDir = [&](const QString &dirPath) {
        QDir d(dirPath);
        const QString script = d.filePath(QStringLiteral("proton"));
        QFileInfo fi(script);
        if (fi.exists() && fi.isExecutable()) {
            const QString canonical = fi.canonicalFilePath();
            if (!seenProton.contains(canonical)) {
                seenProton.insert(canonical);
                bool requiresSlr = false;
                QFile manifest(d.filePath(QStringLiteral("toolmanifest.vdf")));
                if (manifest.open(QIODevice::ReadOnly | QIODevice::Text)) {
                    const QString txt = QString::fromUtf8(manifest.readAll());
                    if (txt.contains(QStringLiteral("require_tool_appid"), Qt::CaseInsensitive)) {
                        requiresSlr = true;
                    }
                }
                status.protonRuntimes.append({
                    d.dirName(),
                    QFileInfo(dirPath).canonicalFilePath(),
                    canonical,
                    requiresSlr
                });
            }
        }
    };

    for (const QString &lib : libs) {
        if (status.wallpaperEngineExe.isEmpty()) {
            for (const QString &exeName : {QStringLiteral("wallpaper64.exe"), QStringLiteral("wallpaper32.exe")}) {
                const QString candidate = lib + QStringLiteral("/steamapps/common/wallpaper_engine/") + exeName;
                if (QFileInfo::exists(candidate)) {
                    status.wallpaperEngineExe = QFileInfo(candidate).canonicalFilePath();
                    break;
                }
            }
        }

        if (status.compatDataPath.isEmpty()) {
            const QString compat = lib + QStringLiteral("/steamapps/compatdata/431960");
            if (QFileInfo::exists(compat)) {
                status.compatDataPath = QFileInfo(compat).canonicalFilePath();
            }
        }

        if (status.sniperEntryPoint.isEmpty()) {
            const QString sniper = lib + QStringLiteral("/steamapps/common/SteamLinuxRuntime_sniper/_v2-entry-point");
            if (QFileInfo::exists(sniper)) {
                status.sniperEntryPoint = QFileInfo(sniper).canonicalFilePath();
            }
        }

        QDir commonDir(lib + QStringLiteral("/steamapps/common"));
        if (commonDir.exists()) {
            const QFileInfoList subdirs = commonDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QFileInfo &sub : subdirs) {
                if (sub.fileName().contains(QStringLiteral("Proton"), Qt::CaseInsensitive)) {
                    registerProtonDir(sub.absoluteFilePath());
                }
            }
        }
    }

    const QString home = QDir::homePath();
    QStringList compatToolDirs = {
        home + QStringLiteral("/.local/share/Steam/compatibilitytools.d"),
        home + QStringLiteral("/.steam/root/compatibilitytools.d"),
        QStringLiteral("/usr/share/steam/compatibilitytools.d")
    };
    for (const QString &root : roots) {
        compatToolDirs.append(root + QStringLiteral("/compatibilitytools.d"));
    }

    for (const QString &toolsDirPath : compatToolDirs) {
        QDir toolsDir(toolsDirPath);
        if (!toolsDir.exists()) {
            continue;
        }
        const QFileInfoList subdirs = toolsDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo &sub : subdirs) {
            registerProtonDir(sub.absoluteFilePath());
        }
    }

    std::sort(status.protonRuntimes.begin(), status.protonRuntimes.end(),
              [](const ProtonRuntime &a, const ProtonRuntime &b) {
                  auto rank = [](const QString &name) -> int {
                      const QString l = name.toLower();
                      if (l.contains(QStringLiteral("experimental"))) return 0;
                      if (l.contains(QStringLiteral("cachyos"))) return 1;
                      if (l.contains(QStringLiteral("ge-proton")) || l.contains(QStringLiteral("proton-ge"))) return 2;
                      if (l.contains(QStringLiteral("proton 10")) || l.contains(QStringLiteral("proton 9"))) return 3;
                      return 4;
                  };
                  const int ra = rank(a.name);
                  const int rb = rank(b.name);
                  if (ra != rb) return ra < rb;
                  return a.name > b.name;
              });

    if (status.compatDataPath.isEmpty() && !status.steamRoot.isEmpty()) {
        status.compatDataPath = status.steamRoot + QStringLiteral("/steamapps/compatdata/431960");
    }

    status.umuRunPath = QStandardPaths::findExecutable(QStringLiteral("umu-run"));
    status.gamescopePath = QStandardPaths::findExecutable(QStringLiteral("gamescope"));
    status.linuxWallpaperEnginePath = QStandardPaths::findExecutable(QStringLiteral("linux-wallpaperengine"));

    return status;
}

QString ProtonFinder::toWinePath(const QString &linuxPath) {
    QString clean = QDir::cleanPath(linuxPath);
    clean.replace(QLatin1Char('/'), QLatin1Char('\\'));
    if (!clean.startsWith(QLatin1Char('\\'))) {
        clean.prepend(QLatin1Char('\\'));
    }
    return QStringLiteral("Z:") + clean;
}

} // namespace wayloom
