#pragma once

#include <QObject>
#include <QProcess>
#include <QSet>
#include <QStringList>
#include <QTimer>

namespace wayloom {

// Cross-compositor fullscreen / maximized window monitor for Linux Wayland.
// - KDE Plasma 6 (KWin): instant, zero-polling event-driven KWin script via D-Bus.
// - Hyprland / Sway / Niri: lightweight async IPC fallback.
class FullscreenMonitor : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.wayloom.FullscreenMonitor")

public:
    explicit FullscreenMonitor(QObject *parent = nullptr);
    ~FullscreenMonitor() override;

    void start();
    void stop();

    bool isScreenObscured(const QString &screenName) const;
    bool isAnyScreenObscured() const { return !m_obscuredOutputs.isEmpty(); }
    bool isSessionLockedOrSleeping() const { return m_screenLocked || m_systemSleeping; }
    bool isDisplayOff(const QString &screenName) const;
    QString backendMode() const { return m_backendMode; }

public Q_SLOTS:
    // Invoked over session D-Bus by the KWin script when fullscreen/maximized state changes
    Q_SCRIPTABLE void reportFullscreenOutputs(const QString &joinedOutputs);

Q_SIGNALS:
    void obscuredOutputsChanged(const QSet<QString> &outputs);
    void sessionStateChanged(bool lockedOrSleeping);

private Q_SLOTS:
    void onFallbackPoll();
    void onScreenSaverActiveChanged(bool active);
    void onPrepareForSleep(bool sleeping);
    void onLoginSessionLock();
    void onLoginSessionUnlock();

private:
    bool startKWinMonitor();
    void stopKWinMonitor();
    void startSessionMonitors();
    void stopSessionMonitors();
    void applyOutputs(const QSet<QString> &outputs);
    void notifySessionStateIfChanged(bool prevState);

    QString m_backendMode;
    QString m_kwinScriptPath;
    QString m_loginSessionPath;
    bool m_kwinLoaded = false;
    bool m_dbusRegistered = false;
    bool m_sessionMonitorsActive = false;
    bool m_screenLocked = false;
    bool m_systemSleeping = false;

    QTimer *m_pollTimer = nullptr;
    QProcess *m_pollProc = nullptr;
    QSet<QString> m_obscuredOutputs;
};

} // namespace wayloom
