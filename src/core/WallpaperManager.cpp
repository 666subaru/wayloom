#include "WallpaperManager.h"

#include "I18n.h"
#include "WorkshopScanner.h"
#include "backends/MpvVideoBackend.h"
#include "backends/NativeSceneBackend.h"
#include "backends/ProtonBridgeBackend.h"
#include "backends/WebEngineBackend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>

namespace wayloom {

namespace {
constexpr const char *kSharedPlaylistKey = "__all__";
} // namespace

WallpaperManager::WallpaperManager(QObject *parent)
    : QObject(parent)
    , m_env(ProtonFinder::detect())
    , m_hw(HardwareDetector::detect())
    , m_config(ConfigManager::load())
    , m_powerTimer(new QTimer(this))
    , m_fullscreenMonitor(new FullscreenMonitor(this))
    , m_audioMonitor(new AudioActivityMonitor(this))
    , m_restoreTimer(new QTimer(this))
    , m_saveTimer(new QTimer(this))
    , m_hotkeyManager(new HotkeyManager(this)) {
    connect(m_hotkeyManager, &HotkeyManager::hotkeyTriggered, this, &WallpaperManager::triggerHotkeyById);
    connect(m_hotkeyManager, &HotkeyManager::statusMessage, this, &WallpaperManager::statusChanged);
    connect(m_powerTimer, &QTimer::timeout, this, &WallpaperManager::onPowerMonitorTick);
    m_powerTimer->start(2000);

    m_audioMonitor->setExcludedPidsProvider([this]() {
        QSet<qint64> pids;
        for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
            if (it->backend) {
                for (qint64 pid : it->backend->ownedAudioPids()) {
                    if (pid > 0) {
                        pids.insert(pid);
                    }
                }
            }
        }
        return pids;
    });
    connect(m_audioMonitor, &AudioActivityMonitor::otherAudioPlayingChanged,
            this, [this](bool playing) {
                m_otherAudioPlaying = playing;
                reapplyPowerPolicy();
            });

    connect(m_fullscreenMonitor, &FullscreenMonitor::obscuredOutputsChanged,
            this, [this](const QSet<QString> &) {
                reapplyPowerPolicy();
            });
    connect(m_fullscreenMonitor, &FullscreenMonitor::sessionStateChanged,
            this, [this](bool) {
                reapplyPowerPolicy();
            });
    m_fullscreenMonitor->start();

    // Every save syncs to disk (~30 ms), so continuous controls must not save on each step
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(400);
    connect(m_saveTimer, &QTimer::timeout, this, &WallpaperManager::saveConfig);

    m_restoreTimer->setInterval(800);
    connect(m_restoreTimer, &QTimer::timeout, this, &WallpaperManager::onRestoreReadinessTick);

    connect(qApp, &QGuiApplication::screenAdded, this, &WallpaperManager::onScreenAdded);
    connect(qApp, &QGuiApplication::screenRemoved, this, &WallpaperManager::onScreenRemoved);
}

WallpaperManager::~WallpaperManager() {
    if (m_audioMonitor) {
        m_audioMonitor->setEnabled(false);
    }
    flushPendingSave();
    // Halt runtime playlist timers WITHOUT clearing persisted playlist.active flags,
    // so reopening Wayloom remembers and resumes active playlists automatically.
    haltPlaylistTimers();
    stopAll();
}

void WallpaperManager::saveConfig() {
    m_saveTimer->stop();
    ConfigManager::save(m_config);
}

void WallpaperManager::saveConfigSoon() {
    m_saveTimer->start();
}

void WallpaperManager::flushPendingSave() {
    if (m_saveTimer->isActive()) {
        saveConfig();
    }
}

int WallpaperManager::fpsForQualityPreset(const QString &preset) const {
    const QString p = preset.trimmed().toLower();
    if (p == QLatin1String("low")) return 30;
    if (p == QLatin1String("medium")) return 45;
    if (p == QLatin1String("high")) return qMin(60, m_hw.primaryRefreshHz);
    if (p == QLatin1String("ultra")) return qBound(60, m_hw.primaryRefreshHz, 240);
    return m_hw.recommendedFps;
}

QString WallpaperManager::resolvedSceneQuality() const {
    auto validQuality = [](const QString &q) -> QString {
        const QString p = q.trimmed().toLower();
        if (p == QLatin1String("low") || p == QLatin1String("medium") ||
            p == QLatin1String("high") || p == QLatin1String("ultra")) {
            return p;
        }
        return {};
    };
    if (const QString explicitQ = validQuality(m_config.sceneQuality); !explicitQ.isEmpty()) {
        return explicitQ;
    }
    if (const QString presetQ = validQuality(m_config.qualityPreset); !presetQ.isEmpty()) {
        return presetQ;
    }
    if (const QString hwQ = validQuality(m_hw.recommendedQuality); !hwQ.isEmpty()) {
        return hwQ;
    }
    return QStringLiteral("high");
}

void WallpaperManager::applyQualityPreset(const QString &preset) {
    m_config.qualityPreset = preset;
    const int targetFps = fpsForQualityPreset(preset);
    const QString sceneQual = resolvedSceneQuality();
    for (auto it = m_config.screens.begin(); it != m_config.screens.end(); ++it) {
        it.value().fpsLimit = targetFps;
    }
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it.value().backend) {
            it.value().backend->setFpsLimit(it.value().fpsThrottled ? qMin(30, targetFps) : targetFps);
            it.value().backend->setQualityPreset(sceneQual);
        }
    }
    saveConfig();
}

void WallpaperManager::applySceneQuality(const QString &quality) {
    m_config.sceneQuality = quality;
    const QString resolved = resolvedSceneQuality();
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it.value().backend) {
            it.value().backend->setQualityPreset(resolved);
        }
    }
    saveConfig();
}

void WallpaperManager::restartActiveProtonSessions() {
    if (m_config.displayMode != DisplayMode::PerMonitor) {
        for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
            if (it.value().backend && it.value().resolvedMode == BackendMode::ProtonBridge && it.value().item.isValid()) {
                const WallpaperItem itemCopy = it.value().item;
                const ScreenWallpaperConfig cfg = m_config.screens.value(it.key());
                applySharedAcrossAllScreens(itemCopy, cfg);
                return;
            }
        }
        return;
    }

    struct PendingRestart {
        QScreen *screen = nullptr;
        WallpaperItem item;
        ScreenWallpaperConfig cfg;
    };
    QVector<PendingRestart> toRestart;
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        if (!it.value().backend || it.value().resolvedMode != BackendMode::ProtonBridge) {
            continue;
        }
        QScreen *targetScr = nullptr;
        for (QScreen *s : QGuiApplication::screens()) {
            if (s->name() == it.key()) {
                targetScr = s;
                break;
            }
        }
        if (!targetScr || !it.value().item.isValid()) {
            continue;
        }
        ScreenWallpaperConfig cfg = m_config.screens.value(it.key());
        toRestart.append({targetScr, it.value().item, cfg});
    }
    int delayMs = 0;
    for (const auto &entry : toRestart) {
        if (delayMs == 0) {
            applyWallpaper(entry.screen, entry.item, entry.cfg);
        } else {
            QPointer<QScreen> scrPtr(entry.screen);
            const WallpaperItem itemCopy = entry.item;
            const ScreenWallpaperConfig cfgCopy = entry.cfg;
            QTimer::singleShot(delayMs, this, [this, scrPtr, itemCopy, cfgCopy]() {
                if (scrPtr) {
                    applyWallpaper(scrPtr, itemCopy, cfgCopy);
                }
            });
        }
        delayMs += 1200;
    }
}

void WallpaperManager::applyAutoHardwarePreset() {
    m_hw = HardwareDetector::detect();
    m_config.qualityPreset = m_hw.recommendedQuality;
    m_config.sceneQuality = QStringLiteral("auto");
    m_config.onBatteryAction = m_hw.recommendedPauseOnBattery ? QStringLiteral("fps30") : QStringLiteral("keep");
    m_config.preferredGpuPciId.clear(); // Auto prefer dGPU if present

    const QString sceneQual = resolvedSceneQuality();
    for (auto it = m_config.screens.begin(); it != m_config.screens.end(); ++it) {
        it.value().fpsLimit = m_hw.recommendedFps;
    }
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it.value().backend) {
            it.value().backend->setFpsLimit(it.value().fpsThrottled ? qMin(30, m_hw.recommendedFps) : m_hw.recommendedFps);
            it.value().backend->setQualityPreset(sceneQual);
        }
    }
    saveConfig();
    QString qualLbl = L("qual.name_high");
    if (m_hw.recommendedQuality == QLatin1String("low")) qualLbl = L("qual.name_low");
    else if (m_hw.recommendedQuality == QLatin1String("medium")) qualLbl = L("qual.name_medium");
    else if (m_hw.recommendedQuality == QLatin1String("ultra")) qualLbl = L("qual.name_ultra");
    Q_EMIT statusChanged(QStringLiteral("%1: %2 • %3 FPS")
                             .arg(L("set.auto_tune"), qualLbl)
                             .arg(m_hw.recommendedFps));
}

void WallpaperManager::setDisplayMode(DisplayMode mode) {
    if (m_config.displayMode == mode) {
        return;
    }
    m_config.displayMode = mode;
    saveConfig();
    Q_EMIT displayModeChanged(mode);

    // Re-apply currently active wallpaper(s) using the new display mode
    if (mode == DisplayMode::Clone || mode == DisplayMode::Stretch) {
        WallpaperItem chosen;
        ScreenWallpaperConfig chosenCfg;
        QScreen *primary = QGuiApplication::primaryScreen();
        if (primary && m_sessions.contains(primary->name()) && m_sessions.value(primary->name()).item.isValid()) {
            chosen = m_sessions.value(primary->name()).item;
            chosenCfg = m_config.screens.value(primary->name());
        } else if (!m_sessions.isEmpty()) {
            chosen = m_sessions.constBegin()->item;
            chosenCfg = m_config.screens.value(m_sessions.constBegin().key());
        }
        if (chosen.isValid()) {
            applySharedAcrossAllScreens(chosen, chosenCfg);
        }
    } else {
        // Switching back to PerMonitor: stop shared mirrors and restore each screen independently
        stopAll();
        restoreSavedWallpapers();
    }
}

bool WallpaperManager::saveMonitorProfile(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    MonitorProfile mp;
    mp.displayMode = m_config.displayMode;
    mp.screens = m_config.screens;
    m_config.monitorProfiles.insert(trimmed, mp);
    saveConfig();
    Q_EMIT statusChanged(L("mon.profile_saved").arg(trimmed));
    return true;
}

bool WallpaperManager::loadMonitorProfile(const QString &name) {
    if (!m_config.monitorProfiles.contains(name)) {
        return false;
    }
    const MonitorProfile mp = m_config.monitorProfiles.value(name);
    m_config.displayMode = mp.displayMode;
    for (auto it = mp.screens.constBegin(); it != mp.screens.constEnd(); ++it) {
        m_config.screens.insert(it.key(), it.value());
    }
    saveConfig();
    Q_EMIT displayModeChanged(m_config.displayMode);
    stopAll();
    restoreSavedWallpapers();
    Q_EMIT statusChanged(L("mon.profile_loaded").arg(name));
    return true;
}

void WallpaperManager::deleteMonitorProfile(const QString &name) {
    if (m_config.monitorProfiles.remove(name) > 0) {
        saveConfig();
    }
}

QString WallpaperManager::resolvePreferredGpuPciId() const {
    if (!m_config.preferredGpuPciId.isEmpty()) {
        return m_config.preferredGpuPciId;
    }
    for (const auto &g : m_hw.gpus) {
        if (g.discrete && !g.pciId.isEmpty()) {
            return g.pciId;
        }
    }
    return {};
}

BackendMode WallpaperManager::resolveBackendMode(const WallpaperItem &item, BackendMode requested) const {
    if (requested != BackendMode::Auto) {
        return requested;
    }

    switch (item.type) {
    case WallpaperType::Video:
        return BackendMode::NativeMpv;
    case WallpaperType::Web:
        return BackendMode::NativeWeb;
    case WallpaperType::Scene:
        if (m_env.hasProtonBridgePrereqs()) {
            return BackendMode::ProtonBridge;
        }
        if (!m_env.linuxWallpaperEnginePath.isEmpty()) {
            return BackendMode::NativeScene;
        }
        return BackendMode::ProtonBridge;
    case WallpaperType::Application:
        return BackendMode::ProtonBridge;
    default:
        return BackendMode::NativeMpv;
    }
}

QSize WallpaperManager::physicalResolutionForScreen(QScreen *screen) {
    if (!screen) {
        return QSize(1920, 1080);
    }
    const QString name = screen->name();
    if (!name.isEmpty()) {
        QDir drmDir(QStringLiteral("/sys/class/drm"));
        const QStringList entries = drmDir.entryList({QStringLiteral("card*-") + name}, QDir::Dirs);
        for (const QString &entry : entries) {
            QFile modesFile(drmDir.filePath(entry + QStringLiteral("/modes")));
            if (modesFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QString firstLine = QString::fromLatin1(modesFile.readLine()).trimmed();
                const int xPos = firstLine.indexOf(QLatin1Char('x'));
                if (xPos > 0) {
                    bool okW = false, okH = false;
                    int w = firstLine.left(xPos).toInt(&okW);
                    // Strip trailing refresh/interlace suffixes like 'i' or '@60' if present
                    QString hPart = firstLine.mid(xPos + 1);
                    int nonDigit = 0;
                    while (nonDigit < hPart.size() && hPart[nonDigit].isDigit()) ++nonDigit;
                    int h = hPart.left(nonDigit).toInt(&okH);
                    if (okW && okH && w >= 640 && h >= 360) {
                        const bool logicalPortrait = screen->size().height() > screen->size().width();
                        const bool modePortrait = h > w;
                        if (logicalPortrait != modePortrait) {
                            qSwap(w, h);
                        }
                        return QSize(w, h);
                    }
                }
            }
        }
    }
    return screen->size() * screen->devicePixelRatio();
}

QSize WallpaperManager::detectSceneProjectionSize(const WallpaperItem &item) {
    if (item.dirPath.isEmpty()) {
        return {};
    }
    const QStringList candidates = {
        item.dirPath + QStringLiteral("/scene.json"),
        item.dirPath + QStringLiteral("/scene.pkg")
    };
    static const QRegularExpression hwRe(QStringLiteral(
        R"("orthogonalprojection"\s*:\s*\{[^}]{0,256}?"height"\s*:\s*(\d+)[^}]{0,256}?"width"\s*:\s*(\d+))"));
    static const QRegularExpression whRe(QStringLiteral(
        R"("orthogonalprojection"\s*:\s*\{[^}]{0,256}?"width"\s*:\s*(\d+)[^}]{0,256}?"height"\s*:\s*(\d+))"));

    for (const QString &path : candidates) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        // scene.json sits near the start of scene.pkg; scanning up to 1 MB is sub-millisecond
        const QByteArray raw = f.read(1024 * 1024);
        const int idx = raw.indexOf("orthogonalprojection");
        if (idx < 0) {
            continue;
        }
        const QString slice = QString::fromLatin1(raw.mid(qMax(0, idx - 2), qMin(512, raw.size() - qMax(0, idx - 2))));
        int w = 0, h = 0;
        if (const auto m = hwRe.match(slice); m.hasMatch()) {
            h = m.captured(1).toInt();
            w = m.captured(2).toInt();
        } else if (const auto m = whRe.match(slice); m.hasMatch()) {
            w = m.captured(1).toInt();
            h = m.captured(2).toInt();
        }
        if (w >= 320 && h >= 240 && w <= 16384 && h <= 16384) {
            return QSize(w, h);
        }
    }
    return {};
}

QSize WallpaperManager::adjustRenderSizeForScene(const QSize &baseSize,
                                                 const WallpaperItem &item,
                                                 bool preferSceneAspect) const {
    if (!baseSize.isValid() || item.type != WallpaperType::Scene) {
        return baseSize;
    }
    const QSize proj = detectSceneProjectionSize(item);
    if (!proj.isValid()) {
        return baseSize;
    }
    const double projAspect = static_cast<double>(proj.width()) / static_cast<double>(proj.height());
    const double baseAspect = static_cast<double>(baseSize.width()) / static_cast<double>(baseSize.height());
    if (projAspect < 0.4 || projAspect > 4.0) {
        return baseSize;
    }
    const double ratio = qMax(projAspect / baseAspect, baseAspect / projAspect);
    // When a Scene wallpaper's authored aspect ratio differs modestly from the output
    // (e.g. 16:9 scene on a 16:10 monitor, ratio=1.111) or in Clone mode across mixed-aspect
    // monitors, render at the scene's native aspect ratio so Wallpaper Engine never pre-crops
    // corner clocks/dates/visualizers before Wayloom's GPU canvas displays it.
    if (ratio > 1.015 && (preferSceneAspect || ratio <= 1.22)) {
        int w = baseSize.width();
        int h = qRound(static_cast<double>(w) / projAspect);
        if (h > 1600) {
            h = 1600;
            w = qRound(static_cast<double>(h) * projAspect);
        }
        w = qBound(640, (w / 2) * 2, 2560);
        h = qBound(360, (h / 2) * 2, 1600);
        return QSize(w, h);
    }
    return baseSize;
}

QSize WallpaperManager::computeCappedPixelSize(QScreen *screen) const {
    if (!screen) {
        return QSize(1920, 1080);
    }
    // Use real physical pixel size (avoiding Wayland fractional scaling DPR=2 oversampling)
    // capped cleanly at 2560x1600 so dual-monitor Proton rendering stays smooth and sharp.
    QSize px = physicalResolutionForScreen(screen);
    const int maxW = 2560;
    const int maxH = 1600;
    if (px.width() > maxW || px.height() > maxH) {
        px = px.scaled(maxW, maxH, Qt::KeepAspectRatio);
    }
    // Ensure even dimensions for video/PipeWire encoders
    px.setWidth(qMax(640, (px.width() / 2) * 2));
    px.setHeight(qMax(360, (px.height() / 2) * 2));
    return px;
}

QRectF WallpaperManager::computeStretchCrop(QScreen *screen, const QList<QScreen *> &allScreens) const {
    if (!screen || allScreens.size() <= 1) {
        return QRectF(0.0, 0.0, 1.0, 1.0);
    }
    QRect total;
    for (QScreen *s : allScreens) {
        total = total.united(s->geometry());
    }
    if (total.width() <= 0 || total.height() <= 0) {
        return QRectF(0.0, 0.0, 1.0, 1.0);
    }
    const QRect g = screen->geometry();
    return QRectF(
        static_cast<qreal>(g.x() - total.x()) / static_cast<qreal>(total.width()),
        static_cast<qreal>(g.y() - total.y()) / static_cast<qreal>(total.height()),
        static_cast<qreal>(g.width()) / static_cast<qreal>(total.width()),
        static_cast<qreal>(g.height()) / static_cast<qreal>(total.height())
    );
}

bool WallpaperManager::applySingleScreen(QScreen *screen,
                                         WallpaperItem item,
                                         ScreenWallpaperConfig cfg,
                                         const QRectF &uvCrop,
                                         bool forceMuted,
                                         const QSize &overrideRenderSize) {
    if (!screen || !item.isValid()) {
        return false;
    }

    const QString screenName = screen->name();
    stopScreen(screenName);

    const BackendMode mode = resolveBackendMode(item, cfg.backendMode);
    WallpaperBackend *backend = nullptr;

    switch (mode) {
    case BackendMode::NativeMpv:
        backend = new MpvVideoBackend(this);
        break;
    case BackendMode::NativeWeb:
        backend = new WebEngineBackend(this);
        break;
    case BackendMode::NativeScene:
        backend = new NativeSceneBackend(m_env.linuxWallpaperEnginePath, screenName, this);
        break;
    case BackendMode::ProtonBridge:
    case BackendMode::Auto:
        backend = new ProtonBridgeBackend(
            m_env, screenName, m_config.preferredProton,
            resolvePreferredGpuPciId(), m_config.useHeadlessGamescope, this);
        break;
    }

    connect(backend, &WallpaperBackend::statusMessage, this, &WallpaperManager::statusChanged);
    connect(backend, &WallpaperBackend::errorOccurred, this, &WallpaperManager::errorOccurred);

    const bool battFps30 = HardwareDetector::isOnBatteryPower() &&
                           (m_config.onBatteryAction == QLatin1String("fps30"));
    const int effectiveFps = battFps30 ? qMin(30, cfg.fpsLimit) : cfg.fpsLimit;

    const bool initialMuted = forceMuted || cfg.muted || (m_config.muteOnOtherAudio && m_otherAudioPlaying);
    backend->setScaleMode(cfg.scaleMode);
    backend->setVolume(cfg.volume);
    backend->setMuted(initialMuted);
    backend->setFpsLimit(effectiveFps);
    backend->setQualityPreset(resolvedSceneQuality());
    backend->setPlaybackSpeed(cfg.playbackSpeed);
    backend->setFlipHorizontal(cfg.flipHorizontal);
    backend->setInteractive(cfg.interactive);
    backend->setUvCrop(uvCrop);

    LayerHostWindow *host = nullptr;
    if (backend->widget() != nullptr) {
        host = new LayerHostWindow(screen);
        host->setContentWidget(backend->widget());
        host->setInteractive(cfg.interactive);
        host->presentOnBackground();
    }

    QSize targetPx = overrideRenderSize.isValid() ? overrideRenderSize : computeCappedPixelSize(screen);
    if (!overrideRenderSize.isValid() && mode == BackendMode::ProtonBridge) {
        targetPx = adjustRenderSizeForScene(targetPx, item, false);
    }
    if (!backend->start(item, targetPx)) {
        if (host) {
            host->allowCloseAndClose();
            host->deleteLater();
        }
        backend->deleteLater();
        return false;
    }

    const QString itemKey = item.storageKey();
    if (m_config.wallpaperProperties.contains(itemKey)) {
        backend->applyCustomProperties(m_config.wallpaperProperties.value(itemKey));
    }

    ActiveScreenSession session;
    session.hostWindow = host;
    session.backend = backend;
    session.item = item;
    session.resolvedMode = mode;
    session.forceMuted = forceMuted;
    session.effectivelyMuted = initialMuted;
    session.fpsThrottled = battFps30;
    m_sessions.insert(screenName, session);

    ScreenWallpaperConfig persisted = cfg;
    persisted.wallpaperDir = item.projectJsonPath.isEmpty() ? QString() : item.dirPath;
    persisted.filePath = item.filePath;
    m_config.screens.insert(screenName, persisted);
    saveConfig();

    Q_EMIT statusChanged(QStringLiteral("[%1] %2 → %3")
                             .arg(screenName, item.title, backend->backendName()));
    Q_EMIT activeWallpaperChanged(screenName, item);
    return true;
}

bool WallpaperManager::applySharedAcrossAllScreens(WallpaperItem item, ScreenWallpaperConfig cfg) {
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (screens.isEmpty() || !item.isValid()) {
        return false;
    }

    stopAll();

    const bool isStretch = (m_config.displayMode == DisplayMode::Stretch && screens.size() > 1);
    QScreen *primary = QGuiApplication::primaryScreen();
    if (!primary || !screens.contains(primary)) {
        primary = screens.first();
    }

    // Compute combined render size for Stretch mode (capped at 3840x2160)
    QSize sharedRenderSize = computeCappedPixelSize(primary);
    if (isStretch) {
        QRect total;
        for (QScreen *s : screens) {
            total = total.united(s->geometry());
        }
        QSize spanSz = total.size();
        if (spanSz.width() > 3840 || spanSz.height() > 2160) {
            spanSz = spanSz.scaled(3840, 2160, Qt::KeepAspectRatio);
        }
        spanSz.setWidth(qMax(1280, (spanSz.width() / 2) * 2));
        spanSz.setHeight(qMax(720, (spanSz.height() / 2) * 2));
        sharedRenderSize = spanSz;
    } else {
        // Clone mode: use the highest sharpness width (capped at 2560) while preserving the
        // wallpaper's authored aspect ratio (or the primary screen's aspect ratio when screens
        // have mixed ratios like 16:9 + 16:10) so corner clocks/dates are never double-cropped.
        int maxW = sharedRenderSize.width();
        int maxH = sharedRenderSize.height();
        const double primaryAspect = static_cast<double>(sharedRenderSize.width()) /
                                     static_cast<double>(qMax(1, sharedRenderSize.height()));
        bool mixedAspects = false;
        for (QScreen *s : screens) {
            const QSize sz = computeCappedPixelSize(s);
            if (sz.width() > maxW) maxW = sz.width();
            if (sz.height() > maxH) maxH = sz.height();
            const double a = static_cast<double>(sz.width()) / static_cast<double>(qMax(1, sz.height()));
            if (qMax(a / primaryAspect, primaryAspect / a) > 1.02) {
                mixedAspects = true;
            }
        }
        if (mixedAspects) {
            int w = qBound(640, (maxW / 2) * 2, 2560);
            int h = qRound(static_cast<double>(w) / primaryAspect);
            if (h > 1600) {
                h = 1600;
                w = qRound(static_cast<double>(h) * primaryAspect);
            }
            sharedRenderSize = QSize(qBound(640, (w / 2) * 2, 2560), qBound(360, (h / 2) * 2, 1600));
        } else {
            sharedRenderSize = QSize(qBound(640, (maxW / 2) * 2, 2560), qBound(360, (maxH / 2) * 2, 1600));
        }
        sharedRenderSize = adjustRenderSizeForScene(sharedRenderSize, item, mixedAspects);
    }

    const QRectF primaryCrop = isStretch ? computeStretchCrop(primary, screens) : QRectF(0.0, 0.0, 1.0, 1.0);
    if (!applySingleScreen(primary, item, cfg, primaryCrop, false, sharedRenderSize)) {
        return false;
    }

    const QString primaryName = primary->name();
    auto primaryIt = m_sessions.find(primaryName);
    if (primaryIt == m_sessions.end()) {
        return false;
    }

    auto *protonPrimary = qobject_cast<ProtonBridgeBackend *>(primaryIt->backend);

    for (QScreen *scr : screens) {
        if (scr == primary) {
            continue;
        }
        const QString sName = scr->name();
        const QRectF crop = isStretch ? computeStretchCrop(scr, screens) : QRectF(0.0, 0.0, 1.0, 1.0);

        if (protonPrimary) {
            // Zero-overhead GPU/PipeWire mirroring onto secondary monitor!
            auto *mirror = new ProtonGlCanvas();
            mirror->setScaleMode(cfg.scaleMode);
            mirror->setFlipHorizontal(cfg.flipHorizontal);
            mirror->setUvCrop(crop);
            mirror->setOverlayMessage(QStringLiteral("Proton Köprüsü aynalanıyor (%1)...").arg(primaryName));
            connect(protonPrimary, &ProtonBridgeBackend::frameUpdated,
                    mirror, &ProtonGlCanvas::submitFrame);

            auto *host = new LayerHostWindow(scr);
            host->setContentWidget(mirror);
            host->setInteractive(false);
            host->presentOnBackground();

            ActiveScreenSession mSession;
            mSession.hostWindow = host;
            mSession.backend = nullptr;
            mSession.mirrorCanvas = mirror;
            mSession.mirrorSourceScreen = primaryName;
            mSession.item = item;
            mSession.resolvedMode = BackendMode::ProtonBridge;
            m_sessions.insert(sName, mSession);

            ScreenWallpaperConfig persisted = cfg;
            persisted.wallpaperDir = item.projectJsonPath.isEmpty() ? QString() : item.dirPath;
            persisted.filePath = item.filePath;
            m_config.screens.insert(sName, persisted);
            Q_EMIT activeWallpaperChanged(sName, item);
        } else {
            // Lightweight native mpv / WebEngine: run muted copy on secondary screen with crop
            applySingleScreen(scr, item, cfg, crop, true);
        }
    }

    saveConfig();
    reapplyPowerPolicy();
    return true;
}

bool WallpaperManager::applyWallpaper(QScreen *screen, const WallpaperItem &item, const ScreenWallpaperConfig &cfg) {
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen || !item.isValid()) {
        Q_EMIT errorOccurred(QStringLiteral("Invalid screen or wallpaper item."));
        return false;
    }

    // Snapshot by value before stopScreen/stopAll/config mutations can invalidate caller references
    const WallpaperItem itemCopy = item;
    const ScreenWallpaperConfig cfgCopy = cfg;

    // Explicitly applying a wallpaper clears manual pause so the new wallpaper actually plays
    if (m_pausedByUser) {
        m_pausedByUser = false;
        Q_EMIT userPauseChanged(false);
    }

    if (m_config.displayMode == DisplayMode::Clone || m_config.displayMode == DisplayMode::Stretch) {
        return applySharedAcrossAllScreens(itemCopy, cfgCopy);
    }

    const bool ok = applySingleScreen(screen, itemCopy, cfgCopy, QRectF(0.0, 0.0, 1.0, 1.0));
    if (ok) {
        reapplyPowerPolicy();
    }
    return ok;
}

void WallpaperManager::stopScreen(const QString &screenName) {
    // Copy key before m_sessions.erase(it) in case caller passed a reference to a map key
    const QString nameCopy = screenName;
    auto it = m_sessions.find(nameCopy);
    if (it == m_sessions.end()) {
        return;
    }

    ActiveScreenSession session = it.value();
    m_sessions.erase(it);

    // If other screens were mirroring this screen's ProtonBridgeBackend, stop those mirrors first
    if (session.backend) {
        QStringList dependents;
        for (auto mit = m_sessions.constBegin(); mit != m_sessions.constEnd(); ++mit) {
            if (mit.value().mirrorSourceScreen == nameCopy) {
                dependents.append(mit.key());
            }
        }
        for (const QString &dep : dependents) {
            stopScreen(dep);
        }
    }

    if (session.backend) {
        session.backend->stop();
        session.backend->deleteLater();
    }
    if (session.hostWindow) {
        session.hostWindow->clearContentWidget();
        session.hostWindow->allowCloseAndClose();
        session.hostWindow->deleteLater();
    }
    if (m_sessions.isEmpty() && m_audioMonitor) {
        m_audioMonitor->setEnabled(false);
        m_otherAudioPlaying = false;
        m_mutedByOtherAudio = false;
    }
}

void WallpaperManager::stopAll() {
    ++m_sharedHotplugEpoch;
    m_pendingSharedItem = WallpaperItem{};
    const QStringList keys = m_sessions.keys();
    for (const QString &k : keys) {
        stopScreen(k);
    }
}

void WallpaperManager::clearScreenWallpaper(const QString &screenName) {
    if (m_config.displayMode == DisplayMode::Clone || m_config.displayMode == DisplayMode::Stretch) {
        clearAllSavedWallpapers();
        return;
    }
    stopPlaylist(screenName);
    stopScreen(screenName);
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].wallpaperDir.clear();
        m_config.screens[screenName].filePath.clear();
        saveConfig();
    }
}

void WallpaperManager::clearAllSavedWallpapers() {
    stopAllPlaylists();
    stopAll();
    bool changed = false;
    for (auto it = m_config.screens.begin(); it != m_config.screens.end(); ++it) {
        if (!it->wallpaperDir.isEmpty() || !it->filePath.isEmpty()) {
            it->wallpaperDir.clear();
            it->filePath.clear();
            changed = true;
        }
    }
    if (changed) {
        saveConfig();
    }
}

void WallpaperManager::openWallpaperInWindow(const WallpaperItem &item, const ScreenWallpaperConfig &cfg) {
    if (!item.isValid()) {
        return;
    }
    const BackendMode mode = resolveBackendMode(item, cfg.backendMode);
    WallpaperBackend *backend = nullptr;
    const QString slug = QStringLiteral("Preview_%1").arg(QRandomGenerator::global()->bounded(1000, 9999));

    switch (mode) {
    case BackendMode::NativeMpv:
        backend = new MpvVideoBackend(this);
        break;
    case BackendMode::NativeWeb:
        backend = new WebEngineBackend(this);
        break;
    case BackendMode::NativeScene:
        backend = new NativeSceneBackend(m_env.linuxWallpaperEnginePath, slug, this);
        break;
    case BackendMode::ProtonBridge:
    case BackendMode::Auto:
        backend = new ProtonBridgeBackend(
            m_env, slug, m_config.preferredProton,
            resolvePreferredGpuPciId(), m_config.useHeadlessGamescope, this);
        break;
    }

    backend->setScaleMode(cfg.scaleMode);
    backend->setVolume(cfg.volume);
    backend->setMuted(cfg.muted);
    backend->setFpsLimit(cfg.fpsLimit);
    backend->setQualityPreset(resolvedSceneQuality());
    backend->setPlaybackSpeed(cfg.playbackSpeed);
    backend->setFlipHorizontal(cfg.flipHorizontal);
    backend->setInteractive(true);

    auto *win = new QWidget();
    win->setAttribute(Qt::WA_DeleteOnClose);
    win->setWindowTitle(QStringLiteral("Wayloom — %1").arg(item.title));
    win->resize(1280, 720);
    auto *lay = new QVBoxLayout(win);
    lay->setContentsMargins(0, 0, 0, 0);
    if (QWidget *w = backend->widget()) {
        w->setParent(win);
        lay->addWidget(w);
    }
    connect(win, &QObject::destroyed, backend, [backend]() {
        backend->stop();
        backend->deleteLater();
    });

    win->show();
    if (!backend->start(item, QSize(1280, 720))) {
        win->close();
        return;
    }
    const QString itemKey = item.storageKey();
    if (m_config.wallpaperProperties.contains(itemKey)) {
        backend->applyCustomProperties(m_config.wallpaperProperties.value(itemKey));
    }
}

void WallpaperManager::setPausedAll(bool paused) {
    m_pausedByUser = paused;
    Q_EMIT userPauseChanged(paused);
    reapplyPowerPolicy();
}

void WallpaperManager::setMuted(const QString &screenName, bool muted) {
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].muted = muted;
    }
    if (auto it = m_sessions.constFind(screenName);
        it != m_sessions.constEnd() && !it->mirrorSourceScreen.isEmpty()) {
        if (m_config.screens.contains(it->mirrorSourceScreen)) {
            m_config.screens[it->mirrorSourceScreen].muted = muted;
        }
    }
    saveConfig();
    reapplyPowerPolicy();
}

void WallpaperManager::setVolume(const QString &screenName, int volume) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end()) {
        if (it->backend) {
            it->backend->setVolume(volume);
        } else if (!it->mirrorSourceScreen.isEmpty()) {
            if (auto src = m_sessions.find(it->mirrorSourceScreen); src != m_sessions.end() && src->backend) {
                src->backend->setVolume(volume);
            }
        }
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].volume = volume;
        saveConfigSoon();
    }
    reapplyPowerPolicy();
}

void WallpaperManager::setScaleMode(const QString &screenName, ScaleMode mode) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end()) {
        if (it->backend) it->backend->setScaleMode(mode);
        if (it->mirrorCanvas) it->mirrorCanvas->setScaleMode(mode);
    }
    if (m_config.displayMode != DisplayMode::PerMonitor) {
        for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
            if (it->backend) it->backend->setScaleMode(mode);
            if (it->mirrorCanvas) it->mirrorCanvas->setScaleMode(mode);
        }
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].scaleMode = mode;
        saveConfig();
    }
}

void WallpaperManager::setFpsLimit(const QString &screenName, int fps) {
    const int clamped = qBound(10, fps, 240);
    if (auto it = m_sessions.find(screenName); it != m_sessions.end()) {
        if (it->backend) {
            it->backend->setFpsLimit(it->fpsThrottled ? qMin(30, clamped) : clamped);
        } else if (!it->mirrorSourceScreen.isEmpty()) {
            if (auto src = m_sessions.find(it->mirrorSourceScreen); src != m_sessions.end() && src->backend) {
                src->backend->setFpsLimit(src->fpsThrottled ? qMin(30, clamped) : clamped);
            }
            if (m_config.screens.contains(it->mirrorSourceScreen)) {
                m_config.screens[it->mirrorSourceScreen].fpsLimit = clamped;
            }
        }
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].fpsLimit = clamped;
        if (m_config.displayMode != DisplayMode::PerMonitor) {
            for (auto sit = m_sessions.constBegin(); sit != m_sessions.constEnd(); ++sit) {
                if (m_config.screens.contains(sit.key())) {
                    m_config.screens[sit.key()].fpsLimit = clamped;
                }
            }
        }
        saveConfigSoon();
    }
}

void WallpaperManager::setPlaybackSpeed(const QString &screenName, double speed) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end()) {
        if (it->backend) {
            it->backend->setPlaybackSpeed(speed);
        } else if (!it->mirrorSourceScreen.isEmpty()) {
            if (auto src = m_sessions.find(it->mirrorSourceScreen); src != m_sessions.end() && src->backend) {
                src->backend->setPlaybackSpeed(speed);
            }
        }
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].playbackSpeed = speed;
        saveConfigSoon();
    }
}

void WallpaperManager::setFlipHorizontal(const QString &screenName, bool flip) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end()) {
        if (it->backend) it->backend->setFlipHorizontal(flip);
        if (it->mirrorCanvas) it->mirrorCanvas->setFlipHorizontal(flip);
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].flipHorizontal = flip;
        saveConfig();
    }
}

void WallpaperManager::setInteractive(const QString &screenName, bool interactive) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end()) {
        if (it->hostWindow) {
            it->hostWindow->setInteractive(interactive);
        }
        if (it->backend) {
            it->backend->setInteractive(interactive);
        }
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].interactive = interactive;
        saveConfig();
    }
    Q_EMIT statusChanged(interactive
        ? QStringLiteral("Etkileşimli Mod açık — fare ve klavye duvar kağıdına yönlendiriliyor.")
        : QStringLiteral("Etkileşimli Mod kapalı — masaüstü sağ tık aktif."));
}

void WallpaperManager::applyCustomProperties(const QString &screenName,
                                             const QString &itemKey,
                                             const QJsonObject &props) {
    m_config.wallpaperProperties.insert(itemKey, props);
    saveConfigSoon();

    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (!it->backend) continue;
        if (m_config.displayMode == DisplayMode::PerMonitor && it.key() != screenName) continue;
        const QString activeKey = it->item.storageKey();
        if (activeKey == itemKey) {
            it->backend->applyCustomProperties(props);
        }
    }
}

// ================= PER-MONITOR & SHARED PLAYLIST ENGINE =================

bool WallpaperManager::isPlaylistSyncedAllScreens() const {
    return m_config.playlistSyncAllScreens || m_config.displayMode != DisplayMode::PerMonitor;
}

QString WallpaperManager::playlistKeyForScreen(const QString &screenName) const {
    if (isPlaylistSyncedAllScreens()) {
        return QString::fromLatin1(kSharedPlaylistKey);
    }
    if (!screenName.isEmpty()) {
        return screenName;
    }
    if (QScreen *p = QGuiApplication::primaryScreen()) {
        return p->name();
    }
    return QString::fromLatin1(kSharedPlaylistKey);
}

PlaylistConfig &WallpaperManager::playlistConfigForScreen(const QString &screenName) {
    const QString key = playlistKeyForScreen(screenName);
    if (key == QLatin1String(kSharedPlaylistKey)) {
        return m_config.playlist;
    }
    if (!m_config.screenPlaylists.contains(key)) {
        PlaylistConfig seeded = m_config.playlist;
        seeded.active = false;
        m_config.screenPlaylists.insert(key, seeded);
    }
    return m_config.screenPlaylists[key];
}

const PlaylistConfig &WallpaperManager::playlistConfigForScreen(const QString &screenName) const {
    const QString key = playlistKeyForScreen(screenName);
    if (key == QLatin1String(kSharedPlaylistKey)) {
        return m_config.playlist;
    }
    auto it = m_config.screenPlaylists.constFind(key);
    if (it != m_config.screenPlaylists.constEnd()) {
        return it.value();
    }
    return m_config.playlist;
}

void WallpaperManager::setPlaylistSyncAllScreens(bool syncAll) {
    if (m_config.playlistSyncAllScreens == syncAll) {
        return;
    }
    stopAllPlaylists();
    m_config.playlistSyncAllScreens = syncAll;
    saveConfig();
}

void WallpaperManager::startPlaylist(const QString &screenName) {
    const QString plKey = playlistKeyForScreen(screenName);
    PlaylistConfig &pc = playlistConfigForScreen(screenName);
    if (pc.items.isEmpty()) {
        Q_EMIT errorOccurred(QStringLiteral("Oynatma listesi boş."));
        return;
    }

    auto &runner = m_playlistRunners[plKey];
    if (!runner.timer) {
        runner.timer = new QTimer(this);
        connect(runner.timer, &QTimer::timeout, this, [this, plKey]() {
            if (isPlaylistKeyBlocked(plKey)) {
                auto &r = m_playlistRunners[plKey];
                if (!r.advanceDeferred) {
                    r.advanceDeferred = true;
                    Q_EMIT statusChanged(QStringLiteral("Tam ekran uygulama/kilit aktif — oynatma listesi geçişi ertelendi."));
                }
                return;
            }
            m_playlistRunners[plKey].advanceDeferred = false;
            advancePlaylistKey(plKey, false);
        });
    }

    pc.active = true;
    runner.activeNamedPlaylist.clear();
    runner.advanceDeferred = false;
    saveConfig();

    const int intervalMs = qMax(1, pc.intervalMinutes) * 60 * 1000;
    runner.timer->start(intervalMs);
    advancePlaylistKey(plKey, true);
    Q_EMIT playlistStateChanged(plKey, true, runner.currentIndex);
}

void WallpaperManager::stopPlaylist(const QString &screenName) {
    const QString plKey = playlistKeyForScreen(screenName);
    if (m_playlistRunners.contains(plKey)) {
        auto &runner = m_playlistRunners[plKey];
        if (runner.timer) runner.timer->stop();
        runner.advanceDeferred = false;
        runner.activeNamedPlaylist.clear();
    }
    PlaylistConfig &pc = playlistConfigForScreen(screenName);
    pc.active = false;
    saveConfig();
    Q_EMIT playlistStateChanged(plKey, false, m_playlistRunners.value(plKey).currentIndex);
}

void WallpaperManager::haltPlaylistTimers() {
    for (auto it = m_playlistRunners.begin(); it != m_playlistRunners.end(); ++it) {
        if (it->timer) it->timer->stop();
        it->advanceDeferred = false;
        it->activeNamedPlaylist.clear();
    }
}

void WallpaperManager::stopAllPlaylists() {
    haltPlaylistTimers();
    m_config.playlist.active = false;
    for (auto it = m_config.screenPlaylists.begin(); it != m_config.screenPlaylists.end(); ++it) {
        it->active = false;
    }
    saveConfig();
}

void WallpaperManager::resumeSavedPlaylist(const QString &screenName) {
    const QString plKey = playlistKeyForScreen(screenName);
    PlaylistConfig &pc = playlistConfigForScreen(screenName);
    if (!pc.active || pc.items.isEmpty()) {
        return;
    }

    // Check if the saved wallpaper for this screen/shared layout was already restored
    WallpaperItem restored;
    if (plKey == QLatin1String(kSharedPlaylistKey)) {
        restored = activeWallpaper(screenName);
    } else if (auto sit = m_sessions.constFind(plKey); sit != m_sessions.constEnd()) {
        restored = sit->item;
    }
    const QString restoredKey = restored.isValid() ? restored.storageKey() : QString();
    int matchIdx = -1;
    if (!restoredKey.isEmpty()) {
        for (int i = 0; i < pc.items.size(); ++i) {
            const QString &entry = pc.items.at(i);
            if (entry == restoredKey ||
                (!restored.dirPath.isEmpty() && entry == restored.dirPath) ||
                (!restored.filePath.isEmpty() && entry == restored.filePath)) {
                matchIdx = i;
                break;
            }
        }
    }

    if (matchIdx < 0 && !restored.isValid()) {
        // Saved wallpaper wasn't restored (e.g. removed from disk) — let playlist start fresh
        startPlaylist(screenName);
        return;
    }

    // Keep the already-restored wallpaper running without double-launching Proton,
    // and arm the playlist timer to advance to the next entry on schedule.
    auto &runner = m_playlistRunners[plKey];
    if (!runner.timer) {
        runner.timer = new QTimer(this);
        connect(runner.timer, &QTimer::timeout, this, [this, plKey]() {
            if (isPlaylistKeyBlocked(plKey)) {
                auto &r = m_playlistRunners[plKey];
                if (!r.advanceDeferred) {
                    r.advanceDeferred = true;
                    Q_EMIT statusChanged(QStringLiteral("Tam ekran uygulama/kilit aktif — oynatma listesi geçişi ertelendi."));
                }
                return;
            }
            m_playlistRunners[plKey].advanceDeferred = false;
            advancePlaylistKey(plKey, false);
        });
    }
    runner.currentIndex = (matchIdx >= 0) ? matchIdx : 0;
    runner.activeNamedPlaylist.clear();
    runner.advanceDeferred = false;
    const int intervalMs = qMax(1, pc.intervalMinutes) * 60 * 1000;
    runner.timer->start(intervalMs);
    Q_EMIT playlistStateChanged(plKey, true, runner.currentIndex);
}

void WallpaperManager::updatePlaylistTimer(const QString &screenName) {
    const QString plKey = playlistKeyForScreen(screenName);
    auto it = m_playlistRunners.find(plKey);
    if (it == m_playlistRunners.end() || !it->timer || !it->timer->isActive()) {
        return;
    }
    const PlaylistConfig &pc = playlistConfigForScreen(screenName);
    const int intervalMs = qMax(1, pc.intervalMinutes) * 60 * 1000;
    it->timer->start(intervalMs);
    Q_EMIT statusChanged(QStringLiteral("Oynatma listesi süresi güncellendi: %1 dk")
                             .arg(qMax(1, pc.intervalMinutes)));
}

void WallpaperManager::nextPlaylistItem(const QString &screenName) {
    const QString plKey = playlistKeyForScreen(screenName);
    auto it = m_playlistRunners.find(plKey);
    if (it != m_playlistRunners.end()) {
        it->advanceDeferred = false;
        if (it->timer && it->timer->isActive()) {
            const PlaylistConfig &pc = playlistConfigForScreen(screenName);
            it->timer->start(qMax(1, pc.intervalMinutes) * 60 * 1000);
        }
    }
    advancePlaylistKey(plKey, true);
}

bool WallpaperManager::isPlaylistRunning(const QString &screenName) const {
    const QString plKey = playlistKeyForScreen(screenName);
    auto it = m_playlistRunners.constFind(plKey);
    return it != m_playlistRunners.constEnd() && it->timer && it->timer->isActive();
}

QString WallpaperManager::activeNamedPlaylist(const QString &screenName) const {
    const QString plKey = playlistKeyForScreen(screenName);
    auto it = m_playlistRunners.constFind(plKey);
    if (it != m_playlistRunners.constEnd() && it->timer && it->timer->isActive()) {
        return it->activeNamedPlaylist;
    }
    return {};
}

bool WallpaperManager::startNamedPlaylist(const QString &playlistName, const QString &screenName) {
    const auto &saved = m_config.playlist.savedPlaylists;
    if (!saved.contains(playlistName)) {
        Q_EMIT errorOccurred(L("hk.err_playlist_missing").arg(playlistName));
        return false;
    }
    const QStringList items = saved.value(playlistName);
    if (items.isEmpty()) {
        Q_EMIT errorOccurred(L("hk.err_playlist_missing").arg(playlistName));
        return false;
    }

    // Play the saved playlist directly via runner.activeNamedPlaylist WITHOUT overwriting
    // the user's unsaved working playlist items in PlaylistBar!
    const QString effScreen = screenName.isEmpty() ? m_preferredScreenName : screenName;
    const QString plKey = playlistKeyForScreen(effScreen);
    const PlaylistConfig &pc = playlistConfigForScreen(effScreen);

    auto &runner = m_playlistRunners[plKey];
    if (!runner.timer) {
        runner.timer = new QTimer(this);
        connect(runner.timer, &QTimer::timeout, this, [this, plKey]() {
            if (isPlaylistKeyBlocked(plKey)) {
                auto &r = m_playlistRunners[plKey];
                if (!r.advanceDeferred) {
                    r.advanceDeferred = true;
                    Q_EMIT statusChanged(QStringLiteral("Tam ekran uygulama/kilit aktif — oynatma listesi geçişi ertelendi."));
                }
                return;
            }
            m_playlistRunners[plKey].advanceDeferred = false;
            advancePlaylistKey(plKey, false);
        });
    }

    runner.activeNamedPlaylist = playlistName;
    runner.currentIndex = -1;
    runner.advanceDeferred = false;

    const int intervalMs = qMax(1, pc.intervalMinutes) * 60 * 1000;
    runner.timer->start(intervalMs);
    advancePlaylistKey(plKey, true);
    Q_EMIT playlistStateChanged(plKey, true, runner.currentIndex);
    return true;
}

void WallpaperManager::deleteSavedPlaylist(const QString &playlistName) {
    if (playlistName.isEmpty()) return;
    // Stop any runner currently playing this deleted named playlist
    QStringList affectedKeys;
    for (auto it = m_playlistRunners.constBegin(); it != m_playlistRunners.constEnd(); ++it) {
        if (it->activeNamedPlaylist == playlistName) {
            affectedKeys.append(it.key());
        }
    }
    for (const QString &plKey : affectedKeys) {
        stopPlaylist(plKey == QLatin1String(kSharedPlaylistKey) ? QString() : plKey);
    }

    m_config.playlist.savedPlaylists.remove(playlistName);
    saveConfig();
    removeHotkeyById(HotkeyManager::makePlaylistId(playlistName));
}

AgeRating WallpaperManager::effectiveAgeRatingForKey(const QString &storageKey) const {
    if (storageKey.isEmpty()) {
        return AgeRating::Unknown;
    }
    const auto ovIt = m_config.ageRatingOverrides.constFind(storageKey);
    if (ovIt != m_config.ageRatingOverrides.constEnd() && ovIt.value() != AgeRating::Unknown) {
        return ovIt.value();
    }

    WorkshopScanner scanner;
    if (QFileInfo::exists(storageKey + QStringLiteral("/project.json"))) {
        const WallpaperItem item = scanner.parseDirectory(storageKey, WallpaperSource::SteamWorkshop);
        return item.isValid() ? item.ageRating : AgeRating::Unknown;
    }
    if (QFileInfo::exists(storageKey)) {
        const WallpaperItem item = scanner.createFromVideoFile(storageKey);
        return item.isValid() ? item.ageRating : AgeRating::Unknown;
    }
    return AgeRating::Unknown;
}

bool WallpaperManager::isHotkeySensitive(const HotkeyBinding &binding) const {
    if (binding.kind != QLatin1String("wallpaper")) {
        return false;
    }
    const AgeRating r = effectiveAgeRatingForKey(binding.target);
    return (r == AgeRating::Mature || r == AgeRating::Unknown);
}

QString WallpaperManager::displayLabelForHotkey(const HotkeyBinding &binding) const {
    if (binding.kind == QLatin1String("wallpaper") && !m_config.filters.showMature) {
        const AgeRating r = effectiveAgeRatingForKey(binding.target);
        if (r == AgeRating::Mature) {
            return L("hk.hidden_mature");
        }
        if (r == AgeRating::Unknown) {
            return L("hk.hidden_unknown");
        }
    }
    return binding.label.isEmpty() ? binding.target : binding.label;
}

void WallpaperManager::syncHotkeys() {
    if (!m_hotkeyManager) return;
    QVector<HotkeyBinding> prepared;
    prepared.reserve(m_config.hotkeys.size());
    for (HotkeyBinding hb : m_config.hotkeys) {
        // Always mask 18+ and unrated wallpaper titles before sending to KDE KGlobalAccel / XDG Portal
        hb.privacyMasked = isHotkeySensitive(hb);
        prepared.append(hb);
    }
    m_hotkeyManager->syncBindings(prepared);
}

HotkeyBinding WallpaperManager::hotkeyById(const QString &id) const {
    for (const HotkeyBinding &hb : m_config.hotkeys) {
        if (hb.id == id) {
            return hb;
        }
    }
    return {};
}

HotkeyBinding WallpaperManager::hotkeyForWallpaper(const QString &storageKey) const {
    if (storageKey.isEmpty()) return {};
    const QString id = HotkeyManager::makeWallpaperId(storageKey);
    for (const HotkeyBinding &hb : m_config.hotkeys) {
        if (hb.id == id || (hb.kind == QLatin1String("wallpaper") && hb.target == storageKey)) {
            return hb;
        }
    }
    return {};
}

HotkeyBinding WallpaperManager::hotkeyForPlaylist(const QString &playlistName) const {
    if (playlistName.isEmpty()) return {};
    const QString id = HotkeyManager::makePlaylistId(playlistName);
    for (const HotkeyBinding &hb : m_config.hotkeys) {
        if (hb.id == id || (hb.kind == QLatin1String("playlist") && hb.target == playlistName)) {
            return hb;
        }
    }
    return {};
}

QString WallpaperManager::hotkeyConflictOwner(const QString &keySequence, const QString &excludeId) const {
    const QKeySequence norm = QKeySequence::fromString(keySequence, QKeySequence::PortableText);
    if (norm.isEmpty()) return {};
    const QString normStr = norm.toString(QKeySequence::PortableText);
    for (const HotkeyBinding &hb : m_config.hotkeys) {
        if (!excludeId.isEmpty() && hb.id == excludeId) continue;
        const QKeySequence other = QKeySequence::fromString(hb.keySequence, QKeySequence::PortableText);
        if (!other.isEmpty() && other.toString(QKeySequence::PortableText) == normStr) {
            return displayLabelForHotkey(hb);
        }
    }
    return {};
}

bool WallpaperManager::setHotkeyBinding(const HotkeyBinding &binding) {
    const QKeySequence norm = QKeySequence::fromString(binding.keySequence, QKeySequence::PortableText);
    if (!HotkeyManager::isValidActionId(binding.id) || binding.kind.isEmpty() || norm.isEmpty()) {
        if (HotkeyManager::isValidActionId(binding.id)) {
            removeHotkeyById(binding.id);
        }
        return false;
    }
    if (!HotkeyManager::isSafeGlobalShortcut(norm)) {
        Q_EMIT errorOccurred(L("hk.err_unsafe_key"));
        return false;
    }

    HotkeyBinding clean = binding;
    clean.keySequence = norm.toString(QKeySequence::PortableText);
    clean.privacyMasked = isHotkeySensitive(clean);

    // Remove any existing binding with the same id or the same keySequence (clean handoff)
    for (int i = m_config.hotkeys.size() - 1; i >= 0; --i) {
        const auto &existing = m_config.hotkeys.at(i);
        const QKeySequence exSeq = QKeySequence::fromString(existing.keySequence, QKeySequence::PortableText);
        if (existing.id == clean.id ||
            (!exSeq.isEmpty() && exSeq.toString(QKeySequence::PortableText) == clean.keySequence)) {
            m_config.hotkeys.removeAt(i);
        }
    }

    m_config.hotkeys.append(clean);
    saveConfig();
    syncHotkeys();
    Q_EMIT hotkeysChanged();
    return true;
}

void WallpaperManager::removeHotkeyById(const QString &id) {
    if (id.isEmpty()) return;
    bool removed = false;
    for (int i = m_config.hotkeys.size() - 1; i >= 0; --i) {
        if (m_config.hotkeys.at(i).id == id) {
            m_config.hotkeys.removeAt(i);
            removed = true;
        }
    }
    if (removed) {
        saveConfig();
        syncHotkeys();
        Q_EMIT hotkeysChanged();
    }
}

bool WallpaperManager::triggerHotkeyById(const QString &id) {
    const HotkeyBinding binding = hotkeyById(id);
    if (binding.id.isEmpty()) {
        return false;
    }

    auto resolveTargetScreen = [this](const QString &preferred) -> QScreen * {
        const QString wanted = !preferred.isEmpty() ? preferred : m_preferredScreenName;
        if (!wanted.isEmpty()) {
            for (QScreen *s : QGuiApplication::screens()) {
                if (s && s->name() == wanted) return s;
            }
        }
        return QGuiApplication::primaryScreen();
    };

    if (binding.kind == QLatin1String("wallpaper")) {
        const QString safeName = displayLabelForHotkey(binding);
        WorkshopScanner scanner;
        WallpaperItem item;
        if (QFileInfo::exists(binding.target + QStringLiteral("/project.json"))) {
            item = scanner.parseDirectory(binding.target, WallpaperSource::SteamWorkshop);
        } else if (QFileInfo::exists(binding.target)) {
            item = scanner.createFromVideoFile(binding.target);
        }
        if (!item.isValid()) {
            Q_EMIT errorOccurred(L("hk.err_wp_missing").arg(safeName));
            return false;
        }
        QScreen *scr = resolveTargetScreen(binding.screenName);
        if (!scr) return false;
        const ScreenWallpaperConfig cfg = m_config.screens.value(scr->name());
        const bool ok = applyWallpaper(scr, item, cfg);
        if (ok) {
            const QString shownTitle = (!m_config.filters.showMature && isHotkeySensitive(binding))
                                           ? safeName
                                           : item.title;
            Q_EMIT statusChanged(L("hk.triggered_wp").arg(shownTitle, HotkeyManager::formatForDisplay(binding.keySequence)));
        }
        return ok;
    }

    if (binding.kind == QLatin1String("playlist")) {
        const QString effScreen = !binding.screenName.isEmpty() ? binding.screenName : m_preferredScreenName;
        const bool hadWorkingItems = !playlistConfigForScreen(effScreen).items.isEmpty();
        const bool ok = startNamedPlaylist(binding.target, binding.screenName);
        if (ok) {
            Q_EMIT statusChanged(hadWorkingItems
                                     ? L("hk.triggered_pl_preserved").arg(binding.target, HotkeyManager::formatForDisplay(binding.keySequence))
                                     : L("hk.triggered_pl").arg(binding.target, HotkeyManager::formatForDisplay(binding.keySequence)));
        }
        return ok;
    }

    const QString effScreen = !binding.screenName.isEmpty() ? binding.screenName : m_preferredScreenName;
    if (binding.kind == QLatin1String("playlist_toggle")) {
        if (isPlaylistRunning(effScreen)) {
            stopPlaylist(effScreen);
        } else {
            startPlaylist(effScreen);
        }
        return true;
    }

    if (binding.kind == QLatin1String("playlist_next")) {
        nextPlaylistItem(effScreen);
        return true;
    }

    return false;
}

bool WallpaperManager::isPlaylistKeyBlocked(const QString &plKey) const {
    if (m_pausedByUser) {
        return true;
    }
    if (!m_fullscreenMonitor) {
        return false;
    }
    if (m_fullscreenMonitor->isSessionLockedOrSleeping()) {
        return true;
    }
    const PlaylistConfig &pc = (plKey == QLatin1String(kSharedPlaylistKey))
                                   ? m_config.playlist
                                   : playlistConfigForScreen(plKey);

    if (plKey == QLatin1String(kSharedPlaylistKey)) {
        const QList<QScreen *> screens = QGuiApplication::screens();
        if (screens.isEmpty()) return false;
        bool allBlocked = true;
        for (QScreen *s : screens) {
            const bool blocked = m_fullscreenMonitor->isDisplayOff(s->name()) ||
                                 (pc.pauseOnFullscreen && m_fullscreenMonitor->isScreenObscured(s->name()));
            if (!blocked) {
                allBlocked = false;
                break;
            }
        }
        return allBlocked;
    }

    if (m_fullscreenMonitor->isDisplayOff(plKey)) {
        return true;
    }
    if (pc.pauseOnFullscreen && m_fullscreenMonitor->isScreenObscured(plKey)) {
        return true;
    }
    return false;
}

void WallpaperManager::advancePlaylistKey(const QString &plKey, bool manual) {
    Q_UNUSED(manual);
    PlaylistConfig &pc = (plKey == QLatin1String(kSharedPlaylistKey))
                             ? m_config.playlist
                             : playlistConfigForScreen(plKey);
    auto &runner = m_playlistRunners[plKey];
    const QStringList items = !runner.activeNamedPlaylist.isEmpty()
                                  ? m_config.playlist.savedPlaylists.value(runner.activeNamedPlaylist)
                                  : pc.items;
    if (items.isEmpty()) {
        stopPlaylist(plKey == QLatin1String(kSharedPlaylistKey) ? QString() : plKey);
        return;
    }

    if (pc.shuffle && items.size() > 1) {
        int next = runner.currentIndex;
        while (next == runner.currentIndex) {
            next = static_cast<int>(QRandomGenerator::global()->bounded(items.size()));
        }
        runner.currentIndex = next;
    } else {
        runner.currentIndex = (runner.currentIndex + 1) % items.size();
    }

    const QString targetPath = items.at(runner.currentIndex);
    WorkshopScanner scanner;
    WallpaperItem item;
    if (QFileInfo::exists(targetPath + QStringLiteral("/project.json"))) {
        item = scanner.parseDirectory(targetPath, WallpaperSource::SteamWorkshop);
    } else if (QFileInfo::exists(targetPath)) {
        item = scanner.createFromVideoFile(targetPath);
    }
    if (!item.isValid()) {
        return;
    }

    if (plKey == QLatin1String(kSharedPlaylistKey)) {
        QScreen *primary = QGuiApplication::primaryScreen();
        if (!primary) return;
        const ScreenWallpaperConfig cfg = m_config.screens.value(primary->name());
        if (m_config.displayMode == DisplayMode::Clone || m_config.displayMode == DisplayMode::Stretch) {
            applySharedAcrossAllScreens(item, cfg);
        } else {
            // Synced playlist in PerMonitor mode: apply to every connected screen staggered cleanly
            const QList<QScreen *> screens = QGuiApplication::screens();
            int delayMs = 0;
            for (QScreen *s : screens) {
                ScreenWallpaperConfig scfg = m_config.screens.value(s->name(), cfg);
                if (delayMs == 0) {
                    applySingleScreen(s, item, scfg, QRectF(0.0, 0.0, 1.0, 1.0));
                } else {
                    QPointer<QScreen> sPtr(s);
                    QTimer::singleShot(delayMs, this, [this, sPtr, item, scfg]() {
                        if (sPtr) {
                            applySingleScreen(sPtr, item, scfg, QRectF(0.0, 0.0, 1.0, 1.0));
                            reapplyPowerPolicy();
                        }
                    });
                }
                delayMs += 1100;
            }
            reapplyPowerPolicy();
        }
        return;
    }

    QScreen *targetScreen = nullptr;
    for (QScreen *s : QGuiApplication::screens()) {
        if (s->name() == plKey) {
            targetScreen = s;
            break;
        }
    }
    if (!targetScreen) {
        return;
    }
    ScreenWallpaperConfig cfg = m_config.screens.value(targetScreen->name());
    applyWallpaper(targetScreen, item, cfg);
}

// ================= POWER, FULLSCREEN & BOOT RESTORE =================

void WallpaperManager::onPowerMonitorTick() {
    reapplyPowerPolicy();
}

void WallpaperManager::reapplyPowerPolicy() {
    const bool onBattery = HardwareDetector::isOnBatteryPower();
    const bool battPause = onBattery && (m_config.onBatteryAction == QLatin1String("pause"));
    const bool battFps30 = onBattery && (m_config.onBatteryAction == QLatin1String("fps30"));
    const bool fsPolicyPause = (m_config.onFullscreenAction == QLatin1String("pause"));
    const bool sessionLocked = m_fullscreenMonitor && m_fullscreenMonitor->isSessionLockedOrSleeping();

    bool anyFsPaused = false;
    bool anySessionPaused = sessionLocked;
    bool anyAudibleSession = false;

    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        const QString &screenName = it.key();
        ActiveScreenSession &s = it.value();
        if (!s.backend) {
            continue;
        }

        const bool displayOff = m_fullscreenMonitor && m_fullscreenMonitor->isDisplayOff(screenName);
        if (displayOff) {
            anySessionPaused = true;
        }

        // In Clone/Stretch mode, only pause the shared backend if ALL screens are obscured/off
        bool screenObscured = false;
        if (m_config.displayMode != DisplayMode::PerMonitor) {
            const QList<QScreen *> screens = QGuiApplication::screens();
            bool allObscured = !screens.isEmpty();
            for (QScreen *scr : screens) {
                const bool obs = m_fullscreenMonitor &&
                                 (m_fullscreenMonitor->isScreenObscured(scr->name()) ||
                                  m_fullscreenMonitor->isDisplayOff(scr->name()));
                if (!obs) {
                    allObscured = false;
                    break;
                }
            }
            screenObscured = fsPolicyPause && allObscured;
        } else {
            screenObscured = fsPolicyPause && m_fullscreenMonitor && m_fullscreenMonitor->isScreenObscured(screenName);
        }

        if (screenObscured) {
            anyFsPaused = true;
        }

        const bool wantPaused = m_pausedByUser || battPause || screenObscured || sessionLocked || displayOff;
        if (wantPaused != s.effectivelyPaused) {
            s.effectivelyPaused = wantPaused;
            s.backend->setPaused(wantPaused);
        }

        const bool wantFps30 = battFps30 && !wantPaused;
        if (wantFps30 != s.fpsThrottled) {
            s.fpsThrottled = wantFps30;
            const int baseFps = m_config.screens.contains(screenName)
                ? m_config.screens.value(screenName).fpsLimit
                : 60;
            s.backend->setFpsLimit(wantFps30 ? qMin(30, baseFps) : baseFps);
        }

        const bool userMuted = m_config.screens.contains(screenName)
            ? m_config.screens.value(screenName).muted
            : false;
        const int userVolume = m_config.screens.contains(screenName)
            ? m_config.screens.value(screenName).volume
            : 50;
        if (!wantPaused && !s.forceMuted && !userMuted && userVolume > 0) {
            anyAudibleSession = true;
        }
    }

    // Only run PipeWire/PulseAudio external-audio polling when enabled and at least one
    // wallpaper could actually produce audio (zero idle overhead when disabled/muted/paused).
    const bool needAudioMonitor = m_config.muteOnOtherAudio && anyAudibleSession;
    if (m_audioMonitor) {
        m_audioMonitor->setEnabled(needAudioMonitor);
    }
    if (!needAudioMonitor) {
        m_otherAudioPlaying = false;
    }

    const bool otherAudioMute = needAudioMonitor && m_otherAudioPlaying;
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        const QString &screenName = it.key();
        ActiveScreenSession &s = it.value();
        if (!s.backend) {
            continue;
        }
        const bool userMuted = m_config.screens.contains(screenName)
            ? m_config.screens.value(screenName).muted
            : false;
        const bool wantMuted = s.forceMuted || userMuted || otherAudioMute;
        if (wantMuted != s.effectivelyMuted) {
            s.effectivelyMuted = wantMuted;
            s.backend->setMuted(wantMuted);
        }
    }

    if (otherAudioMute != m_mutedByOtherAudio) {
        m_mutedByOtherAudio = otherAudioMute;
        Q_EMIT statusChanged(otherAudioMute ? L("msg.muted_other_audio") : L("msg.unmuted_other_audio"));
    }

    if (anySessionPaused != m_pausedBySession) {
        m_pausedBySession = anySessionPaused;
        Q_EMIT statusChanged(anySessionPaused
            ? QStringLiteral("Ekran kilitlendi veya kapandı — duvar kağıdı ve ses duraklatıldı.")
            : QStringLiteral("Ekran açıldı — duvar kağıdı devam ediyor."));
    }

    if (battPause != m_pausedByBattery) {
        m_pausedByBattery = battPause;
        Q_EMIT statusChanged(battPause
            ? QStringLiteral("Pil gücü algılandı — duvar kağıtları duraklatıldı.")
            : QStringLiteral("Şarj gücü algılandı — duvar kağıtları devam ediyor."));
    }

    if (anyFsPaused != m_pausedByFullscreen) {
        m_pausedByFullscreen = anyFsPaused;
        Q_EMIT statusChanged(anyFsPaused
            ? QStringLiteral("Tam ekran uygulama algılandı — duvar kağıdı duraklatıldı.")
            : QStringLiteral("Tam ekran uygulama kapandı — duvar kağıdı devam ediyor."));
    }

    // Resume any deferred playlists whose screens are no longer blocked.
    // Collect keys first because advancePlaylistKey() can re-enter reapplyPowerPolicy() or mutate m_playlistRunners.
    QStringList readyPlaylistKeys;
    for (auto it = m_playlistRunners.begin(); it != m_playlistRunners.end(); ++it) {
        const QString plKey = it.key();
        if (it->advanceDeferred && it->timer && it->timer->isActive() && !isPlaylistKeyBlocked(plKey)) {
            it->advanceDeferred = false;
            const PlaylistConfig &pc = (plKey == QLatin1String(kSharedPlaylistKey))
                                           ? m_config.playlist
                                           : playlistConfigForScreen(plKey);
            it->timer->start(qMax(1, pc.intervalMinutes) * 60 * 1000);
            readyPlaylistKeys.append(plKey);
        }
    }
    for (const QString &plKey : readyPlaylistKeys) {
        advancePlaylistKey(plKey, false);
    }
}

bool WallpaperManager::isPipeWireReady() const {
    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtimeDir.isEmpty()) {
        return true;
    }
    return QFileInfo::exists(runtimeDir + QStringLiteral("/pipewire-0"));
}

void WallpaperManager::restoreSavedWallpapersDeferred(int initialDelayMs) {
    m_restoreRequested = true;
    m_restoreCompleted = false;
    m_restoreAttempts = 0;
    // Wait briefly so Wayland outputs, PipeWire daemon, and KDE Plasma desktop settle
    QTimer::singleShot(qMax(0, initialDelayMs), this, [this]() {
        onRestoreReadinessTick();
    });
}

void WallpaperManager::onRestoreReadinessTick() {
    if (m_restoreCompleted) {
        m_restoreTimer->stop();
        return;
    }
    ++m_restoreAttempts;
    const bool ready = !QGuiApplication::screens().isEmpty() && isPipeWireReady();
    if (!ready && m_restoreAttempts < 18) {
        if (!m_restoreTimer->isActive()) {
            m_restoreTimer->start();
        }
        return;
    }
    m_restoreTimer->stop();
    m_restoreCompleted = true;
    restoreSavedWallpapers();
}

namespace {
WallpaperSource inferSourceForSavedDir(const QString &dirPath) {
    if (dirPath.contains(QStringLiteral("/projects/defaultprojects/"))) {
        return WallpaperSource::DefaultPreset;
    }
    if (dirPath.contains(QStringLiteral("/steamapps/workshop/content/431960/"))) {
        return WallpaperSource::SteamWorkshop;
    }
    return WallpaperSource::LocalCustom;
}
} // namespace

void WallpaperManager::restoreSingleScreenFromConfig(QScreen *scr) {
    if (!scr) return;
    const QString name = scr->name();
    if (!m_config.screens.contains(name)) {
        return;
    }
    const ScreenWallpaperConfig cfg = m_config.screens.value(name);
    WorkshopScanner scanner;
    WallpaperItem item;
    if (!cfg.wallpaperDir.isEmpty() && QFileInfo::exists(cfg.wallpaperDir + QStringLiteral("/project.json"))) {
        item = scanner.parseDirectory(cfg.wallpaperDir, inferSourceForSavedDir(cfg.wallpaperDir));
    } else if (!cfg.filePath.isEmpty() && QFileInfo::exists(cfg.filePath)) {
        item = scanner.createFromVideoFile(cfg.filePath);
    }
    if (item.isValid()) {
        applySingleScreen(scr, item, cfg, QRectF(0.0, 0.0, 1.0, 1.0));
        reapplyPowerPolicy();
    }
}

void WallpaperManager::restoreSavedWallpapers() {
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        return;
    }

    if (m_config.displayMode == DisplayMode::Clone || m_config.displayMode == DisplayMode::Stretch) {
        QScreen *primary = QGuiApplication::primaryScreen();
        if (!primary) primary = screens.first();
        ScreenWallpaperConfig cfg;
        if (m_config.screens.contains(primary->name())) {
            cfg = m_config.screens.value(primary->name());
        } else {
            // Fall back to any saved screen that actually has a wallpaper configured
            for (auto it = m_config.screens.constBegin(); it != m_config.screens.constEnd(); ++it) {
                if (!it->wallpaperDir.isEmpty() || !it->filePath.isEmpty()) {
                    cfg = it.value();
                    break;
                }
            }
        }
        WorkshopScanner scanner;
        WallpaperItem item;
        if (!cfg.wallpaperDir.isEmpty() && QFileInfo::exists(cfg.wallpaperDir + QStringLiteral("/project.json"))) {
            item = scanner.parseDirectory(cfg.wallpaperDir, inferSourceForSavedDir(cfg.wallpaperDir));
        } else if (!cfg.filePath.isEmpty() && QFileInfo::exists(cfg.filePath)) {
            item = scanner.createFromVideoFile(cfg.filePath);
        }
        if (item.isValid()) {
            applySharedAcrossAllScreens(item, cfg);
        }
    } else {
        // Stagger multi-monitor startups by 1200ms so simultaneous Proton prefixes start cleanly
        int delayMs = 0;
        const bool syncedPl = isPlaylistSyncedAllScreens();
        for (QScreen *scr : screens) {
            const QString scrName = scr->name();
            const bool hasSavedWp = m_config.screens.contains(scrName);
            const auto plIt = m_config.screenPlaylists.constFind(scrName);
            const bool hasActivePl = !syncedPl && plIt != m_config.screenPlaylists.constEnd() &&
                                     plIt->active && !plIt->items.isEmpty();
            if (!hasSavedWp && !hasActivePl) {
                continue;
            }
            auto restoreOne = [this, scrName, hasActivePl](QScreen *s) {
                if (!s) return;
                if (!m_sessions.contains(scrName)) {
                    restoreSingleScreenFromConfig(s);
                }
                if (hasActivePl) {
                    resumeSavedPlaylist(scrName);
                }
            };
            if (delayMs == 0) {
                restoreOne(scr);
            } else {
                QPointer<QScreen> scrPtr(scr);
                QTimer::singleShot(delayMs, this, [restoreOne, scrPtr]() {
                    restoreOne(scrPtr);
                });
            }
            delayMs += 1200;
        }
    }

    // Restore active shared playlist without re-launching an already-restored wallpaper
    if (isPlaylistSyncedAllScreens()) {
        if (m_config.playlist.active && !m_config.playlist.items.isEmpty()) {
            resumeSavedPlaylist();
        }
    }
}

void WallpaperManager::onScreenAdded(QScreen *screen) {
    if (!screen) return;
    // Delay briefly so Wayland compositor finishes configuring the new output's geometry/scale
    QPointer<QScreen> scrPtr(screen);
    if (m_config.displayMode == DisplayMode::Clone || m_config.displayMode == DisplayMode::Stretch) {
        const quint64 epoch = ++m_sharedHotplugEpoch;
        QTimer::singleShot(1000, this, [this, scrPtr, epoch]() {
            if (!scrPtr || m_sharedHotplugEpoch != epoch) return;
            if (m_config.displayMode != DisplayMode::Clone && m_config.displayMode != DisplayMode::Stretch) return;
            // Re-attach mirrors / recompute Stretch crops across all screens.
            // Copy item & cfg by value BEFORE applySharedAcrossAllScreens() calls stopAll() and erases m_sessions!
            for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
                if (it->item.isValid()) {
                    const WallpaperItem itemCopy = it->item;
                    const ScreenWallpaperConfig cfg = m_config.screens.value(it.key());
                    applySharedAcrossAllScreens(itemCopy, cfg);
                    return;
                }
            }
            if (m_pendingSharedItem.isValid()) {
                const WallpaperItem itemCopy = m_pendingSharedItem;
                const ScreenWallpaperConfig cfgCopy = m_pendingSharedCfg;
                applySharedAcrossAllScreens(itemCopy, cfgCopy);
            }
        });
        return;
    }

    QTimer::singleShot(1000, this, [this, scrPtr]() {
        if (!scrPtr) return;
        if (m_config.displayMode == DisplayMode::PerMonitor &&
            m_restoreRequested && !m_sessions.contains(scrPtr->name())) {
            restoreSingleScreenFromConfig(scrPtr);
        }
    });
}

void WallpaperManager::onScreenRemoved(QScreen *screen) {
    if (!screen) return;
    const QString removedName = screen->name();
    const auto it = m_sessions.constFind(removedName);
    if (it == m_sessions.constEnd()) {
        return;
    }

    WallpaperItem sharedItem;
    ScreenWallpaperConfig sharedCfg;
    const bool isSharedMode =
        (m_config.displayMode == DisplayMode::Clone || m_config.displayMode == DisplayMode::Stretch);
    if (isSharedMode && it->item.isValid()) {
        sharedItem = it->item;
        sharedCfg = m_config.screens.value(removedName);
    }

    stopScreen(removedName);

    if (!isSharedMode || !sharedItem.isValid()) {
        return;
    }

    const bool needReattach =
        (m_config.displayMode == DisplayMode::Stretch) ||
        m_sessions.isEmpty() ||
        (screen == QGuiApplication::primaryScreen());

    if (needReattach) {
        m_pendingSharedItem = sharedItem;
        m_pendingSharedCfg = sharedCfg;
        const quint64 epoch = ++m_sharedHotplugEpoch;
        const QList<QScreen *> remaining = QGuiApplication::screens();
        bool hasOtherScreen = false;
        for (QScreen *s : remaining) {
            if (s && s != screen) {
                hasOtherScreen = true;
                break;
            }
        }
        if (hasOtherScreen) {
            QTimer::singleShot(300, this, [this, epoch]() {
                if (m_sharedHotplugEpoch != epoch || !m_pendingSharedItem.isValid()) return;
                if (!QGuiApplication::screens().isEmpty() &&
                    (m_config.displayMode == DisplayMode::Clone || m_config.displayMode == DisplayMode::Stretch)) {
                    const WallpaperItem itemCopy = m_pendingSharedItem;
                    const ScreenWallpaperConfig cfgCopy = m_pendingSharedCfg;
                    applySharedAcrossAllScreens(itemCopy, cfgCopy);
                }
            });
        }
    }
}

QString WallpaperManager::activeBackendLabel(const QString &screenName) const {
    auto it = m_sessions.find(screenName);
    if (it != m_sessions.end()) {
        if (it->backend) return it->backend->backendName();
        if (!it->mirrorSourceScreen.isEmpty()) {
            return QStringLiteral("Mirror (%1)").arg(it->mirrorSourceScreen);
        }
    }
    return QStringLiteral("Inactive");
}

QString WallpaperManager::activeProtonName(const QString &screenName) const {
    if (!screenName.isEmpty()) {
        auto it = m_sessions.find(screenName);
        if (it != m_sessions.end()) {
            if (auto *pb = qobject_cast<ProtonBridgeBackend *>(it->backend)) {
                return pb->activeProtonName();
            }
        }
    }
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        if (auto *pb = qobject_cast<ProtonBridgeBackend *>(it->backend)) {
            if (!pb->activeProtonName().isEmpty()) {
                return pb->activeProtonName();
            }
        }
    }
    return {};
}

WallpaperItem WallpaperManager::activeWallpaper(const QString &screenName) const {
    auto it = m_sessions.find(screenName);
    if (it != m_sessions.end() && it->item.isValid()) {
        return it->item;
    }
    if (!m_sessions.isEmpty()) {
        return m_sessions.constBegin()->item;
    }
    return {};
}

bool WallpaperManager::isScreenMuted(const QString &screenName) const {
    if (m_config.screens.contains(screenName)) {
        return m_config.screens.value(screenName).muted;
    }
    return false;
}

} // namespace wayloom
