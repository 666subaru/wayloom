#include "WallpaperManager.h"

#include "I18n.h"
#include "WorkshopScanner.h"
#include "backends/MpvVideoBackend.h"
#include "backends/NativeSceneBackend.h"
#include "backends/ProtonBridgeBackend.h"
#include "backends/WebEngineBackend.h"

#include <QFileInfo>
#include <QGuiApplication>
#include <QRandomGenerator>

namespace wayloom {

WallpaperManager::WallpaperManager(QObject *parent)
    : QObject(parent)
    , m_env(ProtonFinder::detect())
    , m_hw(HardwareDetector::detect())
    , m_config(ConfigManager::load())
    , m_powerTimer(new QTimer(this))
    , m_fullscreenMonitor(new FullscreenMonitor(this))
    , m_playlistTimer(new QTimer(this)) {
    connect(m_powerTimer, &QTimer::timeout, this, &WallpaperManager::onPowerMonitorTick);
    m_powerTimer->start(2000);

    connect(m_fullscreenMonitor, &FullscreenMonitor::obscuredOutputsChanged,
            this, [this](const QSet<QString> &) {
                reapplyPowerPolicy();
            });
    connect(m_fullscreenMonitor, &FullscreenMonitor::sessionStateChanged,
            this, [this](bool) {
                reapplyPowerPolicy();
            });
    m_fullscreenMonitor->start();

    connect(m_playlistTimer, &QTimer::timeout, this, &WallpaperManager::onPlaylistTimerTick);
}

WallpaperManager::~WallpaperManager() {
    stopPlaylist();
    stopAll();
}

void WallpaperManager::saveConfig() {
    ConfigManager::save(m_config);
}

int WallpaperManager::fpsForQualityPreset(const QString &preset) const {
    const QString p = preset.trimmed().toLower();
    if (p == QLatin1String("low")) return 30;
    if (p == QLatin1String("medium")) return 45;
    if (p == QLatin1String("high")) return qMin(60, m_hw.primaryRefreshHz);
    if (p == QLatin1String("ultra")) return qBound(60, m_hw.primaryRefreshHz, 240);
    return m_hw.recommendedFps;
}

void WallpaperManager::applyQualityPreset(const QString &preset) {
    m_config.qualityPreset = preset;
    const int targetFps = fpsForQualityPreset(preset);
    for (auto it = m_config.screens.begin(); it != m_config.screens.end(); ++it) {
        it.value().fpsLimit = targetFps;
    }
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it.value().backend) {
            it.value().backend->setFpsLimit(targetFps);
        }
    }
    saveConfig();
}

void WallpaperManager::restartActiveProtonSessions() {
    struct PendingRestart {
        QScreen *screen = nullptr;
        WallpaperItem item;
        ScreenWallpaperConfig cfg;
    };
    QVector<PendingRestart> toRestart;
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        if (it.value().resolvedMode != BackendMode::ProtonBridge) {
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
    for (const auto &entry : toRestart) {
        applyWallpaper(entry.screen, entry.item, entry.cfg);
    }
}

void WallpaperManager::applyAutoHardwarePreset() {
    m_hw = HardwareDetector::detect();
    m_config.qualityPreset = m_hw.recommendedQuality;
    m_config.onBatteryAction = m_hw.recommendedPauseOnBattery ? QStringLiteral("fps30") : QStringLiteral("keep");
    m_config.preferredGpuPciId.clear(); // Auto prefer dGPU if present

    for (auto it = m_config.screens.begin(); it != m_config.screens.end(); ++it) {
        it.value().fpsLimit = m_hw.recommendedFps;
    }
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it.value().backend) {
            it.value().backend->setFpsLimit(m_hw.recommendedFps);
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

QString WallpaperManager::resolvePreferredGpuPciId() const {
    if (!m_config.preferredGpuPciId.isEmpty()) {
        return m_config.preferredGpuPciId;
    }
    // Prefer discrete GPU automatically if available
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

bool WallpaperManager::applyWallpaper(QScreen *screen, const WallpaperItem &item, const ScreenWallpaperConfig &cfg) {
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen || !item.isValid()) {
        Q_EMIT errorOccurred(QStringLiteral("Invalid screen or wallpaper item."));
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

    backend->setScaleMode(cfg.scaleMode);
    backend->setVolume(cfg.volume);
    backend->setMuted(cfg.muted);
    backend->setFpsLimit(cfg.fpsLimit);
    backend->setPlaybackSpeed(cfg.playbackSpeed);
    backend->setFlipHorizontal(cfg.flipHorizontal);
    backend->setInteractive(cfg.interactive);

    LayerHostWindow *host = nullptr;
    if (backend->widget() != nullptr) {
        host = new LayerHostWindow(screen);
        host->setContentWidget(backend->widget());
        host->setInteractive(cfg.interactive);
        host->presentOnBackground();
    }

    const QSize targetPx = screen->size() * screen->devicePixelRatio();
    if (!backend->start(item, targetPx)) {
        if (host) {
            host->close();
            host->deleteLater();
        }
        backend->deleteLater();
        return false;
    }

    // Apply saved custom properties if any
    const QString itemKey = !item.dirPath.isEmpty() ? item.dirPath : item.filePath;
    if (m_config.wallpaperProperties.contains(itemKey)) {
        backend->applyCustomProperties(m_config.wallpaperProperties.value(itemKey));
    }

    ActiveScreenSession session;
    session.hostWindow = host;
    session.backend = backend;
    session.item = item;
    session.resolvedMode = mode;
    m_sessions.insert(screenName, session);

    ScreenWallpaperConfig persisted = cfg;
    persisted.wallpaperDir = item.dirPath;
    persisted.filePath = item.filePath;
    m_config.screens.insert(screenName, persisted);
    saveConfig();

    Q_EMIT statusChanged(QStringLiteral("[%1] %2 → %3")
                             .arg(screenName, item.title, backend->backendName()));
    Q_EMIT activeWallpaperChanged(screenName, item);
    reapplyPowerPolicy();
    return true;
}

void WallpaperManager::stopScreen(const QString &screenName) {
    auto it = m_sessions.find(screenName);
    if (it == m_sessions.end()) {
        return;
    }

    ActiveScreenSession session = it.value();
    m_sessions.erase(it);

    if (session.backend) {
        session.backend->stop();
        session.backend->deleteLater();
    }
    if (session.hostWindow) {
        session.hostWindow->clearContentWidget();
        session.hostWindow->close();
        session.hostWindow->deleteLater();
    }
}

void WallpaperManager::stopAll() {
    const QStringList keys = m_sessions.keys();
    for (const QString &k : keys) {
        stopScreen(k);
    }
}

void WallpaperManager::setPausedAll(bool paused) {
    m_pausedByUser = paused;
    reapplyPowerPolicy();
}

void WallpaperManager::setMuted(const QString &screenName, bool muted) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end() && it->backend) {
        it->backend->setMuted(muted);
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].muted = muted;
        saveConfig();
    }
}

void WallpaperManager::setVolume(const QString &screenName, int volume) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end() && it->backend) {
        it->backend->setVolume(volume);
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].volume = volume;
        saveConfig();
    }
}

void WallpaperManager::setScaleMode(const QString &screenName, ScaleMode mode) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end() && it->backend) {
        it->backend->setScaleMode(mode);
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].scaleMode = mode;
        saveConfig();
    }
}

void WallpaperManager::setFpsLimit(const QString &screenName, int fps) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end() && it->backend) {
        it->backend->setFpsLimit(fps);
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].fpsLimit = fps;
        saveConfig();
    }
}

void WallpaperManager::setPlaybackSpeed(const QString &screenName, double speed) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end() && it->backend) {
        it->backend->setPlaybackSpeed(speed);
    }
    if (m_config.screens.contains(screenName)) {
        m_config.screens[screenName].playbackSpeed = speed;
        saveConfig();
    }
}

void WallpaperManager::setFlipHorizontal(const QString &screenName, bool flip) {
    if (auto it = m_sessions.find(screenName); it != m_sessions.end() && it->backend) {
        it->backend->setFlipHorizontal(flip);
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
    saveConfig();

    if (auto it = m_sessions.find(screenName); it != m_sessions.end() && it->backend) {
        const QString activeKey = !it->item.dirPath.isEmpty() ? it->item.dirPath : it->item.filePath;
        if (activeKey == itemKey) {
            it->backend->applyCustomProperties(props);
        }
    }
}

void WallpaperManager::startPlaylist(const QString &screenName) {
    if (m_config.playlist.items.isEmpty()) {
        Q_EMIT errorOccurred(QStringLiteral("Oynatma listesi boş."));
        return;
    }
    if (!screenName.isEmpty()) {
        m_playlistScreen = screenName;
    } else if (QScreen *primary = QGuiApplication::primaryScreen()) {
        m_playlistScreen = primary->name();
    }
    m_config.playlist.active = true;
    m_playlistAdvanceDeferred = false;
    saveConfig();

    const int intervalMs = qMax(1, m_config.playlist.intervalMinutes) * 60 * 1000;
    m_playlistTimer->start(intervalMs);
    advancePlaylist(true);
    Q_EMIT playlistStateChanged(true, m_playlistIndex);
}

void WallpaperManager::stopPlaylist() {
    m_playlistTimer->stop();
    m_playlistAdvanceDeferred = false;
    m_config.playlist.active = false;
    saveConfig();
    Q_EMIT playlistStateChanged(false, m_playlistIndex);
}

void WallpaperManager::updatePlaylistTimer() {
    if (!m_playlistTimer->isActive()) {
        return;
    }
    const int intervalMs = qMax(1, m_config.playlist.intervalMinutes) * 60 * 1000;
    m_playlistTimer->start(intervalMs);
    Q_EMIT statusChanged(QStringLiteral("Oynatma listesi süresi güncellendi: %1 dk")
                             .arg(qMax(1, m_config.playlist.intervalMinutes)));
}

bool WallpaperManager::isPlaylistScreenBlocked() const {
    if (m_pausedByUser) {
        return true;
    }
    if (!m_fullscreenMonitor) {
        return false;
    }
    if (m_fullscreenMonitor->isSessionLockedOrSleeping()) {
        return true;
    }
    const QString scr = !m_playlistScreen.isEmpty()
        ? m_playlistScreen
        : (QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->name() : QString());
    if (!scr.isEmpty() && m_fullscreenMonitor->isDisplayOff(scr)) {
        return true;
    }
    if (m_config.playlist.pauseOnFullscreen && !scr.isEmpty() && m_fullscreenMonitor->isScreenObscured(scr)) {
        return true;
    }
    return false;
}

void WallpaperManager::onPlaylistTimerTick() {
    if (isPlaylistScreenBlocked()) {
        if (!m_playlistAdvanceDeferred) {
            m_playlistAdvanceDeferred = true;
            Q_EMIT statusChanged(QStringLiteral("Tam ekran uygulama/kilit aktif — oynatma listesi geçişi ertelendi."));
        }
        return;
    }
    m_playlistAdvanceDeferred = false;
    advancePlaylist(false);
}

void WallpaperManager::nextPlaylistItem() {
    m_playlistAdvanceDeferred = false;
    if (m_playlistTimer->isActive()) {
        const int intervalMs = qMax(1, m_config.playlist.intervalMinutes) * 60 * 1000;
        m_playlistTimer->start(intervalMs);
    }
    advancePlaylist(true);
}

void WallpaperManager::advancePlaylist(bool manual) {
    Q_UNUSED(manual);
    const QStringList &items = m_config.playlist.items;
    if (items.isEmpty()) {
        stopPlaylist();
        return;
    }

    if (m_playlistScreen.isEmpty()) {
        if (QScreen *primary = QGuiApplication::primaryScreen()) {
            m_playlistScreen = primary->name();
        }
    }

    if (m_config.playlist.shuffle && items.size() > 1) {
        int next = m_playlistIndex;
        while (next == m_playlistIndex) {
            next = static_cast<int>(QRandomGenerator::global()->bounded(items.size()));
        }
        m_playlistIndex = next;
    } else {
        m_playlistIndex = (m_playlistIndex + 1) % items.size();
    }

    const QString targetPath = items.at(m_playlistIndex);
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

    QScreen *targetScreen = QGuiApplication::primaryScreen();
    for (QScreen *s : QGuiApplication::screens()) {
        if (s->name() == m_playlistScreen) {
            targetScreen = s;
            break;
        }
    }
    const ScreenWallpaperConfig cfg = m_config.screens.value(targetScreen ? targetScreen->name() : QString());
    applyWallpaper(targetScreen, item, cfg);
    Q_EMIT playlistStateChanged(m_playlistTimer->isActive(), m_playlistIndex);
}

void WallpaperManager::onPowerMonitorTick() {
    reapplyPowerPolicy();
}

void WallpaperManager::reapplyPowerPolicy() {
    if (m_sessions.isEmpty()) {
        return;
    }

    const bool onBatt = HardwareDetector::isOnBatteryPower();
    const bool battPause = onBatt && (m_config.onBatteryAction == QLatin1String("pause"));
    const bool battFps30 = onBatt && (m_config.onBatteryAction == QLatin1String("fps30"));
    const bool fsPausePolicy = (m_config.onFullscreenAction == QLatin1String("pause"));
    const bool fsFps30Policy = (m_config.onFullscreenAction == QLatin1String("fps30"));

    const bool sessionLockedOrSleeping = m_fullscreenMonitor && m_fullscreenMonitor->isSessionLockedOrSleeping();
    bool anyFsPaused = false;
    bool anySessionPaused = false;
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        const QString &screenName = it.key();
        ActiveScreenSession &s = it.value();
        if (!s.backend) continue;

        const bool displayOff = m_fullscreenMonitor && m_fullscreenMonitor->isDisplayOff(screenName);
        const bool sessionPause = sessionLockedOrSleeping || displayOff;
        if (sessionPause) anySessionPaused = true;

        const bool screenObscured = m_fullscreenMonitor && m_fullscreenMonitor->isScreenObscured(screenName);
        const bool fsPause = screenObscured && fsPausePolicy;
        const bool fsFps30 = screenObscured && fsFps30Policy;
        if (fsPause) anyFsPaused = true;

        const bool wantPause = m_pausedByUser || sessionPause || battPause || fsPause;
        const bool wantFps30 = !wantPause && (battFps30 || fsFps30);

        if (wantPause != s.effectivelyPaused) {
            s.effectivelyPaused = wantPause;
            s.backend->setPaused(wantPause);
        }
        if (wantFps30 != s.fpsThrottled) {
            s.fpsThrottled = wantFps30;
            const int baseFps = m_config.screens.contains(screenName)
                ? m_config.screens.value(screenName).fpsLimit
                : 60;
            s.backend->setFpsLimit(wantFps30 ? 30 : baseFps);
        }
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

    // If a scheduled playlist advance was deferred due to fullscreen/lock, advance now that it's clear
    if (m_playlistAdvanceDeferred && m_playlistTimer->isActive() && !isPlaylistScreenBlocked()) {
        m_playlistAdvanceDeferred = false;
        const int intervalMs = qMax(1, m_config.playlist.intervalMinutes) * 60 * 1000;
        m_playlistTimer->start(intervalMs);
        advancePlaylist(false);
    }
}

void WallpaperManager::restoreSavedWallpapers() {
    WorkshopScanner scanner;
    for (QScreen *scr : QGuiApplication::screens()) {
        const QString name = scr->name();
        if (!m_config.screens.contains(name)) {
            continue;
        }
        const ScreenWallpaperConfig cfg = m_config.screens.value(name);
        WallpaperItem item;
        if (!cfg.wallpaperDir.isEmpty() && QFileInfo::exists(cfg.wallpaperDir + QStringLiteral("/project.json"))) {
            item = scanner.parseDirectory(cfg.wallpaperDir, WallpaperSource::SteamWorkshop);
        } else if (!cfg.filePath.isEmpty() && QFileInfo::exists(cfg.filePath)) {
            item = scanner.createFromVideoFile(cfg.filePath);
        }
        if (item.isValid()) {
            applyWallpaper(scr, item, cfg);
        }
    }
    if (m_config.playlist.active && !m_config.playlist.items.isEmpty()) {
        const QString scrName = QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->name() : QString();
        startPlaylist(scrName);
    }
}

QString WallpaperManager::activeBackendLabel(const QString &screenName) const {
    auto it = m_sessions.find(screenName);
    if (it != m_sessions.end() && it->backend) {
        return it->backend->backendName();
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

} // namespace wayloom
