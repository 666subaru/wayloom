#include "WorkshopScanner.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

namespace wayloom {

namespace {
const QStringList kVideoExtensions = {
    QStringLiteral("mp4"), QStringLiteral("webm"), QStringLiteral("mkv"),
    QStringLiteral("mov"), QStringLiteral("avi"),  QStringLiteral("m4v")
};

qint64 computeDirectorySizeQuick(const QString &dirPath) {
    qint64 total = 0;
    QDirIterator it(dirPath, QDir::Files, QDirIterator::Subdirectories);
    int filesCounted = 0;
    while (it.hasNext() && filesCounted < 250) {
        it.next();
        total += it.fileInfo().size();
        ++filesCounted;
    }
    return total;
}
} // namespace

QStringList WorkshopScanner::discoverSteamRoots() {
    const QString home = QDir::homePath();
    const QStringList candidates = {
        home + QStringLiteral("/.local/share/Steam"),
        home + QStringLiteral("/.steam/steam"),
        home + QStringLiteral("/.steam/root"),
        home + QStringLiteral("/.var/app/com.valvesoftware.Steam/.local/share/Steam"),
        home + QStringLiteral("/.var/app/com.valvesoftware.Steam/.steam/steam")
    };

    QStringList roots;
    QSet<QString> canonicalSeen;
    for (const QString &path : candidates) {
        QFileInfo info(path);
        if (info.exists() && info.isDir()) {
            const QString canonical = info.canonicalFilePath();
            if (!canonical.isEmpty() && !canonicalSeen.contains(canonical)) {
                canonicalSeen.insert(canonical);
                roots.append(canonical);
            }
        }
    }
    return roots;
}

QStringList WorkshopScanner::parseLibraryFoldersVdf(const QString &vdfPath) const {
    QStringList paths;
    QFile file(vdfPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return paths;
    }

    const QString text = QString::fromUtf8(file.readAll());
    static const QRegularExpression re(QStringLiteral(R"re("path"\s+"([^"]+)")re"));
    QRegularExpressionMatchIterator it = re.globalMatch(text);
    while (it.hasNext()) {
        QRegularExpressionMatch match = it.next();
        QString libPath = match.captured(1);
        libPath.replace(QStringLiteral("\\\\"), QStringLiteral("/"));
        QFileInfo info(libPath);
        if (info.exists() && info.isDir()) {
            paths.append(info.canonicalFilePath());
        }
    }
    return paths;
}

QStringList WorkshopScanner::discoverSteamLibraries() {
    WorkshopScanner scanner;
    QStringList libraries;
    QSet<QString> seen;

    const QStringList roots = discoverSteamRoots();
    for (const QString &root : roots) {
        if (!seen.contains(root)) {
            seen.insert(root);
            libraries.append(root);
        }

        const QStringList vdfCandidates = {
            root + QStringLiteral("/steamapps/libraryfolders.vdf"),
            root + QStringLiteral("/config/libraryfolders.vdf")
        };
        for (const QString &vdf : vdfCandidates) {
            for (const QString &lib : scanner.parseLibraryFoldersVdf(vdf)) {
                if (!seen.contains(lib)) {
                    seen.insert(lib);
                    libraries.append(lib);
                }
            }
        }
    }
    return libraries;
}

WallpaperItem WorkshopScanner::parseDirectory(const QString &dirPath, WallpaperSource source) const {
    WallpaperItem item;
    QDir dir(dirPath);
    if (!dir.exists()) {
        return item;
    }

    const QString jsonPath = dir.filePath(QStringLiteral("project.json"));
    QFile file(jsonPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return item;
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return item;
    }

    const QJsonObject obj = doc.object();
    const QFileInfo jsonFi(jsonPath);
    const QFileInfo dirFi(dirPath);
    item.id = dir.dirName();
    item.dirPath = dir.canonicalPath();
    item.projectJsonPath = jsonFi.canonicalFilePath();
    item.source = source;
    item.lastModified = jsonFi.lastModified();
    item.subscribedTime = dirFi.birthTime().isValid() ? dirFi.birthTime() : dirFi.lastModified();
    item.title = obj.value(QStringLiteral("title")).toString().trimmed();
    if (item.title.isEmpty()) {
        item.title = item.id;
    }
    item.description = obj.value(QStringLiteral("description")).toString();
    item.type = wallpaperTypeFromString(obj.value(QStringLiteral("type")).toString());
    item.contentRatingRaw = obj.value(QStringLiteral("contentrating")).toString();

    // Strictly confine relative paths from project.json inside the wallpaper's own directory
    const QString safeDirPrefix = item.dirPath + QLatin1Char('/');
    auto resolveConfinedPath = [&](const QString &relPath) -> QString {
        if (relPath.isEmpty() || QDir::isAbsolutePath(relPath)) {
            return {};
        }
        const QString candidate = dir.filePath(relPath);
        const QFileInfo cfi(candidate);
        if (!cfi.exists()) {
            return {};
        }
        const QString canon = cfi.canonicalFilePath();
        if (canon.isEmpty() || !canon.startsWith(safeDirPrefix)) {
            return {};
        }
        return canon;
    };

    const QString relFile = obj.value(QStringLiteral("file")).toString();
    if (!relFile.isEmpty()) {
        item.filePath = resolveConfinedPath(relFile);
    }

    if (item.type == WallpaperType::Unknown && !item.filePath.isEmpty()) {
        const QString ext = QFileInfo(item.filePath).suffix().toLower();
        if (kVideoExtensions.contains(ext)) {
            item.type = WallpaperType::Video;
        } else if (ext == QLatin1String("html") || ext == QLatin1String("htm")) {
            item.type = WallpaperType::Web;
        } else if (ext == QLatin1String("json") || ext == QLatin1String("pkg")) {
            item.type = WallpaperType::Scene;
        } else if (ext == QLatin1String("exe")) {
            item.type = WallpaperType::Application;
        }
    }

    const QString relPreview = obj.value(QStringLiteral("preview")).toString();
    item.previewPath = resolveConfinedPath(relPreview);
    if (item.previewPath.isEmpty()) {
        for (const QString &fallback : {QStringLiteral("preview.jpg"), QStringLiteral("preview.png"), QStringLiteral("preview.gif")}) {
            item.previewPath = resolveConfinedPath(fallback);
            if (!item.previewPath.isEmpty()) {
                break;
            }
        }
    }

    const QJsonArray tagsArr = obj.value(QStringLiteral("tags")).toArray();
    for (const QJsonValue &v : tagsArr) {
        if (v.isString()) {
            const QString t = v.toString().trimmed();
            if (!t.isEmpty()) {
                item.tags.append(t);
            }
        }
    }

    item.detectedAgeRating = inferAgeRating(item.contentRatingRaw, item.title, item.tags, source);
    item.ageRating = item.detectedAgeRating;
    item.ageRatingOverridden = false;
    item.sizeBytes = computeDirectorySizeQuick(item.dirPath);

    const QJsonObject general = obj.value(QStringLiteral("general")).toObject();
    if (general.contains(QStringLiteral("properties")) && general.value(QStringLiteral("properties")).isObject()) {
        item.properties = general.value(QStringLiteral("properties")).toObject();
    }

    return item;
}

WallpaperItem WorkshopScanner::createFromVideoFile(const QString &videoPath) const {
    WallpaperItem item;
    QFileInfo fi(videoPath);
    if (!fi.exists() || !fi.isFile()) {
        return item;
    }
    item.id = QStringLiteral("local_") + QString::number(qHash(fi.canonicalFilePath()), 16);
    item.title = fi.completeBaseName();
    item.type = WallpaperType::Video;
    item.detectedAgeRating = inferAgeRating(QString(), item.title, item.tags, WallpaperSource::LocalCustom);
    item.ageRating = item.detectedAgeRating;
    item.ageRatingOverridden = false;
    item.source = WallpaperSource::LocalCustom;
    item.dirPath = fi.absolutePath();
    item.filePath = fi.canonicalFilePath();
    item.sizeBytes = fi.size();
    item.subscribedTime = fi.birthTime().isValid() ? fi.birthTime() : fi.lastModified();
    item.lastModified = fi.lastModified();
    return item;
}

void WorkshopScanner::scanWallpaperRoot(const QString &rootDir,
                                        WallpaperSource source,
                                        QVector<WallpaperItem> &out,
                                        QSet<QString> &seenIds) const {
    QDir root(rootDir);
    if (!root.exists()) {
        return;
    }

    const QFileInfoList entries = root.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        if (entry.isDir()) {
            WallpaperItem item = parseDirectory(entry.absoluteFilePath(), source);
            if (item.isValid() && !seenIds.contains(item.dirPath)) {
                seenIds.insert(item.dirPath);
                out.append(std::move(item));
            }
        } else if (source == WallpaperSource::LocalCustom && entry.isFile()) {
            if (kVideoExtensions.contains(entry.suffix().toLower())) {
                WallpaperItem item = createFromVideoFile(entry.absoluteFilePath());
                if (item.isValid() && !seenIds.contains(item.filePath)) {
                    seenIds.insert(item.filePath);
                    out.append(std::move(item));
                }
            }
        }
    }
}

QVector<WallpaperItem> WorkshopScanner::scanAll(const QStringList &extraDirs) const {
    QVector<WallpaperItem> items;
    QSet<QString> seen;

    const QStringList libs = discoverSteamLibraries();
    for (const QString &lib : libs) {
        scanWallpaperRoot(lib + QStringLiteral("/steamapps/workshop/content/431960"),
                          WallpaperSource::SteamWorkshop, items, seen);
        scanWallpaperRoot(lib + QStringLiteral("/steamapps/common/wallpaper_engine/projects/defaultprojects"),
                          WallpaperSource::DefaultPreset, items, seen);
        scanWallpaperRoot(lib + QStringLiteral("/steamapps/common/wallpaper_engine/projects/myprojects"),
                          WallpaperSource::LocalCustom, items, seen);
    }

    for (const QString &dir : extraDirs) {
        scanWallpaperRoot(dir, WallpaperSource::LocalCustom, items, seen);
    }

    std::sort(items.begin(), items.end(), [](const WallpaperItem &a, const WallpaperItem &b) {
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });

    return items;
}

} // namespace wayloom
