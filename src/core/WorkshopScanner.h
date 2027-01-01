#pragma once

#include "WallpaperItem.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <QVector>

namespace wayloom {

class WorkshopScanner {
public:
    static QStringList discoverSteamRoots();
    static QStringList discoverSteamLibraries();

    // Authoritative Steam Workshop age-rating lookup:
    // merges Steam's read-only local workshopcache.json with Wayloom's persistent
    // Steam API ratings cache (~/.cache/wayloom/workshop_ratings.json).
    static QString workshopRatingsCachePath();
    static QHash<QString, AgeRating> loadWorkshopRatingsCache(qint64 *lastSyncUtcOut = nullptr,
                                                              QSet<QString> *checkedIdsOut = nullptr);
    static bool saveWorkshopRatingsCache(const QHash<QString, AgeRating> &ratings,
                                         const QSet<QString> &checkedIds,
                                         qint64 lastSyncUtc);
    static QHash<QString, AgeRating> loadSteamWorkshopRatings(const QStringList &steamLibraries = {});
    static AgeRating parseRatingFromWorkshopTags(const QStringList &tags);

    QVector<WallpaperItem> scanAll(const QStringList &extraDirs = {}) const;
    WallpaperItem parseDirectory(const QString &dirPath, WallpaperSource source) const;
    WallpaperItem createFromVideoFile(const QString &videoPath) const;

private:
    QStringList parseLibraryFoldersVdf(const QString &vdfPath) const;
    WallpaperItem parseDirectoryWithRatings(const QString &dirPath,
                                            WallpaperSource source,
                                            const QHash<QString, AgeRating> *steamRatings) const;
    void scanWallpaperRoot(const QString &rootDir,
                           WallpaperSource source,
                           QVector<WallpaperItem> &out,
                           QSet<QString> &seenIds,
                           const QHash<QString, AgeRating> *steamRatings) const;
};

} // namespace wayloom
