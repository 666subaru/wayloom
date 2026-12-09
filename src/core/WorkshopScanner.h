#pragma once

#include "WallpaperItem.h"

#include <QStringList>
#include <QVector>

namespace wayloom {

class WorkshopScanner {
public:
    static QStringList discoverSteamRoots();
    static QStringList discoverSteamLibraries();

    QVector<WallpaperItem> scanAll(const QStringList &extraDirs = {}) const;
    WallpaperItem parseDirectory(const QString &dirPath, WallpaperSource source) const;
    WallpaperItem createFromVideoFile(const QString &videoPath) const;

private:
    QStringList parseLibraryFoldersVdf(const QString &vdfPath) const;
    void scanWallpaperRoot(const QString &rootDir,
                           WallpaperSource source,
                           QVector<WallpaperItem> &out,
                           QSet<QString> &seenIds) const;
};

} // namespace wayloom
