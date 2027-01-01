#include "WorkshopScanner.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

namespace wayloom {

namespace {
const QStringList kVideoExtensions = {
    QStringLiteral("mp4"), QStringLiteral("webm"), QStringLiteral("mkv"),
    QStringLiteral("mov"), QStringLiteral("avi"),  QStringLiteral("m4v")
};

bool isDigitsOnlyId(const QString &id) {
    if (id.isEmpty()) {
        return false;
    }
    for (const QChar c : id) {
        if (!c.isDigit()) {
            return false;
        }
    }
    return true;
}

void parseSteamWorkshopCacheFile(const QString &jsonPath, QHash<QString, AgeRating> &out) {
    // Strictly read-only: never write or modify anything inside Steam's directory tree
    QFile file(jsonPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    // Guard against unexpectedly huge files (workshopcache.json is ~1 MB for ~1000 items)
    if (file.size() <= 0 || file.size() > 64 * 1024 * 1024) {
        return;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return;
    }
    const QJsonArray wallpapers = doc.object().value(QStringLiteral("wallpapers")).toArray();
    for (const QJsonValue &val : wallpapers) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        QString wid;
        const QJsonValue rawId = obj.value(QStringLiteral("workshopid"));
        if (rawId.isString()) {
            wid = rawId.toString().trimmed();
        } else if (rawId.isDouble()) {
            const qint64 num = rawId.toInteger(-1);
            if (num > 0) {
                wid = QString::number(num);
            }
        }
        if (!isDigitsOnlyId(wid)) {
            continue;
        }

        QStringList tags;
        const QJsonValue rawTags = obj.value(QStringLiteral("tags"));
        if (rawTags.isString()) {
            const QStringList parts = rawTags.toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (const QString &p : parts) {
                tags.append(p.trimmed());
            }
        } else if (rawTags.isArray()) {
            for (const QJsonValue &tv : rawTags.toArray()) {
                if (tv.isString()) {
                    tags.append(tv.toString().trimmed());
                }
            }
        }

        const AgeRating rating = WorkshopScanner::parseRatingFromWorkshopTags(tags);
        if (rating != AgeRating::Unknown) {
            out.insert(wid, rating);
        }
    }
}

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

AgeRating WorkshopScanner::parseRatingFromWorkshopTags(const QStringList &tags) {
    // If multiple rating tokens ever appear, fail-closed: Mature > Questionable > Everyone
    bool hasEveryone = false;
    bool hasQuestionable = false;
    for (const QString &raw : tags) {
        const QString t = raw.trimmed().toLower();
        if (t == QLatin1String("mature")) {
            return AgeRating::Mature;
        }
        if (t == QLatin1String("questionable")) {
            hasQuestionable = true;
        } else if (t == QLatin1String("everyone")) {
            hasEveryone = true;
        }
    }
    if (hasQuestionable) {
        return AgeRating::Questionable;
    }
    if (hasEveryone) {
        return AgeRating::Everyone;
    }
    return AgeRating::Unknown;
}

QString WorkshopScanner::workshopRatingsCachePath() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    const QString dir = (!base.isEmpty() ? base : (QDir::homePath() + QStringLiteral("/.cache")))
                        + QStringLiteral("/wayloom");
    return dir + QStringLiteral("/workshop_ratings.json");
}

QHash<QString, AgeRating> WorkshopScanner::loadWorkshopRatingsCache(qint64 *lastSyncUtcOut,
                                                                    QSet<QString> *checkedIdsOut) {
    QHash<QString, AgeRating> ratings;
    if (lastSyncUtcOut) {
        *lastSyncUtcOut = 0;
    }
    if (checkedIdsOut) {
        checkedIdsOut->clear();
    }

    QFile file(workshopRatingsCachePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return ratings;
    }
    if (file.size() <= 0 || file.size() > 16 * 1024 * 1024) {
        return ratings;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return ratings;
    }

    const QJsonObject root = doc.object();
    if (lastSyncUtcOut) {
        *lastSyncUtcOut = root.value(QStringLiteral("lastSyncUtc")).toInteger(0);
    }

    const QJsonObject ratingsObj = root.value(QStringLiteral("ratings")).toObject();
    for (auto it = ratingsObj.constBegin(); it != ratingsObj.constEnd(); ++it) {
        const QString wid = it.key().trimmed();
        if (!isDigitsOnlyId(wid)) {
            continue;
        }
        const QString val = it.value().toString().trimmed().toLower();
        if (checkedIdsOut) {
            checkedIdsOut->insert(wid);
        }
        if (val == QLatin1String("none") || val.isEmpty()) {
            continue;
        }
        const AgeRating r = ageRatingFromString(val);
        if (r != AgeRating::Unknown) {
            ratings.insert(wid, r);
        }
    }
    return ratings;
}

bool WorkshopScanner::saveWorkshopRatingsCache(const QHash<QString, AgeRating> &ratings,
                                               const QSet<QString> &checkedIds,
                                               qint64 lastSyncUtc) {
    const QString path = workshopRatingsCachePath();
    QDir().mkpath(QFileInfo(path).absolutePath());

    QJsonObject ratingsObj;
    for (const QString &wid : checkedIds) {
        if (isDigitsOnlyId(wid) && !ratings.contains(wid)) {
            ratingsObj.insert(wid, QStringLiteral("none"));
        }
    }
    for (auto it = ratings.constBegin(); it != ratings.constEnd(); ++it) {
        if (isDigitsOnlyId(it.key()) && it.value() != AgeRating::Unknown) {
            ratingsObj.insert(it.key(), ageRatingToString(it.value()));
        }
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("lastSyncUtc"), static_cast<qint64>(lastSyncUtc));
    root.insert(QStringLiteral("ratings"), ratingsObj);

    QSaveFile save(path);
    save.setDirectWriteFallback(false);
    if (!save.open(QIODevice::WriteOnly)) {
        return false;
    }
    save.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (save.write(payload) != payload.size()) {
        save.cancelWriting();
        return false;
    }
    return save.commit();
}

QHash<QString, AgeRating> WorkshopScanner::loadSteamWorkshopRatings(const QStringList &steamLibraries) {
    static QMutex s_mutex;
    static QString s_cachedSig;
    static QHash<QString, AgeRating> s_cachedRatings;

    const QStringList libs = steamLibraries.isEmpty() ? discoverSteamLibraries() : steamLibraries;
    QStringList steamCacheFiles;
    for (const QString &lib : libs) {
        const QString p = lib + QStringLiteral("/steamapps/common/wallpaper_engine/bin/workshopcache.json");
        if (QFileInfo::exists(p)) {
            steamCacheFiles.append(p);
        }
    }
    const QString apiCacheFile = workshopRatingsCachePath();

    // Build a fast staleness signature from file paths, sizes, and mtimes
    QString sig;
    auto appendFileSig = [&](const QString &p) {
        const QFileInfo fi(p);
        if (fi.exists()) {
            sig += p + QLatin1Char('|') + QString::number(fi.size())
                 + QLatin1Char('|') + QString::number(fi.lastModified().toMSecsSinceEpoch())
                 + QLatin1Char(';');
        }
    };
    for (const QString &p : steamCacheFiles) {
        appendFileSig(p);
    }
    appendFileSig(apiCacheFile);

    QMutexLocker lock(&s_mutex);
    if (sig == s_cachedSig) {
        return s_cachedRatings;
    }

    QHash<QString, AgeRating> merged;
    // 1. Offline authoritative Steam metadata from Wallpaper Engine's workshopcache.json (read-only)
    for (const QString &p : steamCacheFiles) {
        parseSteamWorkshopCacheFile(p, merged);
    }
    // 2. Overlay fresher Steam Workshop API cache (~/.cache/wayloom/workshop_ratings.json)
    const QHash<QString, AgeRating> apiRatings = loadWorkshopRatingsCache();
    for (auto it = apiRatings.constBegin(); it != apiRatings.constEnd(); ++it) {
        if (it.value() != AgeRating::Unknown) {
            merged.insert(it.key(), it.value());
        }
    }

    s_cachedSig = sig;
    s_cachedRatings = merged;
    return s_cachedRatings;
}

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
    if (source == WallpaperSource::SteamWorkshop) {
        const QHash<QString, AgeRating> steamRatings = loadSteamWorkshopRatings();
        return parseDirectoryWithRatings(dirPath, source, &steamRatings);
    }
    return parseDirectoryWithRatings(dirPath, source, nullptr);
}

WallpaperItem WorkshopScanner::parseDirectoryWithRatings(const QString &dirPath,
                                                         WallpaperSource source,
                                                         const QHash<QString, AgeRating> *steamRatings) const {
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

    AgeRating detected = inferAgeRating(item.contentRatingRaw, item.title, item.tags, source);
    if (source == WallpaperSource::SteamWorkshop && steamRatings && isDigitsOnlyId(item.id)) {
        const auto srIt = steamRatings->constFind(item.id);
        if (srIt != steamRatings->constEnd() && srIt.value() != AgeRating::Unknown) {
            detected = srIt.value();
        }
    }
    item.detectedAgeRating = detected;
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
                                        QSet<QString> &seenIds,
                                        const QHash<QString, AgeRating> *steamRatings) const {
    QDir root(rootDir);
    if (!root.exists()) {
        return;
    }

    const QFileInfoList entries = root.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        if (entry.isDir()) {
            WallpaperItem item = parseDirectoryWithRatings(entry.absoluteFilePath(), source, steamRatings);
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
    const QHash<QString, AgeRating> steamRatings = loadSteamWorkshopRatings(libs);
    for (const QString &lib : libs) {
        scanWallpaperRoot(lib + QStringLiteral("/steamapps/workshop/content/431960"),
                          WallpaperSource::SteamWorkshop, items, seen, &steamRatings);
        scanWallpaperRoot(lib + QStringLiteral("/steamapps/common/wallpaper_engine/projects/defaultprojects"),
                          WallpaperSource::DefaultPreset, items, seen, nullptr);
        scanWallpaperRoot(lib + QStringLiteral("/steamapps/common/wallpaper_engine/projects/myprojects"),
                          WallpaperSource::LocalCustom, items, seen, nullptr);
    }

    for (const QString &dir : extraDirs) {
        scanWallpaperRoot(dir, WallpaperSource::LocalCustom, items, seen, nullptr);
    }

    std::sort(items.begin(), items.end(), [](const WallpaperItem &a, const WallpaperItem &b) {
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });

    return items;
}

} // namespace wayloom
