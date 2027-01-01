#include "ConfigManager.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTextStream>

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace wayloom {

namespace {
constexpr qint64 kMaxConfigBytes = 16 * 1024 * 1024; // 16 MiB safety bound

bool fsyncFd(int fd) {
    while (::fsync(fd) != 0) {
        if (errno == EINTR) {
            continue;
        }
        // Pseudo-filesystems that don't support fsync return EINVAL/EROFS; real disk errors fail.
        if (errno == EINVAL || errno == EROFS) {
            return true;
        }
        return false;
    }
    return true;
}

void fsyncParentDirectory(const QString &dirPath) {
    const QByteArray dirNative = QFile::encodeName(dirPath);
    const int dirFd = ::open(dirNative.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirFd >= 0) {
        (void)fsyncFd(dirFd);
        ::close(dirFd);
    }
}

bool writeAll(int fd, const QByteArray &data) {
    const char *ptr = data.constData();
    qint64 remaining = data.size();
    while (remaining > 0) {
        const ssize_t n = ::write(fd, ptr, static_cast<size_t>(remaining));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        ptr += n;
        remaining -= n;
    }
    return true;
}

// Follows a symlinked file (e.g. a dotfiles setup) to the file it points at, so that rename(2) replaces
// the real file and leaves the link in place. Also resolves a link whose target does not exist yet.
QString resolveSymlink(const QString &path) {
    const QFileInfo fi(path);
    if (!fi.isSymLink()) {
        return path;
    }
    const QString canonical = fi.canonicalFilePath();
    return canonical.isEmpty() ? fi.symLinkTarget() : canonical;
}

// Crash- and power-loss-safe atomic file writer:
// 1. Creates a sibling temp file with O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC directly at target mode
// 2. Writes full payload handling EINTR/short writes
// 3. fsync()s file data+metadata to storage before close()
// 4. Atomically swaps via rename(2)
// 5. fsync()s parent directory so the rename entry is durable across power cuts
bool atomicWriteFile(const QString &path, const QByteArray &data, mode_t mode) {
    const QString targetPath = resolveSymlink(path);
    const QString dirPath = QFileInfo(targetPath).absolutePath();
    // Only create our own directory. A link into a missing directory (e.g. an unmounted drive) must fail.
    if (targetPath == path ? !QDir().mkpath(dirPath) : !QDir(dirPath).exists()) {
        return false;
    }

    const QByteArray targetNative = QFile::encodeName(targetPath);
    const qint64 pid = QCoreApplication::applicationPid();

    int fd = -1;
    QByteArray tmpNative;
    for (int attempt = 0; attempt < 32; ++attempt) {
        const quint64 randVal = QRandomGenerator::global()->generate64();
        const QString tmpPath = QStringLiteral("%1.tmp.%2.%3")
                                    .arg(targetPath)
                                    .arg(pid)
                                    .arg(randVal, 16, 16, QLatin1Char('0'));
        tmpNative = QFile::encodeName(tmpPath);
        fd = ::open(tmpNative.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
        if (fd >= 0) {
            break;
        }
        if (errno != EEXIST) {
            return false;
        }
    }
    if (fd < 0) {
        return false;
    }

    // Ensure exact permissions regardless of process umask
    (void)::fchmod(fd, mode);

    const bool wroteOk = writeAll(fd, data);
    const bool syncedOk = wroteOk && fsyncFd(fd);
    const bool closedOk = (::close(fd) == 0);
    if (!wroteOk || !syncedOk || !closedOk) {
        ::unlink(tmpNative.constData());
        return false;
    }

    if (::rename(tmpNative.constData(), targetNative.constData()) != 0) {
        ::unlink(tmpNative.constData());
        return false;
    }

    fsyncParentDirectory(dirPath);
    return true;
}

bool readValidJsonObject(const QString &path, QJsonObject &outObj, QByteArray *rawOut = nullptr) {
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    if (file.size() <= 0 || file.size() > kMaxConfigBytes) {
        return false;
    }
    const QByteArray raw = file.read(kMaxConfigBytes + 1);
    if (raw.isEmpty() || raw.size() > kMaxConfigBytes) {
        return false;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    outObj = doc.object();
    if (rawOut) {
        *rawOut = raw;
    }
    return true;
}

// Removes temp files a crashed atomicWriteFile() left next to the file
void cleanupStaleTempFiles(const QString &path) {
    const QFileInfo target(resolveSymlink(path));
    const QFileInfoList entries = QDir(target.absolutePath()).entryInfoList(
        {target.fileName() + QStringLiteral(".tmp.*")}, QDir::Files | QDir::NoSymLinks);
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addSecs(-60);
    for (const QFileInfo &fi : entries) {
        if (fi.lastModified().toUTC() < cutoff) {
            QFile::remove(fi.absoluteFilePath());
        }
    }
}
} // namespace

QString ConfigManager::configFilePath() {
    const QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                           + QStringLiteral("/wayloom");
    QDir().mkpath(cfgDir);
    (void)::chmod(QFile::encodeName(cfgDir).constData(), 0700);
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

    QString content;
    QTextStream ts(&content);
    ts << "[Desktop Entry]\n"
       << "Type=Application\n"
       << "Name=Wayloom\n"
       << "Comment=Hybrid Wayland Wallpaper Player\n"
       << "Exec=\"" << safeExec << "\" --restore --minimized\n"
       << "Icon=wayloom\n"
       << "Terminal=false\n"
       << "Categories=Utility;Graphics;\n"
       << "X-KDE-autostart-phase=2\n"
       << "X-KDE-StartupNotify=false\n"
       << "X-GNOME-Autostart-enabled=true\n"
       << "X-GNOME-Autostart-Delay=3\n";
    atomicWriteFile(desktopPath, content.toUtf8(), 0644);
}

AppConfig ConfigManager::load() {
    AppConfig cfg;
    const QString cfgPath = configFilePath();
    const QString bakPath = cfgPath + QStringLiteral(".bak");
    cleanupStaleTempFiles(cfgPath);
    cleanupStaleTempFiles(bakPath);

    QJsonObject root;
    if (!readValidJsonObject(cfgPath, root)) {
        // save() never leaves config.json missing, not even after a crash. If it is missing, this is a first
        // run or the user deleted it to reset the settings, so do not bring the old ones back.
        if (!QFileInfo::exists(cfgPath)) {
            return cfg;
        }

        qWarning() << "[ConfigManager] Primary config.json is empty or corrupted; attempting backup recovery.";
        QFile broken(cfgPath);
        if (broken.open(QIODevice::ReadOnly)) {
            const QByteArray brokenBytes = broken.read(kMaxConfigBytes);
            if (!brokenBytes.isEmpty()) {
                atomicWriteFile(cfgPath + QStringLiteral(".corrupt"), brokenBytes, 0600);
            }
        }

        QByteArray bakRaw;
        if (readValidJsonObject(bakPath, root, &bakRaw)) {
            qWarning() << "[ConfigManager] Recovered configuration cleanly from" << bakPath;
            atomicWriteFile(cfgPath, bakRaw, 0600);
        } else {
            return cfg;
        }
    }

    cfg.displayMode = displayModeFromString(root.value(QStringLiteral("displayMode")).toString());
    cfg.playlistSyncAllScreens = root.value(QStringLiteral("playlistSyncAllScreens")).toBool(false);
    cfg.cardSizeMode = qBound(0, root.value(QStringLiteral("cardSizeMode")).toInt(1), 2);
    cfg.language = root.value(QStringLiteral("language")).toString(QStringLiteral("auto"));
    cfg.qualityPreset = root.value(QStringLiteral("qualityPreset")).toString(QStringLiteral("auto"));
    cfg.sceneQuality = root.value(QStringLiteral("sceneQuality")).toString(QStringLiteral("auto"));
    cfg.preferredGpuPciId = root.value(QStringLiteral("preferredGpuPciId")).toString();
    cfg.onBatteryAction = root.value(QStringLiteral("onBatteryAction")).toString(QStringLiteral("fps30"));
    cfg.onFullscreenAction = root.value(QStringLiteral("onFullscreenAction")).toString(QStringLiteral("pause"));
    cfg.muteOnOtherAudio = root.value(QStringLiteral("muteOnOtherAudio")).toBool(true);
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

    const QJsonObject ageOverrides = root.value(QStringLiteral("ageRatingOverrides")).toObject();
    for (auto it = ageOverrides.begin(); it != ageOverrides.end(); ++it) {
        if (it.value().isString()) {
            const AgeRating parsed = ageRatingFromString(it.value().toString());
            if (parsed != AgeRating::Unknown) {
                cfg.ageRatingOverrides.insert(it.key(), parsed);
            }
        }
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

    auto parseScreenCfg = [](const QJsonObject &s) {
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
        return sc;
    };

    const QJsonObject screensObj = root.value(QStringLiteral("screens")).toObject();
    for (auto it = screensObj.begin(); it != screensObj.end(); ++it) {
        cfg.screens.insert(it.key(), parseScreenCfg(it.value().toObject()));
    }

    const QJsonObject scrPlObj = root.value(QStringLiteral("screenPlaylists")).toObject();
    for (auto it = scrPlObj.begin(); it != scrPlObj.end(); ++it) {
        const QJsonObject pl = it.value().toObject();
        PlaylistConfig pc;
        for (const QJsonValue &v : pl.value(QStringLiteral("items")).toArray()) {
            if (v.isString()) pc.items.append(v.toString());
        }
        pc.intervalMinutes = qMax(1, pl.value(QStringLiteral("intervalMinutes")).toInt(15));
        pc.shuffle = pl.value(QStringLiteral("shuffle")).toBool(false);
        pc.pauseOnFullscreen = pl.value(QStringLiteral("pauseOnFullscreen")).toBool(true);
        pc.active = pl.value(QStringLiteral("active")).toBool(false);
        cfg.screenPlaylists.insert(it.key(), pc);
    }

    const QJsonObject profsObj = root.value(QStringLiteral("monitorProfiles")).toObject();
    for (auto it = profsObj.begin(); it != profsObj.end(); ++it) {
        const QJsonObject po = it.value().toObject();
        MonitorProfile mp;
        mp.displayMode = displayModeFromString(po.value(QStringLiteral("displayMode")).toString());
        const QJsonObject pScreens = po.value(QStringLiteral("screens")).toObject();
        for (auto sit = pScreens.begin(); sit != pScreens.end(); ++sit) {
            mp.screens.insert(sit.key(), parseScreenCfg(sit.value().toObject()));
        }
        cfg.monitorProfiles.insert(it.key(), mp);
    }

    for (const QJsonValue &v : root.value(QStringLiteral("hotkeys")).toArray()) {
        if (!v.isObject()) continue;
        const QJsonObject ho = v.toObject();
        HotkeyBinding hb;
        hb.id = ho.value(QStringLiteral("id")).toString().trimmed();
        hb.kind = ho.value(QStringLiteral("kind")).toString().trimmed();
        hb.target = ho.value(QStringLiteral("target")).toString();
        hb.label = ho.value(QStringLiteral("label")).toString();
        hb.screenName = ho.value(QStringLiteral("screenName")).toString();
        hb.keySequence = ho.value(QStringLiteral("keySequence")).toString().trimmed();
        bool validId = !hb.id.isEmpty() && hb.id.size() <= 64;
        for (const QChar c : hb.id) {
            if (!((c >= QLatin1Char('a') && c <= QLatin1Char('z')) ||
                  (c >= QLatin1Char('A') && c <= QLatin1Char('Z')) ||
                  (c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
                  c == QLatin1Char('_') || c == QLatin1Char('-'))) {
                validId = false;
                break;
            }
        }
        if (validId && !hb.kind.isEmpty() && !hb.keySequence.isEmpty()) {
            cfg.hotkeys.append(hb);
        }
    }

    return cfg;
}

bool ConfigManager::save(const AppConfig &config) {
    QJsonObject root;
    root.insert(QStringLiteral("displayMode"), displayModeToString(config.displayMode));
    root.insert(QStringLiteral("playlistSyncAllScreens"), config.playlistSyncAllScreens);
    root.insert(QStringLiteral("cardSizeMode"), config.cardSizeMode);
    root.insert(QStringLiteral("language"), config.language);
    root.insert(QStringLiteral("qualityPreset"), config.qualityPreset);
    root.insert(QStringLiteral("sceneQuality"), config.sceneQuality);
    root.insert(QStringLiteral("preferredGpuPciId"), config.preferredGpuPciId);
    root.insert(QStringLiteral("onBatteryAction"), config.onBatteryAction);
    root.insert(QStringLiteral("onFullscreenAction"), config.onFullscreenAction);
    root.insert(QStringLiteral("muteOnOtherAudio"), config.muteOnOtherAudio);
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

    QJsonObject ageOverrides;
    for (auto it = config.ageRatingOverrides.begin(); it != config.ageRatingOverrides.end(); ++it) {
        if (it.value() != AgeRating::Unknown) {
            ageOverrides.insert(it.key(), ageRatingToString(it.value()));
        }
    }
    root.insert(QStringLiteral("ageRatingOverrides"), ageOverrides);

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

    auto serializeScreenCfg = [](const ScreenWallpaperConfig &sc) {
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
        return s;
    };

    QJsonObject screensObj;
    for (auto it = config.screens.begin(); it != config.screens.end(); ++it) {
        screensObj.insert(it.key(), serializeScreenCfg(it.value()));
    }
    root.insert(QStringLiteral("screens"), screensObj);

    QJsonObject scrPlObj;
    for (auto it = config.screenPlaylists.begin(); it != config.screenPlaylists.end(); ++it) {
        const PlaylistConfig &pc = it.value();
        QJsonObject pl;
        QJsonArray items;
        for (const QString &p : pc.items) items.append(p);
        pl.insert(QStringLiteral("items"), items);
        pl.insert(QStringLiteral("intervalMinutes"), pc.intervalMinutes);
        pl.insert(QStringLiteral("shuffle"), pc.shuffle);
        pl.insert(QStringLiteral("pauseOnFullscreen"), pc.pauseOnFullscreen);
        pl.insert(QStringLiteral("active"), pc.active);
        scrPlObj.insert(it.key(), pl);
    }
    root.insert(QStringLiteral("screenPlaylists"), scrPlObj);

    QJsonObject profsObj;
    for (auto it = config.monitorProfiles.begin(); it != config.monitorProfiles.end(); ++it) {
        QJsonObject po;
        po.insert(QStringLiteral("displayMode"), displayModeToString(it.value().displayMode));
        QJsonObject pScreens;
        for (auto sit = it.value().screens.begin(); sit != it.value().screens.end(); ++sit) {
            pScreens.insert(sit.key(), serializeScreenCfg(sit.value()));
        }
        po.insert(QStringLiteral("screens"), pScreens);
        profsObj.insert(it.key(), po);
    }
    root.insert(QStringLiteral("monitorProfiles"), profsObj);

    QJsonArray hotkeysArr;
    for (const HotkeyBinding &hb : config.hotkeys) {
        if (hb.id.isEmpty() || hb.kind.isEmpty() || hb.keySequence.isEmpty()) continue;
        QJsonObject ho;
        ho.insert(QStringLiteral("id"), hb.id);
        ho.insert(QStringLiteral("kind"), hb.kind);
        ho.insert(QStringLiteral("target"), hb.target);
        ho.insert(QStringLiteral("label"), hb.label);
        ho.insert(QStringLiteral("screenName"), hb.screenName);
        ho.insert(QStringLiteral("keySequence"), hb.keySequence);
        hotkeysArr.append(ho);
    }
    root.insert(QStringLiteral("hotkeys"), hotkeysArr);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (payload.isEmpty()) {
        return false;
    }

    const QString cfgPath = configFilePath();
    const QString bakPath = cfgPath + QStringLiteral(".bak");

    // Preserve the last known-good config.json into config.json.bak atomically before replacing
    QJsonObject prevObj;
    QByteArray prevRaw;
    const bool hadValidPrimary = readValidJsonObject(cfgPath, prevObj, &prevRaw);
    if (hadValidPrimary) {
        if (prevRaw == payload) {
            return true; // Nothing changed: skip the slow disk sync
        }
        QJsonObject bakObj;
        QByteArray bakRaw;
        if (!readValidJsonObject(bakPath, bakObj, &bakRaw) || bakRaw != prevRaw) {
            atomicWriteFile(bakPath, prevRaw, 0600);
        }
    }

    if (!atomicWriteFile(cfgPath, payload, 0600)) {
        return false;
    }

    // Without a valid previous config (first save, or after a reset), seed the backup from the new settings:
    // recovery works at once and can never return settings from before the reset
    if (!hadValidPrimary) {
        atomicWriteFile(bakPath, payload, 0600);
    }
    return true;
}

} // namespace wayloom
