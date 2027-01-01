#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QTimer>
#include <functional>

namespace wayloom {

// Monitors PipeWire (pw-dump) or PulseAudio (pactl list) asynchronously
// to detect whether any external application (music player, browser, game, etc.) is
// currently playing audible audio on any real playback sink (or the default/wallpaper sink),
// strictly excluding Wayloom's own wallpaper backends, DSP/filter chains (e.g. EasyEffects),
// and off-sink virtual microphone null sinks (e.g. pacat -> urdp_tablet_mic_in).
class AudioActivityMonitor : public QObject {
    Q_OBJECT

public:
    explicit AudioActivityMonitor(QObject *parent = nullptr);
    ~AudioActivityMonitor() override;

    void setEnabled(bool enabled);
    bool isEnabled() const { return m_enabled; }
    bool isOtherAudioPlaying() const { return m_otherAudioPlaying; }

    void setExcludedPidsProvider(std::function<QSet<qint64>()> provider);
    void pollNow();

    // Pure parsing helpers exposed for deterministic testing
    static bool detectExternalAudioFromPwDump(
        const QByteArray &jsonBytes,
        qint64 selfPid,
        const QSet<qint64> &excludedPids,
        const std::function<bool(qint64)> &isDescendantOfSelf = {});

    static bool detectExternalAudioFromPactl(
        const QString &pactlText,
        qint64 selfPid,
        const QSet<qint64> &excludedPids,
        const std::function<bool(qint64)> &isDescendantOfSelf = {},
        const QString &defaultSinkName = {});

    static bool isPidDescendantOf(qint64 pid, qint64 ancestorPid);

Q_SIGNALS:
    void otherAudioPlayingChanged(bool playing);

private:
    void handleSampleResult(bool detectedNow);

    QTimer *m_pollTimer = nullptr;
    QPointer<QProcess> m_probeProc;
    std::function<QSet<qint64>()> m_excludedPidsProvider;
    QString m_pwDumpPath;
    QString m_pactlPath;
    bool m_enabled = false;
    bool m_otherAudioPlaying = false;
    int m_silentStreak = 0;
};

} // namespace wayloom
