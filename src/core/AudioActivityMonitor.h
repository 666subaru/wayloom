#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVector>
#include <functional>

namespace wayloom {

// Monitors PipeWire (pw-dump) or PulseAudio (pactl list) asynchronously
// to detect whether any external application (music player, browser, game, etc.) is
// currently playing audible audio on any real playback sink (or the default/wallpaper sink),
// strictly excluding Wayloom's own wallpaper backends, DSP/filter chains (e.g. EasyEffects),
// and off-sink virtual microphone null sinks (e.g. pacat -> urdp_tablet_mic_in).
//
// Browsers keep a paused stream open for many seconds while sending pure silence, so on
// PipeWire every candidate stream is also metered with pw-record: only its peak is looked
// at and the samples are dropped. When metering is impossible an open stream counts as sound.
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

    // object.serial of every external stream that could be audible (0 when it has no serial)
    static QVector<qint64> externalStreamsFromPwDump(
        const QByteArray &jsonBytes,
        qint64 selfPid,
        const QSet<qint64> &excludedPids,
        const std::function<bool(qint64)> &isDescendantOfSelf = {});

    // True when raw little-endian f32 samples contain anything above digital silence.
    // Consumes whole samples and leaves a trailing partial one in the buffer.
    static bool takeAudibleSamples(QByteArray &f32Buffer);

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
    struct LevelMeter {
        QPointer<QProcess> proc;
        QByteArray pending;
        QElapsedTimer age;
        bool gotData = false;
        bool failed = false;
    };

    void noteAudible(int holdMs);
    void syncMeters(const QVector<qint64> &serials);
    void startMeter(qint64 serial);
    void stopMeters();
    static void discardProcess(QProcess *proc);

    QTimer *m_pollTimer = nullptr;
    QPointer<QProcess> m_probeProc;
    std::function<QSet<qint64>()> m_excludedPidsProvider;
    QString m_pwDumpPath;
    QString m_pactlPath;
    QString m_pwRecordPath;
    QHash<qint64, LevelMeter> m_meters;
    QTimer *m_releaseTimer = nullptr;
    bool m_enabled = false;
    bool m_otherAudioPlaying = false;
};

} // namespace wayloom
