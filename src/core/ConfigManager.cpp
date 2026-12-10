#include "ConfigManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTextStream>

namespace wayloom {

QString ConfigManager::configFilePath() {
    const QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                           + QStringLiteral("/wayloom");
    QDir().mkpath(cfgDir);
    return cfgDir + QStringLiteral("/config.json");
}

void ConfigManager::syncAutostartDesktopFile(bool enabled) {
    const QString autostartDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                                 + QStringLiteral("/autostart");
    const QString desktopPath = autostartDir + QStringLiteral("/wayloom.desktop");
    if (!enabled) {
        QFile::remove(desktopPath);
        return;
    }

    QDir().mkpath(autostartDir);
    QFile f(desktopPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        // When running as an AppImage, point autostart to the persistent .AppImage path
        QString safeExec = qEnvironmentVariable("APPIMAGE");
        if (safeExec.isEmpty()) {
            safeExec = QCoreApplication::applicationFilePath();
        }
        safeExec.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        safeExec.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        safeExec.replace(QLatin1Char('$'), QStringLiteral("\\$"));
        safeExec.replace(QLatin1Char('`'), QStringLiteral("\\`"));
        safeExec.replace(QLatin1Char('%'), QStringLiteral("%%"));
        QTextStream ts(&f);
        ts << "[Desktop Entry]\n"
           << "Type=Application\n"
           << "Name=Wayloom\n"
           << "Comment=Hybrid Wayland Wallpaper Player\n"
           << "Exec=\"" << safeExec << "\" --restore --minimized\n"
           << "Icon=wayloom\n"
           << "Terminal=false\n"
           << "Categories=Utility;Graphics;\n"
           << "X-GNOME-Autostart-enabled=true\n";
    }
}

AppConfig ConfigManager::load() {
    AppConfig cfg;
    QFile file(configFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return cfg;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        return cfg;
    }

    const QJsonObject root = doc.object();
    cfg.language = root.value(QStringLiteral("language")).toString(QStringLiteral("auto"));
    cfg.qualityPreset = root.value(QStringLiteral("qualityPreset")).toString(QStringLiteral("auto"));
    cfg.preferredGpuPciId = root.value(QStringLiteral("preferredGpuPciId")).toString();
    cfg.onBatteryAction = root.value(QStringLiteral("onBatteryAction")).toString(QStringLiteral("fps30"));
    cfg.onFullscreenAction = root.value(QStringLiteral("onFullscreenAction")).toString(QStringLiteral("pause"));
    cfg.preferredProton = root.value(QStringLiteral("preferredProton")).toString();
    cfg.useHeadlessGamescope = root.value(QStringLiteral("useHeadlessGamescope")).toBool(true);
    cfg.minimizeToTray = root.value(QStringLiteral("minimizeToTray")).toBool(true);
    cfg.autostart = root.value(QStringLiteral("autostart")).toBool(false);

    for (const QJsonValue &v : root.value(QStringLiteral("customDirs")).toArray()) {
        if (v.isString()) cfg.customDirs.append(v.toString());
    }
    for (const QJsonValue &v : root.value(QStringLiteral("favorites")).toArray()) {
        if (v.isString()) cfg.favorites.insert(v.toString());
    }

    const QJsonObject wpProps = root.value(QStringLiteral("wallpaperProperties")).toObject();
    for (auto it = wpProps.begin(); it != wpProps.end(); ++it) {
        if (it.value().isObject()) {
            cfg.wallpaperProperties.insert(it.key(), it.value().toObject());
        }
    }

    if (root.contains(QStringLiteral("filters")) && root.value(QStringLiteral("filters")).isObject()) {
        const QJsonObject f = root.value(QStringLiteral("filters")).toObject();
        cfg.filters.showEveryone = f.value(QStringLiteral("showEveryone")).toBool(true);
        cfg.filters.showQuestionable = f.value(QStringLiteral("showQuestionable")).toBool(true);
        cfg.filters.showMature = f.value(QStringLiteral("showMature")).toBool(false);
        cfg.filters.showScene = f.value(QStringLiteral("showScene")).toBool(true);
        cfg.filters.showVideo = f.value(QStringLiteral("showVideo")).toBool(true);
        cfg.filters.showWeb = f.value(QStringLiteral("showWeb")).toBool(true);
        cfg.filters.showApplication = f.value(QStringLiteral("showApplication")).toBool(true);
        cfg.filters.showWorkshop = f.value(QStringLiteral("showWorkshop")).toBool(true);
        cfg.filters.showDefault = f.value(QStringLiteral("showDefault")).toBool(true);
        cfg.filters.showLocal = f.value(QStringLiteral("showLocal")).toBool(true);
        QString s = f.value(QStringLiteral("sortBy")).toString(QStringLiteral("title"));
        if (s == QLatin1String("title_asc")) s = QStringLiteral("title");
        else if (s == QLatin1String("title_desc")) { s = QStringLiteral("title"); cfg.filters.sortAscending = false; }
        else if (s == QLatin1String("size_desc")) s = QStringLiteral("size");
        else if (s == QLatin1String("date_desc")) s = QStringLiteral("updated");
        cfg.filters.sortBy = s;
        if (f.contains(QStringLiteral("sortAscending"))) {
            cfg.filters.sortAscending = f.value(QStringLiteral("sortAscending")).toBool(true);
        }
    }

    if (root.contains(QStringLiteral("playlist")) && root.value(QStringLiteral("playlist")).isObject()) {
        const QJsonObject pl = root.value(QStringLiteral("playlist")).toObject();
        for (const QJsonValue &v : pl.value(QStringLiteral("items")).toArray()) {
            if (v.isString()) cfg.playlist.items.append(v.toString());
        }
        cfg.playlist.intervalMinutes = qMax(1, pl.value(QStringLiteral("intervalMinutes")).toInt(15));
        cfg.playlist.shuffle = pl.value(QStringLiteral("shuffle")).toBool(false);
        cfg.playlist.pauseOnFullscreen = pl.value(QStringLiteral("pauseOnFullscreen")).toBool(true);
        cfg.playlist.active = pl.value(QStringLiteral("active")).toBool(false);

        const QJsonObject saved = pl.value(QStringLiteral("savedPlaylists")).toObject();
        for (auto it = saved.begin(); it != saved.end(); ++it) {
            QStringList list;
            for (const QJsonValue &v : it.value().toArray()) {
                if (v.isString()) list.append(v.toString());
            }
            cfg.playlist.savedPlaylists.insert(it.key(), list);
        }
    }

    const QJsonObject screensObj = root.value(QStringLiteral("screens")).toObject();
    for (auto it = screensObj.begin(); it != screensObj.end(); ++it) {
        const QJsonObject s = it.value().toObject();
        ScreenWallpaperConfig sc;
        sc.wallpaperDir = s.value(QStringLiteral("wallpaperDir")).toString();
        sc.filePath = s.value(QStringLiteral("filePath")).toString();
        sc.backendMode = backendModeFromString(s.value(QStringLiteral("backendMode")).toString());
        sc.scaleMode = scaleModeFromString(s.value(QStringLiteral("scaleMode")).toString());
        sc.volume = s.value(QStringLiteral("volume")).toInt(50);
        sc.muted = s.value(QStringLiteral("muted")).toBool(false);
        sc.fpsLimit = s.value(QStringLiteral("fpsLimit")).toInt(60);
        sc.playbackSpeed = s.value(QStringLiteral("playbackSpeed")).toDouble(1.0);
        sc.flipHorizontal = s.value(QStringLiteral("flipHorizontal")).toBool(false);
        sc.interactive = s.value(QStringLiteral("interactive")).toBool(false);
        cfg.screens.insert(it.key(), sc);
    }

    return cfg;
}

bool ConfigManager::save(const AppConfig &config) {
    QJsonObject root;
    root.insert(QStringLiteral("language"), config.language);
    root.insert(QStringLiteral("qualityPreset"), config.qualityPreset);
    root.insert(QStringLiteral("preferredGpuPciId"), config.preferredGpuPciId);
    root.insert(QStringLiteral("onBatteryAction"), config.onBatteryAction);
    root.insert(QStringLiteral("onFullscreenAction"), config.onFullscreenAction);
    root.insert(QStringLiteral("preferredProton"), config.preferredProton);
    root.insert(QStringLiteral("useHeadlessGamescope"), config.useHeadlessGamescope);
    root.insert(QStringLiteral("minimizeToTray"), config.minimizeToTray);
    root.insert(QStringLiteral("autostart"), config.autostart);

    QJsonArray dirs;
    for (const QString &d : config.customDirs) dirs.append(d);
    root.insert(QStringLiteral("customDirs"), dirs);

    QJsonArray favs;
    for (const QString &f : config.favorites) favs.append(f);
    root.insert(QStringLiteral("favorites"), favs);

    QJsonObject wpProps;
    for (auto it = config.wallpaperProperties.begin(); it != config.wallpaperProperties.end(); ++it) {
        wpProps.insert(it.key(), it.value());
    }
    root.insert(QStringLiteral("wallpaperProperties"), wpProps);

    QJsonObject flt;
    flt.insert(QStringLiteral("showEveryone"), config.filters.showEveryone);
    flt.insert(QStringLiteral("showQuestionable"), config.filters.showQuestionable);
    flt.insert(QStringLiteral("showMature"), config.filters.showMature);
    flt.insert(QStringLiteral("showScene"), config.filters.showScene);
    flt.insert(QStringLiteral("showVideo"), config.filters.showVideo);
    flt.insert(QStringLiteral("showWeb"), config.filters.showWeb);
    flt.insert(QStringLiteral("showApplication"), config.filters.showApplication);
    flt.insert(QStringLiteral("showWorkshop"), config.filters.showWorkshop);
    flt.insert(QStringLiteral("showDefault"), config.filters.showDefault);
    flt.insert(QStringLiteral("showLocal"), config.filters.showLocal);
    flt.insert(QStringLiteral("sortBy"), config.filters.sortBy);
    flt.insert(QStringLiteral("sortAscending"), config.filters.sortAscending);
    root.insert(QStringLiteral("filters"), flt);

    QJsonObject pl;
    QJsonArray plItems;
    for (const QString &p : config.playlist.items) plItems.append(p);
    pl.insert(QStringLiteral("items"), plItems);
    pl.insert(QStringLiteral("intervalMinutes"), config.playlist.intervalMinutes);
    pl.insert(QStringLiteral("shuffle"), config.playlist.shuffle);
    pl.insert(QStringLiteral("pauseOnFullscreen"), config.playlist.pauseOnFullscreen);
    pl.insert(QStringLiteral("active"), config.playlist.active);

    QJsonObject savedPl;
    for (auto it = config.playlist.savedPlaylists.begin(); it != config.playlist.savedPlaylists.end(); ++it) {
        QJsonArray arr;
        for (const QString &item : it.value()) arr.append(item);
        savedPl.insert(it.key(), arr);
    }
    pl.insert(QStringLiteral("savedPlaylists"), savedPl);
    root.insert(QStringLiteral("playlist"), pl);

    QJsonObject screensObj;
    for (auto it = config.screens.begin(); it != config.screens.end(); ++it) {
        const ScreenWallpaperConfig &sc = it.value();
        QJsonObject s;
        s.insert(QStringLiteral("wallpaperDir"), sc.wallpaperDir);
        s.insert(QStringLiteral("filePath"), sc.filePath);
        s.insert(QStringLiteral("backendMode"), backendModeToString(sc.backendMode));
        s.insert(QStringLiteral("scaleMode"), scaleModeToString(sc.scaleMode));
        s.insert(QStringLiteral("volume"), sc.volume);
        s.insert(QStringLiteral("muted"), sc.muted);
        s.insert(QStringLiteral("fpsLimit"), sc.fpsLimit);
        s.insert(QStringLiteral("playbackSpeed"), sc.playbackSpeed);
        s.insert(QStringLiteral("flipHorizontal"), sc.flipHorizontal);
        s.insert(QStringLiteral("interactive"), sc.interactive);
        screensObj.insert(it.key(), s);
    }
    root.insert(QStringLiteral("screens"), screensObj);

    QFile file(configFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

} // namespace wayloom
