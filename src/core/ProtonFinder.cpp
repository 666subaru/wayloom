#include "ProtonFinder.h"
#include "WorkshopScanner.h"

#include <QCollator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>

namespace wayloom {

namespace {
int parseProtonMajorVersion(const QDir &dir, const QString &fallbackName) {
    auto extractFromString = [](const QString &s) -> int {
        static const QRegularExpression namedRe(
            QStringLiteral(R"((?:proton|experimental|dwproton|cachyos|sarek|em)[-_ ]*(\d+))"),
            QRegularExpression::CaseInsensitiveOption);
        const auto m = namedRe.match(s);
        if (m.hasMatch()) {
            return m.captured(1).toInt();
        }
        static const QRegularExpression numRe(QStringLiteral(R"(\b(\d{1,2})\.\d+)"));
        const auto m2 = numRe.match(s);
        if (m2.hasMatch()) {
            return m2.captured(1).toInt();
        }
        return 0;
    };

    QFile vf(dir.filePath(QStringLiteral("version")));
    if (vf.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QString txt = QString::fromUtf8(vf.readAll()).trimmed();
        // Format: "<timestamp> <version-label>", e.g. "1774238111 GE-Proton10-34"
        const int sp = txt.indexOf(QLatin1Char(' '));
        const QString label = (sp >= 0) ? txt.mid(sp + 1).trimmed() : txt;
        const int v = extractFromString(label);
        if (v > 0) {
            return v;
        }
    }
    return extractFromString(fallbackName);
}

bool detectFullMediaCodecs(const QString &name, const QDir &dir) {
    const QString l = name.toLower();
    if (l.contains(QStringLiteral("ge-proton")) ||
        l.contains(QStringLiteral("proton-ge")) ||
        l.contains(QStringLiteral("cachyos")) ||
        l.contains(QStringLiteral("dwproton")) ||
        l.contains(QStringLiteral("dw-proton")) ||
        l.contains(QStringLiteral("sarek"))) {
        return true;
    }
    QFile vf(dir.filePath(QStringLiteral("version")));
    if (vf.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QString vl = QString::fromUtf8(vf.readAll()).toLower();
        if (vl.contains(QStringLiteral("ge-proton")) ||
            vl.contains(QStringLiteral("proton-ge")) ||
            vl.contains(QStringLiteral("cachyos")) ||
            vl.contains(QStringLiteral("dwproton"))) {
            return true;
        }
    }
    return false;
}

int protonRuntimeRank(const ProtonRuntime &rt) {
    // Wine 11+ (Proton 11, Experimental 11, GE-Proton11, DW-Proton 11) hits an upstream
    // Media Foundation (mfmp4srcsnk/IMFMediaSource) 0xC0000005 crash on Wallpaper Engine
    // Scene wallpapers with embedded MP4 video textures.
    // Prefer Wine 10/9 runtimes with full H.264/HEVC codecs (GE-Proton10-xx) first.
    if (rt.isVideoTextureSafe() && rt.hasFullMediaCodecs) return 0;
    if (rt.isVideoTextureSafe()) return 1;
    if (rt.hasFullMediaCodecs) return 2;
    if (rt.name.contains(QStringLiteral("experimental"), Qt::CaseInsensitive)) return 3;
    return 4;
}
} // namespace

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
                const int majorVer = parseProtonMajorVersion(d, d.dirName());
                const bool fullCodecs = detectFullMediaCodecs(d.dirName(), d);
                status.protonRuntimes.append({
                    d.dirName(),
                    QFileInfo(dirPath).canonicalFilePath(),
                    canonical,
                    requiresSlr,
                    majorVer,
                    fullCodecs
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

    QCollator natCollator;
    natCollator.setNumericMode(true);
    std::sort(status.protonRuntimes.begin(), status.protonRuntimes.end(),
              [&natCollator](const ProtonRuntime &a, const ProtonRuntime &b) {
                  const int ra = protonRuntimeRank(a);
                  const int rb = protonRuntimeRank(b);
                  if (ra != rb) return ra < rb;
                  if (a.majorVersion != b.majorVersion) return a.majorVersion > b.majorVersion;
                  return natCollator.compare(a.name, b.name) > 0;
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

ProtonRuntime ProtonFinder::findBestVideoTextureSafeRuntime(const QVector<ProtonRuntime> &runtimes) {
    for (const ProtonRuntime &rt : runtimes) {
        if (rt.isVideoTextureSafe() && rt.hasFullMediaCodecs) {
            return rt;
        }
    }
    for (const ProtonRuntime &rt : runtimes) {
        if (rt.isVideoTextureSafe()) {
            return rt;
        }
    }
    return {};
}

} // namespace wayloom
