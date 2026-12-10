#include "FullscreenMonitor.h"

#include "HostEnv.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <unistd.h>

namespace wayloom {

namespace {
constexpr const char *kDbusPath = "/WayloomFullscreenMonitor";
constexpr const char *kKwinPluginName = "wayloom_fs_monitor";

QString kwinCacheScriptPath() {
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(cacheDir);
    QFile::setPermissions(cacheDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return cacheDir + QStringLiteral("/kwin_fs_monitor.js");
}

bool swayTreeHasFullscreen(const QJsonObject &node) {
    const bool visible = node.value(QStringLiteral("visible")).toBool(true);
    const int fsMode = node.value(QStringLiteral("fullscreen_mode")).toInt(0);
    if (visible && fsMode > 0 && node.value(QStringLiteral("type")).toString() == QLatin1String("con")) {
        return true;
    }
    for (const QJsonValue &v : node.value(QStringLiteral("nodes")).toArray()) {
        if (swayTreeHasFullscreen(v.toObject())) return true;
    }
    for (const QJsonValue &v : node.value(QStringLiteral("floating_nodes")).toArray()) {
        if (swayTreeHasFullscreen(v.toObject())) return true;
    }
    return false;
}
} // namespace

FullscreenMonitor::FullscreenMonitor(QObject *parent)
    : QObject(parent)
    , m_pollTimer(new QTimer(this)) {
    m_pollTimer->setInterval(1500);
    connect(m_pollTimer, &QTimer::timeout, this, &FullscreenMonitor::onFallbackPoll);
}

FullscreenMonitor::~FullscreenMonitor() {
    stop();
}

void FullscreenMonitor::start() {
    startSessionMonitors();

    if (!m_backendMode.isEmpty()) {
        return;
    }

    if (startKWinMonitor()) {
        m_backendMode = QStringLiteral("kwin");
        return;
    }

    if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE") &&
        !QStandardPaths::findExecutable(QStringLiteral("hyprctl")).isEmpty()) {
        m_backendMode = QStringLiteral("hyprland");
        m_pollTimer->start();
        onFallbackPoll();
        return;
    }

    if (!qEnvironmentVariableIsEmpty("SWAYSOCK") &&
        !QStandardPaths::findExecutable(QStringLiteral("swaymsg")).isEmpty()) {
        m_backendMode = QStringLiteral("sway");
        m_pollTimer->start();
        onFallbackPoll();
        return;
    }

    if (!qEnvironmentVariableIsEmpty("NIRI_SOCKET") &&
        !QStandardPaths::findExecutable(QStringLiteral("niri")).isEmpty()) {
        m_backendMode = QStringLiteral("niri");
        m_pollTimer->start();
        onFallbackPoll();
        return;
    }
}

void FullscreenMonitor::stop() {
    m_pollTimer->stop();
    if (m_pollProc) {
        if (m_pollProc->state() != QProcess::NotRunning) {
            m_pollProc->kill();
            m_pollProc->waitForFinished(300);
        }
        m_pollProc->deleteLater();
        m_pollProc = nullptr;
    }
    stopKWinMonitor();
    stopSessionMonitors();
    m_backendMode.clear();
    m_obscuredOutputs.clear();
    m_screenLocked = false;
    m_systemSleeping = false;
}

bool FullscreenMonitor::isDisplayOff(const QString &screenName) const {
    if (screenName.isEmpty()) {
        return false;
    }
    QDir drmDir(QStringLiteral("/sys/class/drm"));
    if (!drmDir.exists()) {
        return false;
    }
    const QString suffix = QLatin1Char('-') + screenName;
    const QStringList entries = drmDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        if (!entry.startsWith(QStringLiteral("card")) || !entry.endsWith(suffix)) {
            continue;
        }
        const QString base = drmDir.filePath(entry);
        QFile statusFile(base + QStringLiteral("/status"));
        if (statusFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString st = QString::fromUtf8(statusFile.readAll()).trimmed().toLower();
            if (st != QLatin1String("connected")) {
                continue;
            }
        }
        QFile dpmsFile(base + QStringLiteral("/dpms"));
        if (dpmsFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString dpms = QString::fromUtf8(dpmsFile.readAll()).trimmed().toLower();
            if (!dpms.isEmpty() && dpms != QLatin1String("on")) {
                return true;
            }
        }
    }
    return false;
}

void FullscreenMonitor::notifySessionStateIfChanged(bool prevState) {
    const bool now = isSessionLockedOrSleeping();
    if (now != prevState) {
        qInfo() << "[FullscreenMonitor] Session state changed: locked=" << m_screenLocked
                << "sleeping=" << m_systemSleeping;
        Q_EMIT sessionStateChanged(now);
    }
}

void FullscreenMonitor::onScreenSaverActiveChanged(bool active) {
    const bool prev = isSessionLockedOrSleeping();
    m_screenLocked = active;
    notifySessionStateIfChanged(prev);
}

void FullscreenMonitor::onPrepareForSleep(bool sleeping) {
    const bool prev = isSessionLockedOrSleeping();
    m_systemSleeping = sleeping;
    notifySessionStateIfChanged(prev);
}

void FullscreenMonitor::onLoginSessionLock() {
    const bool prev = isSessionLockedOrSleeping();
    m_screenLocked = true;
    notifySessionStateIfChanged(prev);
}

void FullscreenMonitor::onLoginSessionUnlock() {
    const bool prev = isSessionLockedOrSleeping();
    m_screenLocked = false;
    notifySessionStateIfChanged(prev);
}

void FullscreenMonitor::startSessionMonitors() {
    if (m_sessionMonitorsActive) {
        return;
    }
    m_sessionMonitorsActive = true;

    // 1) Session bus: org.freedesktop.ScreenSaver (KDE Plasma / GNOME / Xfce / Cinnamon)
    QDBusConnection sessionBus = QDBusConnection::sessionBus();
    if (sessionBus.isConnected()) {
        sessionBus.connect(
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("/ScreenSaver"),
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("ActiveChanged"),
            this,
            SLOT(onScreenSaverActiveChanged(bool)));
        sessionBus.connect(
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("/org/freedesktop/ScreenSaver"),
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("ActiveChanged"),
            this,
            SLOT(onScreenSaverActiveChanged(bool)));

        QDBusInterface ss(
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("/ScreenSaver"),
            QStringLiteral("org.freedesktop.ScreenSaver"),
            sessionBus);
        if (ss.isValid()) {
            QDBusReply<bool> activeReply = ss.call(QStringLiteral("GetActive"));
            if (activeReply.isValid() && activeReply.value()) {
                m_screenLocked = true;
            }
        }
    }

    // 2) System bus: systemd-logind PrepareForSleep + session Lock/Unlock
    QDBusConnection sysBus = QDBusConnection::systemBus();
    if (sysBus.isConnected()) {
        sysBus.connect(
            QStringLiteral("org.freedesktop.login1"),
            QStringLiteral("/org/freedesktop/login1"),
            QStringLiteral("org.freedesktop.login1.Manager"),
            QStringLiteral("PrepareForSleep"),
            this,
            SLOT(onPrepareForSleep(bool)));

        QDBusInterface loginMgr(
            QStringLiteral("org.freedesktop.login1"),
            QStringLiteral("/org/freedesktop/login1"),
            QStringLiteral("org.freedesktop.login1.Manager"),
            sysBus);
        if (loginMgr.isValid()) {
            QString sessionPath;
            QDBusReply<QDBusObjectPath> byPid = loginMgr.call(
                QStringLiteral("GetSessionByPID"), static_cast<quint32>(::getpid()));
            if (byPid.isValid()) {
                sessionPath = byPid.value().path();
            } else {
                const QString xdgId = qEnvironmentVariable("XDG_SESSION_ID");
                if (!xdgId.isEmpty()) {
                    QDBusReply<QDBusObjectPath> byId = loginMgr.call(QStringLiteral("GetSession"), xdgId);
                    if (byId.isValid()) {
                        sessionPath = byId.value().path();
                    }
                }
            }
            if (!sessionPath.isEmpty()) {
                m_loginSessionPath = sessionPath;
                sysBus.connect(
                    QStringLiteral("org.freedesktop.login1"),
                    m_loginSessionPath,
                    QStringLiteral("org.freedesktop.login1.Session"),
                    QStringLiteral("Lock"),
                    this,
                    SLOT(onLoginSessionLock()));
                sysBus.connect(
                    QStringLiteral("org.freedesktop.login1"),
                    m_loginSessionPath,
                    QStringLiteral("org.freedesktop.login1.Session"),
                    QStringLiteral("Unlock"),
                    this,
                    SLOT(onLoginSessionUnlock()));
            }
        }
    }
}

void FullscreenMonitor::stopSessionMonitors() {
    if (!m_sessionMonitorsActive) {
        return;
    }
    m_sessionMonitorsActive = false;

    QDBusConnection sessionBus = QDBusConnection::sessionBus();
    if (sessionBus.isConnected()) {
        sessionBus.disconnect(
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("/ScreenSaver"),
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("ActiveChanged"),
            this,
            SLOT(onScreenSaverActiveChanged(bool)));
        sessionBus.disconnect(
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("/org/freedesktop/ScreenSaver"),
            QStringLiteral("org.freedesktop.ScreenSaver"),
            QStringLiteral("ActiveChanged"),
            this,
            SLOT(onScreenSaverActiveChanged(bool)));
    }

    QDBusConnection sysBus = QDBusConnection::systemBus();
    if (sysBus.isConnected()) {
        sysBus.disconnect(
            QStringLiteral("org.freedesktop.login1"),
            QStringLiteral("/org/freedesktop/login1"),
            QStringLiteral("org.freedesktop.login1.Manager"),
            QStringLiteral("PrepareForSleep"),
            this,
            SLOT(onPrepareForSleep(bool)));
        if (!m_loginSessionPath.isEmpty()) {
            sysBus.disconnect(
                QStringLiteral("org.freedesktop.login1"),
                m_loginSessionPath,
                QStringLiteral("org.freedesktop.login1.Session"),
                QStringLiteral("Lock"),
                this,
                SLOT(onLoginSessionLock()));
            sysBus.disconnect(
                QStringLiteral("org.freedesktop.login1"),
                m_loginSessionPath,
                QStringLiteral("org.freedesktop.login1.Session"),
                QStringLiteral("Unlock"),
                this,
                SLOT(onLoginSessionUnlock()));
            m_loginSessionPath.clear();
        }
    }
}

bool FullscreenMonitor::isScreenObscured(const QString &screenName) const {
    if (m_obscuredOutputs.isEmpty()) {
        return false;
    }
    return m_obscuredOutputs.contains(QStringLiteral("*")) || m_obscuredOutputs.contains(screenName);
}

void FullscreenMonitor::reportFullscreenOutputs(const QString &joinedOutputs) {
    QSet<QString> next;
    for (const QString &out : joinedOutputs.split(QLatin1Char('|'), Qt::SkipEmptyParts)) {
        const QString trimmed = out.trimmed();
        if (!trimmed.isEmpty()) {
            next.insert(trimmed);
        }
    }
    applyOutputs(next);
}

void FullscreenMonitor::applyOutputs(const QSet<QString> &outputs) {
    if (outputs != m_obscuredOutputs) {
        m_obscuredOutputs = outputs;
        QStringList list = outputs.values();
        list.sort();
        qInfo() << "[FullscreenMonitor] Obscured outputs:" << (list.isEmpty() ? QStringLiteral("(none)") : list.join(QLatin1Char(',')));
        Q_EMIT obscuredOutputsChanged(m_obscuredOutputs);
    }
}

bool FullscreenMonitor::startKWinMonitor() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface() ||
        !bus.interface()->isServiceRegistered(QStringLiteral("org.kde.KWin"))) {
        return false;
    }

    if (!m_dbusRegistered) {
        m_dbusRegistered = bus.registerObject(
            QLatin1String(kDbusPath),
            this,
            QDBusConnection::ExportScriptableSlots
        );
        if (!m_dbusRegistered) {
            return false;
        }
    }

    const QString busName = bus.baseService();
    if (busName.isEmpty()) {
        return false;
    }

    // Safely JSON-encode our unique D-Bus service name for embedding into JS
    const QString busJson = QString::fromUtf8(
        QJsonDocument(QJsonArray{busName}).toJson(QJsonDocument::Compact));

    const QString script = QStringLiteral(R"JS((function() {
    var bus = (%1)[0];
    var lastSig = null;

    function isWayloomWindow(w) {
        var cls = (w.resourceClass || "").toString().toLowerCase();
        var cap = (w.caption || "").toString();
        return cls === "wayloom" || cls === "plasmashell" || cls === "krunner" ||
               cls === "org.kde.plasmashell" || cap.indexOf("Wayloom") === 0;
    }

    function isOnCurrentDesktop(w) {
        if (w.onAllDesktops) return true;
        if (workspace.currentDesktop && w.desktops && w.desktops.length > 0) {
            for (var j = 0; j < w.desktops.length; j++) {
                if (w.desktops[j] === workspace.currentDesktop) return true;
            }
            return false;
        }
        return true;
    }

    function isObscuring(w) {
        if (!w || w.deleted || w.minimized) return false;
        if (w.desktopWindow || w.dock || w.splash || w.notification || w.onScreenDisplay || w.skipTaskbar) return false;
        if (!w.normalWindow) return false;
        if (isWayloomWindow(w)) return false;
        if (!isOnCurrentDesktop(w)) return false;
        if (w.fullScreen) return true;
        try {
            if (w.frameGeometry && workspace.clientArea) {
                var area = workspace.clientArea(typeof KWin !== "undefined" ? KWin.MaximizeArea : 2, w);
                if (area && area.width > 0 && area.height > 0 &&
                    w.frameGeometry.width >= area.width - 16 &&
                    w.frameGeometry.height >= area.height - 16) {
                    return true;
                }
            }
        } catch (e) {}
        return false;
    }

    function check() {
        var outs = [];
        if (!workspace.showingDesktop) {
            var wins = workspace.windowList ? workspace.windowList() : [];
            var seen = {};
            for (var i = 0; i < wins.length; i++) {
                var w = wins[i];
                if (isObscuring(w)) {
                    var name = (w.output && w.output.name) ? String(w.output.name) : "*";
                    if (!seen[name]) {
                        seen[name] = true;
                        outs.push(name);
                    }
                }
            }
        }
        outs.sort();
        var sig = outs.join("|");
        if (sig !== lastSig) {
            lastSig = sig;
            callDBus(bus, "/WayloomFullscreenMonitor", "io.github.wayloom.FullscreenMonitor", "reportFullscreenOutputs", sig);
        }
    }

    function hookWindow(w) {
        if (!w) return;
        try { w.fullScreenChanged.connect(check); } catch (e) {}
        try { w.minimizedChanged.connect(check); } catch (e) {}
        try { w.frameGeometryChanged.connect(check); } catch (e) {}
        try { w.desktopsChanged.connect(check); } catch (e) {}
        try { w.outputChanged.connect(check); } catch (e) {}
        try { w.closed.connect(check); } catch (e) {}
    }

    var existing = workspace.windowList ? workspace.windowList() : [];
    for (var i = 0; i < existing.length; i++) hookWindow(existing[i]);
    if (workspace.windowAdded) workspace.windowAdded.connect(function(w) { hookWindow(w); check(); });
    if (workspace.windowRemoved) workspace.windowRemoved.connect(check);
    if (workspace.windowActivated) workspace.windowActivated.connect(check);
    if (workspace.currentDesktopChanged) workspace.currentDesktopChanged.connect(check);
    if (workspace.showingDesktopChanged) workspace.showingDesktopChanged.connect(check);
    check();
})();
)JS").arg(busJson);

    m_kwinScriptPath = kwinCacheScriptPath();
    QFile f(m_kwinScriptPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return false;
    }
    f.write(script.toUtf8());
    f.close();
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);

    QDBusInterface scripting(
        QStringLiteral("org.kde.KWin"),
        QStringLiteral("/Scripting"),
        QStringLiteral("org.kde.kwin.Scripting"),
        bus
    );
    if (!scripting.isValid()) {
        return false;
    }

    // Unload any stale script from an earlier run before reloading
    scripting.call(QStringLiteral("unloadScript"), QLatin1String(kKwinPluginName));

    QDBusReply<int> loadReply = scripting.call(
        QStringLiteral("loadScript"), m_kwinScriptPath, QLatin1String(kKwinPluginName));
    if (!loadReply.isValid() || loadReply.value() < 0) {
        return false;
    }

    const int scriptId = loadReply.value();
    QDBusInterface scriptObj(
        QStringLiteral("org.kde.KWin"),
        QStringLiteral("/Scripting/Script%1").arg(scriptId),
        QStringLiteral("org.kde.kwin.Script"),
        bus
    );
    if (scriptObj.isValid()) {
        scriptObj.call(QStringLiteral("run"));
    } else {
        scripting.call(QStringLiteral("start"));
    }

    m_kwinLoaded = true;
    qInfo() << "[FullscreenMonitor] KWin D-Bus monitor active (scriptId=" << scriptId << ")";
    return true;
}

void FullscreenMonitor::stopKWinMonitor() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (m_kwinLoaded && bus.isConnected()) {
        QDBusInterface scripting(
            QStringLiteral("org.kde.KWin"),
            QStringLiteral("/Scripting"),
            QStringLiteral("org.kde.kwin.Scripting"),
            bus
        );
        if (scripting.isValid()) {
            scripting.call(QStringLiteral("unloadScript"), QLatin1String(kKwinPluginName));
        }
        m_kwinLoaded = false;
    }
    if (m_dbusRegistered && bus.isConnected()) {
        bus.unregisterObject(QLatin1String(kDbusPath));
        m_dbusRegistered = false;
    }
    if (!m_kwinScriptPath.isEmpty()) {
        QFile::remove(m_kwinScriptPath);
        m_kwinScriptPath.clear();
    }
}

void FullscreenMonitor::onFallbackPoll() {
    if (m_pollProc && m_pollProc->state() != QProcess::NotRunning) {
        return;
    }
    if (m_pollProc) {
        m_pollProc->deleteLater();
        m_pollProc = nullptr;
    }

    QString prog;
    QStringList args;
    if (m_backendMode == QLatin1String("hyprland")) {
        prog = QStringLiteral("hyprctl");
        args = {QStringLiteral("-j"), QStringLiteral("activewindow")};
    } else if (m_backendMode == QLatin1String("sway")) {
        prog = QStringLiteral("swaymsg");
        args = {QStringLiteral("-t"), QStringLiteral("get_tree")};
    } else if (m_backendMode == QLatin1String("niri")) {
        prog = QStringLiteral("niri");
        args = {QStringLiteral("msg"), QStringLiteral("-j"), QStringLiteral("windows")};
    } else {
        return;
    }

    m_pollProc = new QProcess(this);
    m_pollProc->setProcessEnvironment(cleanHostEnvironment());
    connect(m_pollProc, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus) {
        if (!m_pollProc) return;
        const QByteArray out = m_pollProc->readAllStandardOutput();
        m_pollProc->deleteLater();
        m_pollProc = nullptr;
        if (exitCode != 0 || out.isEmpty()) {
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(out);
        QSet<QString> next;
        if (m_backendMode == QLatin1String("hyprland") && doc.isObject()) {
            const QJsonObject obj = doc.object();
            const QString cls = obj.value(QStringLiteral("class")).toString().toLower();
            const int fs = obj.value(QStringLiteral("fullscreen")).toInt(0);
            const int fsClient = obj.value(QStringLiteral("fullscreenClient")).toInt(0);
            if (cls != QLatin1String("wayloom") && (fs > 0 || fsClient > 0)) {
                next.insert(QStringLiteral("*"));
            }
        } else if (m_backendMode == QLatin1String("sway") && doc.isObject()) {
            if (swayTreeHasFullscreen(doc.object())) {
                next.insert(QStringLiteral("*"));
            }
        } else if (m_backendMode == QLatin1String("niri") && doc.isArray()) {
            for (const QJsonValue &v : doc.array()) {
                const QJsonObject w = v.toObject();
                const QString appId = w.value(QStringLiteral("app_id")).toString().toLower();
                if (appId != QLatin1String("wayloom") &&
                    w.value(QStringLiteral("is_focused")).toBool() &&
                    w.value(QStringLiteral("is_fullscreen")).toBool()) {
                    next.insert(QStringLiteral("*"));
                    break;
                }
            }
        }
        applyOutputs(next);
    });
    m_pollProc->start(prog, args);
}

} // namespace wayloom
