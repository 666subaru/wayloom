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
    QString backendMode() const { return m_backendMode; }

public Q_SLOTS:
    // Invoked over session D-Bus by the KWin script when fullscreen/maximized state changes
    Q_SCRIPTABLE void reportFullscreenOutputs(const QString &joinedOutputs);

Q_SIGNALS:
    void obscuredOutputsChanged(const QSet<QString> &outputs);

private Q_SLOTS:
    void onFallbackPoll();

private:
    bool startKWinMonitor();
    void stopKWinMonitor();
    void applyOutputs(const QSet<QString> &outputs);

    QString m_backendMode;
    QString m_kwinScriptPath;
    bool m_kwinLoaded = false;
    bool m_dbusRegistered = false;

    QTimer *m_pollTimer = nullptr;
    QProcess *m_pollProc = nullptr;
    QSet<QString> m_obscuredOutputs;
};

} // namespace wayloom
