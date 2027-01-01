#include "AudioActivityMonitor.h"

#include "HostEnv.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVector>
#include <cmath>
#include <cstring>

namespace wayloom {

namespace {
// Keep wallpapers muted this long after the last audible sample, so gaps between tracks
// do not briefly leak wallpaper audio.
constexpr int kSilenceHoldMs = 3000;
// Without a level meter only the polls refresh the hold, so it has to outlast a slow poll.
constexpr int kUnmeteredHoldMs = 4000;
constexpr int kMeterStartupMs = 1200;
constexpr int kMaxMeters = 4;
constexpr float kAudiblePeak = 2e-5f; // about -94 dBFS: anything but digital silence

bool isIgnoredMediaRole(const QString &role) {
    const QString r = role.trimmed().toLower();
    return r == QLatin1String("notification") || r == QLatin1String("event");
}

bool isOwnAudioStream(qint64 pid,
                      const QString &appName,
                      const QString &nodeName,
                      const QString &binaryName,
                      qint64 selfPid,
                      const QSet<qint64> &excludedPids,
                      const std::function<bool(qint64)> &isDescendantOfSelf) {
    if (pid > 0) {
        if (pid == selfPid || excludedPids.contains(pid)) {
            return true;
        }
        if (isDescendantOfSelf && isDescendantOfSelf(pid)) {
            return true;
        }
    }

    const QString appLow = appName.trimmed().toLower();
    const QString nodeLow = nodeName.trimmed().toLower();
    const QString binLow = binaryName.trimmed().toLower();
    if (appLow == QLatin1String("wayloom") || nodeLow == QLatin1String("wayloom") ||
        binLow == QLatin1String("wayloom")) {
        return true;
    }
    if (appLow == QLatin1String("wallpaper engine") || nodeLow == QLatin1String("wallpaper engine")) {
        return true;
    }
    if (appLow == QLatin1String("linux-wallpaperengine") ||
        nodeLow == QLatin1String("linux-wallpaperengine") ||
        binLow == QLatin1String("linux-wallpaperengine")) {
        return true;
    }
    return false;
}

QString dspFamilyForText(const QString &text) {
    const QString low = text.trimmed().toLower();
    if (low.isEmpty()) {
        return {};
    }
    if (low == QLatin1String("easyeffects") ||
        low == QLatin1String("easy effects") ||
        low == QLatin1String("com.github.wwmm.easyeffects") ||
        low.startsWith(QLatin1String("easyeffects")) ||
        low.startsWith(QLatin1String("ee_soe_")) ||
        low.startsWith(QLatin1String("ee_sie_"))) {
        return QStringLiteral("easyeffects");
    }
    if (low == QLatin1String("pulseeffects") || low.startsWith(QLatin1String("pulseeffects"))) {
        return QStringLiteral("pulseeffects");
    }
    if (low == QLatin1String("jamesdsp") ||
        low == QLatin1String("me.timschneeberger.jdsp4linux") ||
        low.startsWith(QLatin1String("jamesdsp"))) {
        return QStringLiteral("jamesdsp");
    }
    return {};
}

QString dspFamilyForStream(const QString &appName,
                           const QString &nodeName,
                           const QString &binaryName,
                           const QString &appId) {
    for (const QString *cand : {&appId, &appName, &nodeName, &binaryName}) {
        const QString fam = dspFamilyForText(*cand);
        if (!fam.isEmpty()) {
            return fam;
        }
    }
    return {};
}

bool isAudioProcessorStream(const QString &appName,
                            const QString &nodeName,
                            const QString &binaryName,
                            const QString &appId,
                            const QString &role,
                            const QString &linkGroup) {
    const QString roleLow = role.trimmed().toLower();
    if (roleLow == QLatin1String("dsp") || roleLow == QLatin1String("filter")) {
        return true;
    }
    if (!linkGroup.trimmed().isEmpty()) {
        return true;
    }
    if (!dspFamilyForStream(appName, nodeName, binaryName, appId).isEmpty()) {
        return true;
    }
    const QString nodeLow = nodeName.trimmed().toLower();
    const QString appLow = appName.trimmed().toLower();
    if (nodeLow == QLatin1String("pipewire-filter-chain") ||
        appLow == QLatin1String("pipewire-filter-chain")) {
        return true;
    }
    return false;
}

struct SinkInfo {
    int id = 0;
    QString name;
    QString serial;
    QString factory;
    QString deviceApi;
    QString driver;
    QString linkGroup;
    qint64 pid = 0;
    bool nodeVirtual = false;
};

bool isHardwarePlaybackSink(const SinkInfo &s) {
    const QString factoryLow = s.factory.trimmed().toLower();
    const QString apiLow = s.deviceApi.trimmed().toLower();
    const QString driverLow = s.driver.trimmed().toLower();
    const QString nameLow = s.name.trimmed().toLower();

    if (s.nodeVirtual || factoryLow == QLatin1String("support.null-audio-sink")) {
        return false;
    }
    if (driverLow.contains(QStringLiteral("module-null-sink"))) {
        return false;
    }
    if (!dspFamilyForText(nameLow).isEmpty()) {
        return false;
    }
    if (apiLow == QLatin1String("alsa") ||
        apiLow == QLatin1String("bluez5") ||
        apiLow == QLatin1String("bluez") ||
        apiLow == QLatin1String("raop") ||
        apiLow == QLatin1String("jack") ||
        apiLow == QLatin1String("oss")) {
        return true;
    }
    if (factoryLow.startsWith(QLatin1String("api."))) {
        return true;
    }
    if (driverLow.contains(QStringLiteral("alsa")) ||
        driverLow.contains(QStringLiteral("bluez")) ||
        driverLow.contains(QStringLiteral("raop")) ||
        driverLow.contains(QStringLiteral("oss"))) {
        return true;
    }
    if (nameLow.startsWith(QLatin1String("alsa_output.")) ||
        nameLow.startsWith(QLatin1String("bluez_output.")) ||
        nameLow.startsWith(QLatin1String("raop_sink."))) {
        return true;
    }
    return false;
}

bool looksLikeVirtualMicTarget(const QString &target) {
    const QString low = target.trimmed().toLower();
    return low.contains(QStringLiteral("mic_in")) ||
           low.contains(QStringLiteral("virtual_mic")) ||
           low.contains(QStringLiteral("virtual-mic")) ||
           low.endsWith(QStringLiteral("_mic"));
}
} // namespace

AudioActivityMonitor::AudioActivityMonitor(QObject *parent)
    : QObject(parent)
    , m_pollTimer(new QTimer(this))
    , m_pwDumpPath(QStandardPaths::findExecutable(QStringLiteral("pw-dump")))
    , m_pactlPath(QStandardPaths::findExecutable(QStringLiteral("pactl")))
    , m_pwRecordPath(QStandardPaths::findExecutable(QStringLiteral("pw-record")))
    , m_releaseTimer(new QTimer(this)) {
    m_releaseTimer->setSingleShot(true);
    connect(m_releaseTimer, &QTimer::timeout, this, [this]() {
        if (m_otherAudioPlaying) {
            m_otherAudioPlaying = false;
            Q_EMIT otherAudioPlayingChanged(false);
        }
    });
    m_pollTimer->setInterval(1500);
    connect(m_pollTimer, &QTimer::timeout, this, &AudioActivityMonitor::pollNow);
}

AudioActivityMonitor::~AudioActivityMonitor() {
    m_pollTimer->stop();
    if (m_probeProc) {
        m_probeProc->disconnect(this);
        if (m_probeProc->state() != QProcess::NotRunning) {
            m_probeProc->kill();
            m_probeProc->waitForFinished(300);
        }
        m_probeProc->deleteLater();
    }
    for (const LevelMeter &m : std::as_const(m_meters)) {
        if (m.proc) {
            m.proc->disconnect(this);
            m.proc->kill();
        }
    }
    for (const LevelMeter &m : std::as_const(m_meters)) {
        if (m.proc) {
            m.proc->waitForFinished(300);
        }
    }
}

void AudioActivityMonitor::setExcludedPidsProvider(std::function<QSet<qint64>()> provider) {
    m_excludedPidsProvider = std::move(provider);
}

void AudioActivityMonitor::setEnabled(bool enabled) {
    if (m_enabled == enabled) {
        return;
    }
    m_enabled = enabled;

    if (!m_enabled) {
        m_pollTimer->stop();
        if (m_probeProc) {
            QProcess *old = m_probeProc;
            m_probeProc = nullptr;
            discardProcess(old);
        }
        stopMeters();
        m_releaseTimer->stop();
        if (m_otherAudioPlaying) {
            m_otherAudioPlaying = false;
            Q_EMIT otherAudioPlayingChanged(false);
        }
        return;
    }

    if (m_pwDumpPath.isEmpty()) {
        m_pwDumpPath = QStandardPaths::findExecutable(QStringLiteral("pw-dump"));
    }
    if (m_pactlPath.isEmpty()) {
        m_pactlPath = QStandardPaths::findExecutable(QStringLiteral("pactl"));
    }
    if (m_pwRecordPath.isEmpty()) {
        m_pwRecordPath = QStandardPaths::findExecutable(QStringLiteral("pw-record"));
    }

    m_pollTimer->start();
    pollNow();
}

void AudioActivityMonitor::pollNow() {
    if (!m_enabled || m_probeProc) {
        return;
    }

    const bool usePwDump = !m_pwDumpPath.isEmpty();
    const bool usePactl = !usePwDump && !m_pactlPath.isEmpty();
    if (!usePwDump && !usePactl) {
        return;
    }

    const qint64 selfPid = QCoreApplication::applicationPid();
    const QSet<qint64> excluded = m_excludedPidsProvider ? m_excludedPidsProvider() : QSet<qint64>{};

    auto *proc = new QProcess(this);
    m_probeProc = proc;
    QProcessEnvironment env = cleanHostEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    proc->setProcessEnvironment(env);

    connect(proc, &QProcess::finished, this,
            [this, proc, usePwDump, selfPid, excluded](int exitCode, QProcess::ExitStatus exitStatus) {
        const QByteArray raw = proc->readAllStandardOutput();
        if (m_probeProc == proc) {
            m_probeProc = nullptr;
        }
        proc->deleteLater();

        if (!m_enabled || exitStatus != QProcess::NormalExit || exitCode != 0) {
            return;
        }

        auto descendantCheck = [selfPid](qint64 pid) {
            return isPidDescendantOf(pid, selfPid);
        };
        if (usePwDump) {
            syncMeters(externalStreamsFromPwDump(raw, selfPid, excluded, descendantCheck));
        } else if (detectExternalAudioFromPactl(QString::fromUtf8(raw), selfPid, excluded, descendantCheck)) {
            noteAudible(kUnmeteredHoldMs);
        }
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError) {
        if (m_probeProc == proc) {
            m_probeProc = nullptr;
        }
        proc->deleteLater();
    });

    if (usePwDump) {
        // Full pw-dump includes Nodes, Links, and Metadata (default.audio.sink) so we can
        // distinguish real hardware/default sinks from off-sink virtual microphones & DSP chains.
        proc->start(m_pwDumpPath, {});
    } else {
        // Full `pactl list` provides both Sink and Sink Input sections in a single command.
        proc->start(m_pactlPath, {QStringLiteral("list")});
    }
}

void AudioActivityMonitor::noteAudible(int holdMs) {
    if (!m_enabled) {
        return;
    }
    m_releaseTimer->start(holdMs);
    if (!m_otherAudioPlaying) {
        m_otherAudioPlaying = true;
        Q_EMIT otherAudioPlayingChanged(true);
    }
}

void AudioActivityMonitor::syncMeters(const QVector<qint64> &serials) {
    const QSet<qint64> wanted(serials.constBegin(), serials.constEnd());
    for (auto it = m_meters.begin(); it != m_meters.end();) {
        if (wanted.contains(it.key())) {
            ++it;
            continue;
        }
        discardProcess(it->proc);
        it = m_meters.erase(it);
    }

    bool unmetered = false;
    for (qint64 serial : wanted) {
        if (!m_meters.contains(serial)) {
            if (serial <= 0 || m_pwRecordPath.isEmpty() || m_meters.size() >= kMaxMeters) {
                unmetered = true;
                continue;
            }
            startMeter(serial);
        }
        const LevelMeter m = m_meters.value(serial);
        if (m.failed || (!m.gotData && m.age.elapsed() > kMeterStartupMs)) {
            unmetered = true;
        }
    }
    if (unmetered) {
        noteAudible(kUnmeteredHoldMs);
    }
}

void AudioActivityMonitor::startMeter(qint64 serial) {
    auto *proc = new QProcess(this);
    proc->setProcessEnvironment(cleanHostEnvironment());
    proc->setStandardErrorFile(QProcess::nullDevice());

    LevelMeter &meter = m_meters[serial];
    meter = LevelMeter{};
    meter.proc = proc;
    meter.age.start();

    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc, serial]() {
        const auto it = m_meters.find(serial);
        if (it == m_meters.end() || it->proc != proc) {
            return;
        }
        it->gotData = true;
        it->pending += proc->readAllStandardOutput();
        if (takeAudibleSamples(it->pending)) {
            noteAudible(kSilenceHoldMs);
        }
    });
    const auto ended = [this, proc, serial]() {
        proc->deleteLater();
        const auto it = m_meters.find(serial);
        if (it == m_meters.end() || it->proc != proc) {
            return;
        }
        if (it->gotData) {
            m_meters.erase(it); // Stream closed; the next poll starts over if it is still there
        } else {
            it->proc = nullptr;
            it->failed = true;
        }
    };
    connect(proc, &QProcess::finished, this, ended);
    connect(proc, &QProcess::errorOccurred, this, [ended](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            ended();
        }
    });

    // The dont-* properties make pw-record exit instead of falling back to another source
    // (such as the microphone); passive keeps the metered stream free to go idle. The Internal
    // media class keeps desktops from reporting the meter as an app using the microphone.
    proc->start(m_pwRecordPath,
                {QStringLiteral("--raw"),
                 QStringLiteral("--target"), QString::number(serial),
                 QStringLiteral("--rate"), QStringLiteral("8000"),
                 QStringLiteral("--channels"), QStringLiteral("1"),
                 QStringLiteral("--format"), QStringLiteral("f32"),
                 QStringLiteral("-P"),
                 QStringLiteral("{ node.name=wayloom-level application.name=Wayloom "
                                "media.class=Stream/Input/Audio/Internal "
                                "node.passive=true node.dont-fallback=true node.dont-reconnect=true "
                                "node.dont-move=true state.restore-props=false state.restore-target=false }"),
                 QStringLiteral("-")});
}

void AudioActivityMonitor::stopMeters() {
    for (const LevelMeter &m : std::as_const(m_meters)) {
        discardProcess(m.proc);
    }
    m_meters.clear();
}

void AudioActivityMonitor::discardProcess(QProcess *proc) {
    if (!proc) {
        return;
    }
    proc->disconnect();
    if (proc->state() == QProcess::NotRunning) {
        proc->deleteLater();
        return;
    }
    connect(proc, &QProcess::finished, proc, &QObject::deleteLater);
    connect(proc, &QProcess::errorOccurred, proc, &QObject::deleteLater);
    proc->kill();
}

bool AudioActivityMonitor::takeAudibleSamples(QByteArray &f32Buffer) {
    const qsizetype count = f32Buffer.size() / qsizetype(sizeof(float));
    bool audible = false;
    for (qsizetype i = 0; i < count && !audible; ++i) {
        float v = 0.0f;
        std::memcpy(&v, f32Buffer.constData() + i * qsizetype(sizeof(float)), sizeof(float));
        audible = std::fabs(v) > kAudiblePeak;
    }
    f32Buffer.remove(0, count * qsizetype(sizeof(float)));
    return audible;
}

bool AudioActivityMonitor::isPidDescendantOf(qint64 pid, qint64 ancestorPid) {
    if (pid <= 1 || ancestorPid <= 1) {
        return false;
    }
    qint64 cur = pid;
    for (int depth = 0; depth < 16 && cur > 1; ++depth) {
        if (cur == ancestorPid) {
            return true;
        }
        QFile f(QStringLiteral("/proc/%1/stat").arg(cur));
        if (!f.open(QIODevice::ReadOnly)) {
            return false;
        }
        const QByteArray line = f.readAll();
        const int closeParen = line.lastIndexOf(')');
        if (closeParen < 0 || closeParen + 2 >= line.size()) {
            return false;
        }
        // After ") ", fields are: state(0) ppid(1) ...
        const QList<QByteArray> fields = line.mid(closeParen + 2).split(' ');
        if (fields.size() < 2) {
            return false;
        }
        bool ok = false;
        const qint64 ppid = fields.at(1).toLongLong(&ok);
        if (!ok || ppid <= 1 || ppid == cur) {
            return false;
        }
        cur = ppid;
    }
    return false;
}

bool AudioActivityMonitor::detectExternalAudioFromPwDump(
    const QByteArray &jsonBytes,
    qint64 selfPid,
    const QSet<qint64> &excludedPids,
    const std::function<bool(qint64)> &isDescendantOfSelf) {
    return !externalStreamsFromPwDump(jsonBytes, selfPid, excludedPids, isDescendantOfSelf).isEmpty();
}

QVector<qint64> AudioActivityMonitor::externalStreamsFromPwDump(
    const QByteArray &jsonBytes,
    qint64 selfPid,
    const QSet<qint64> &excludedPids,
    const std::function<bool(qint64)> &isDescendantOfSelf) {
    if (jsonBytes.isEmpty()) {
        return {};
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        return {};
    }

    auto extractMetaSinkName = [](const QJsonValue &val) -> QString {
        if (val.isObject()) {
            return val.toObject().value(QStringLiteral("name")).toString().trimmed();
        }
        if (val.isString()) {
            const QString raw = val.toString().trimmed();
            if (raw.startsWith(QLatin1Char('{'))) {
                const QJsonDocument inner = QJsonDocument::fromJson(raw.toUtf8());
                if (inner.isObject()) {
                    return inner.object().value(QStringLiteral("name")).toString().trimmed();
                }
            }
            return raw;
        }
        return {};
    };

    struct StreamInfo {
        int id = 0;
        qint64 serial = 0;
        qint64 pid = 0;
        bool running = false;
        bool mutedOrSilent = false;
        bool ignoredRole = false;
        bool isOwn = false;
        bool isProcessor = false;
        QString dspFamily;
        QString linkGroup;
        QString targetObject;
    };

    QString defaultSinkName;
    QString configuredDefaultSinkName;
    QHash<int, SinkInfo> sinksById;
    QHash<QString, int> sinkIdByName;
    QHash<QString, int> sinkIdBySerial;
    QHash<int, QSet<int>> linkedInputNodes;
    QVector<StreamInfo> streams;

    // Native PipeWire streams (e.g. Wayloom's own in-process libmpv) carry no PID themselves;
    // it is only recorded on the client object that owns the stream.
    QHash<int, qint64> pidByClientId;
    for (const QJsonValue &val : doc.array()) {
        const QJsonObject obj = val.toObject();
        if (obj.value(QStringLiteral("type")).toString() != QLatin1String("PipeWire:Interface:Client")) {
            continue;
        }
        const QJsonObject props = obj.value(QStringLiteral("info")).toObject()
                                      .value(QStringLiteral("props")).toObject();
        qint64 pid = props.value(QStringLiteral("application.process.id")).toVariant().toLongLong();
        if (pid <= 0) {
            pid = props.value(QStringLiteral("pipewire.sec.pid")).toVariant().toLongLong();
        }
        if (pid > 0) {
            pidByClientId.insert(obj.value(QStringLiteral("id")).toInt(0), pid);
        }
    }

    for (const QJsonValue &val : doc.array()) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        const QString type = obj.value(QStringLiteral("type")).toString();

        if (type == QLatin1String("PipeWire:Interface:Metadata")) {
            for (const QJsonValue &mv : obj.value(QStringLiteral("metadata")).toArray()) {
                if (!mv.isObject()) continue;
                const QJsonObject mo = mv.toObject();
                const QString key = mo.value(QStringLiteral("key")).toString();
                if (key == QLatin1String("default.audio.sink")) {
                    const QString name = extractMetaSinkName(mo.value(QStringLiteral("value")));
                    if (!name.isEmpty()) defaultSinkName = name;
                } else if (key == QLatin1String("default.configured.audio.sink")) {
                    const QString name = extractMetaSinkName(mo.value(QStringLiteral("value")));
                    if (!name.isEmpty()) configuredDefaultSinkName = name;
                }
            }
            continue;
        }

        if (type == QLatin1String("PipeWire:Interface:Link")) {
            const QJsonObject info = obj.value(QStringLiteral("info")).toObject();
            const int outNode = info.value(QStringLiteral("output-node-id")).toInt(0);
            const int inNode = info.value(QStringLiteral("input-node-id")).toInt(0);
            if (outNode > 0 && inNode > 0) {
                linkedInputNodes[outNode].insert(inNode);
            }
            continue;
        }

        if (type != QLatin1String("PipeWire:Interface:Node")) {
            continue;
        }

        const int nodeId = obj.value(QStringLiteral("id")).toInt(0);
        const QJsonObject info = obj.value(QStringLiteral("info")).toObject();
        const QJsonObject props = info.value(QStringLiteral("props")).toObject();
        const QString mediaClass = props.value(QStringLiteral("media.class")).toString();

        if (mediaClass.contains(QStringLiteral("Audio/Sink"), Qt::CaseInsensitive) ||
            mediaClass.contains(QStringLiteral("Audio/Duplex"), Qt::CaseInsensitive)) {
            SinkInfo si;
            si.id = nodeId;
            si.name = props.value(QStringLiteral("node.name")).toString().trimmed();
            si.serial = props.value(QStringLiteral("object.serial")).toVariant().toString().trimmed();
            si.factory = props.value(QStringLiteral("factory.name")).toString().trimmed();
            si.deviceApi = props.value(QStringLiteral("device.api")).toString().trimmed();
            si.linkGroup = props.value(QStringLiteral("node.link-group")).toString().trimmed();
            si.pid = props.value(QStringLiteral("application.process.id")).toVariant().toLongLong();
            const QJsonValue virtVal = props.value(QStringLiteral("node.virtual"));
            si.nodeVirtual = virtVal.isBool()
                                 ? virtVal.toBool(false)
                                 : (virtVal.toString().compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0);
            if (si.id > 0 && !si.name.isEmpty()) {
                sinksById.insert(si.id, si);
                sinkIdByName.insert(si.name, si.id);
                if (!si.serial.isEmpty()) {
                    sinkIdBySerial.insert(si.serial, si.id);
                }
            }
            continue;
        }

        if (!mediaClass.contains(QStringLiteral("Stream/Output/Audio"), Qt::CaseInsensitive)) {
            continue;
        }

        StreamInfo st;
        st.id = nodeId;
        st.serial = props.value(QStringLiteral("object.serial")).toVariant().toLongLong();
        st.running = (info.value(QStringLiteral("state")).toString() == QLatin1String("running"));
        const QString role = props.value(QStringLiteral("media.role")).toString();
        st.ignoredRole = isIgnoredMediaRole(role);
        st.linkGroup = props.value(QStringLiteral("node.link-group")).toString().trimmed();
        st.targetObject = props.value(QStringLiteral("target.object")).toVariant().toString().trimmed();

        const QJsonArray paramProps = info.value(QStringLiteral("params")).toObject()
                                          .value(QStringLiteral("Props")).toArray();
        for (const QJsonValue &pv : paramProps) {
            if (!pv.isObject()) {
                continue;
            }
            const QJsonObject po = pv.toObject();
            if (po.value(QStringLiteral("mute")).toBool(false) ||
                po.value(QStringLiteral("softMute")).toBool(false)) {
                st.mutedOrSilent = true;
                break;
            }
            const QJsonArray chVols = po.value(QStringLiteral("channelVolumes")).toArray();
            if (!chVols.isEmpty()) {
                bool anyNonZero = false;
                for (const QJsonValue &cv : chVols) {
                    if (cv.toDouble(0.0) > 0.0001) {
                        anyNonZero = true;
                        break;
                    }
                }
                if (!anyNonZero) {
                    st.mutedOrSilent = true;
                    break;
                }
            } else if (po.contains(QStringLiteral("volume")) && po.value(QStringLiteral("volume")).toDouble(1.0) <= 0.0001) {
                st.mutedOrSilent = true;
                break;
            }
        }

        st.pid = props.value(QStringLiteral("application.process.id")).toVariant().toLongLong();
        if (st.pid <= 0) {
            st.pid = pidByClientId.value(props.value(QStringLiteral("client.id")).toVariant().toInt(), 0);
        }
        const QString appName = props.value(QStringLiteral("application.name")).toString();
        const QString nodeName = props.value(QStringLiteral("node.name")).toString();
        const QString binary = props.value(QStringLiteral("application.process.binary")).toString();
        const QString appId = props.value(QStringLiteral("application.id")).toString();
        st.isOwn = isOwnAudioStream(st.pid, appName, nodeName, binary, selfPid, excludedPids, isDescendantOfSelf);
        st.dspFamily = dspFamilyForStream(appName, nodeName, binary, appId);
        st.isProcessor = isAudioProcessorStream(appName, nodeName, binary, appId, role, st.linkGroup);
        streams.append(std::move(st));
    }

    auto resolveSinkId = [&](const QString &target) -> int {
        if (target.isEmpty()) return 0;
        if (sinkIdByName.contains(target)) return sinkIdByName.value(target);
        if (sinkIdBySerial.contains(target)) return sinkIdBySerial.value(target);
        bool ok = false;
        const int asId = target.toInt(&ok);
        if (ok && sinksById.contains(asId)) return asId;
        return 0;
    };

    auto streamTargetSinks = [&](const StreamInfo &st) -> QSet<int> {
        QSet<int> out;
        for (int inId : linkedInputNodes.value(st.id)) {
            if (sinksById.contains(inId)) {
                out.insert(inId);
            }
        }
        if (out.isEmpty() && !st.targetObject.isEmpty()) {
            const int targetSid = resolveSinkId(st.targetObject);
            if (targetSid > 0) {
                out.insert(targetSid);
            }
        }
        return out;
    };

    // Relevant playback sinks =
    //  1) All real hardware/network playback sinks (Speakers, HDMI/DP, Bluetooth, USB DAC, etc.)
    //  2) The system default playback sink (covers selected virtual sinks like urdp_tablet or easyeffects_sink)
    //  3) Any sink currently receiving Wayloom's own audio
    //  4) Any virtual DSP sink (e.g. easyeffects_sink / jamesdsp_sink) backed by a DSP stream feeding a relevant sink
    // Off-sink virtual null sinks (e.g. urdp_tablet_mic_in, OBS/DroidCam virtual mics) stay excluded.
    QSet<int> relevantSinkIds;
    for (auto it = sinksById.constBegin(); it != sinksById.constEnd(); ++it) {
        if (isHardwarePlaybackSink(it.value())) {
            relevantSinkIds.insert(it.key());
        }
    }

    const QString effectiveDefaultSink = !defaultSinkName.isEmpty() ? defaultSinkName : configuredDefaultSinkName;
    if (!effectiveDefaultSink.isEmpty()) {
        const int defId = sinkIdByName.value(effectiveDefaultSink, 0);
        if (defId > 0) {
            relevantSinkIds.insert(defId);
        }
    }

    for (const StreamInfo &st : streams) {
        if (!st.isOwn) continue;
        relevantSinkIds.unite(streamTargetSinks(st));
    }

    // Propagate through DSP/filter-chain processors so apps routed into a virtual DSP sink
    // (like Spotify -> easyeffects_sink -> EasyEffects -> Speaker) still count when Speaker is default.
    for (const StreamInfo &st : streams) {
        if (!st.isProcessor) continue;
        const QSet<int> procOut = streamTargetSinks(st);
        bool feedsRelevant = false;
        for (int sid : procOut) {
            if (relevantSinkIds.contains(sid)) {
                feedsRelevant = true;
                break;
            }
        }
        if (!feedsRelevant) continue;

        for (auto it = sinksById.constBegin(); it != sinksById.constEnd(); ++it) {
            const SinkInfo &si = it.value();
            if (relevantSinkIds.contains(si.id)) continue;
            const bool directLink = linkedInputNodes.value(si.id).contains(st.id);
            const bool sameLinkGroup = !st.linkGroup.isEmpty() && si.linkGroup == st.linkGroup;
            const bool samePid = st.pid > 0 && si.pid == st.pid;
            const bool sameDspFamily = !st.dspFamily.isEmpty() && dspFamilyForText(si.name) == st.dspFamily;
            if (directLink || sameLinkGroup || samePid || sameDspFamily) {
                relevantSinkIds.insert(si.id);
            }
        }
    }

    QVector<qint64> external;
    for (const StreamInfo &st : streams) {
        if (st.isOwn || st.isProcessor || !st.running || st.mutedOrSilent || st.ignoredRole) {
            continue;
        }

        if (!relevantSinkIds.isEmpty()) {
            const QSet<int> targetSinks = streamTargetSinks(st);
            if (!targetSinks.isEmpty()) {
                bool onRelevantSink = false;
                for (int sid : targetSinks) {
                    if (relevantSinkIds.contains(sid)) {
                        onRelevantSink = true;
                        break;
                    }
                }
                if (!onRelevantSink) {
                    continue;
                }
            } else if (!st.targetObject.isEmpty()) {
                if (looksLikeVirtualMicTarget(st.targetObject) && st.targetObject != effectiveDefaultSink) {
                    continue;
                }
                if (!effectiveDefaultSink.isEmpty() && st.targetObject != effectiveDefaultSink) {
                    continue;
                }
            }
        }

        external.append(st.serial);
    }

    return external;
}

bool AudioActivityMonitor::detectExternalAudioFromPactl(
    const QString &pactlText,
    qint64 selfPid,
    const QSet<qint64> &excludedPids,
    const std::function<bool(qint64)> &isDescendantOfSelf,
    const QString &defaultSinkName) {
    if (pactlText.isEmpty()) {
        return false;
    }

    static const QRegularExpression sinkHeaderRe(QStringLiteral(R"re(^Sink #(\d+))re"));
    static const QRegularExpression sinkInputHeaderRe(QStringLiteral(R"re(^Sink Input #(\d+))re"));
    static const QRegularExpression clientHeaderRe(QStringLiteral(R"re(^Client #(\d+))re"));
    static const QRegularExpression otherSectionRe(QStringLiteral(R"re(^(Module|Source|Source Output|Sample|Card) #)re"));
    static const QRegularExpression propRe(QStringLiteral(R"re(^\s*([a-zA-Z0-9._-]+)\s*=\s*"([^"]*)")re"));
    static const QRegularExpression pctRe(QStringLiteral(R"re((\d+)%)re"));

    struct Block {
        int sinkId = -1;
        int clientId = -1;
        bool corked = false;
        bool muted = false;
        bool hasVolume = false;
        bool anyNonZeroVol = false;
        qint64 pid = 0;
        QString appName;
        QString nodeName;
        QString binary;
        QString appId;
        QString role;
        QString linkGroup;
        QString targetObject;
    };

    enum class Section { None, Sink, SinkInput, Client };
    Section sec = Section::None;
    SinkInfo curSink;
    Block curInput;
    int curClientId = -1;

    QHash<int, SinkInfo> sinksById;
    QHash<QString, int> sinkIdByName;
    QVector<Block> inputs;
    QHash<int, qint64> pidByClientId;

    auto flushSection = [&]() {
        if (sec == Section::Sink && curSink.id >= 0) {
            sinksById.insert(curSink.id, curSink);
            if (!curSink.name.isEmpty()) {
                sinkIdByName.insert(curSink.name, curSink.id);
            }
        } else if (sec == Section::SinkInput) {
            inputs.append(curInput);
        }
        sec = Section::None;
    };

    for (const QString &line : pactlText.split(QLatin1Char('\n'))) {
        if (const auto m = sinkHeaderRe.match(line); m.hasMatch()) {
            flushSection();
            sec = Section::Sink;
            curSink = SinkInfo{};
            curSink.id = m.captured(1).toInt();
            continue;
        }
        if (sinkInputHeaderRe.match(line).hasMatch()) {
            flushSection();
            sec = Section::SinkInput;
            curInput = Block{};
            continue;
        }
        if (const auto m = clientHeaderRe.match(line); m.hasMatch()) {
            flushSection();
            sec = Section::Client;
            curClientId = m.captured(1).toInt();
            continue;
        }
        if (otherSectionRe.match(line).hasMatch()) {
            flushSection();
            continue;
        }
        if (sec == Section::None) {
            continue;
        }

        const QString trimmed = line.trimmed();
        if (sec == Section::Sink) {
            if (trimmed.startsWith(QLatin1String("Name:"))) {
                curSink.name = trimmed.mid(5).trimmed();
            } else if (trimmed.startsWith(QLatin1String("Driver:"))) {
                curSink.driver = trimmed.mid(7).trimmed();
            } else if (const auto pm = propRe.match(line); pm.hasMatch()) {
                const QString key = pm.captured(1);
                const QString val = pm.captured(2);
                if (key == QLatin1String("factory.name")) {
                    curSink.factory = val;
                } else if (key == QLatin1String("device.api")) {
                    curSink.deviceApi = val;
                } else if (key == QLatin1String("node.virtual")) {
                    curSink.nodeVirtual = (val.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0);
                } else if (key == QLatin1String("node.link-group")) {
                    curSink.linkGroup = val;
                } else if (key == QLatin1String("application.process.id")) {
                    curSink.pid = val.toLongLong();
                }
            }
            continue;
        }

        if (sec == Section::Client) {
            if (const auto pm = propRe.match(line);
                pm.hasMatch() && pm.captured(1) == QLatin1String("application.process.id")) {
                pidByClientId.insert(curClientId, pm.captured(2).toLongLong());
            }
            continue;
        }

        // Section::SinkInput
        if (trimmed.startsWith(QLatin1String("Sink:"))) {
            bool ok = false;
            const int sid = trimmed.mid(5).trimmed().toInt(&ok);
            if (ok) curInput.sinkId = sid;
        } else if (trimmed.startsWith(QLatin1String("Client:"))) {
            bool ok = false;
            const int cid = trimmed.mid(7).trimmed().toInt(&ok);
            if (ok) curInput.clientId = cid;
        } else if (trimmed.startsWith(QLatin1String("Corked:"))) {
            curInput.corked = trimmed.mid(7).trimmed().compare(QStringLiteral("yes"), Qt::CaseInsensitive) == 0;
        } else if (trimmed.startsWith(QLatin1String("Mute:"))) {
            curInput.muted = trimmed.mid(5).trimmed().compare(QStringLiteral("yes"), Qt::CaseInsensitive) == 0;
        } else if (trimmed.startsWith(QLatin1String("Volume:"))) {
            curInput.hasVolume = true;
            auto it = pctRe.globalMatch(trimmed);
            while (it.hasNext()) {
                if (it.next().captured(1).toInt() > 0) {
                    curInput.anyNonZeroVol = true;
                    break;
                }
            }
        } else if (const auto pm = propRe.match(line); pm.hasMatch()) {
            const QString key = pm.captured(1);
            const QString val = pm.captured(2);
            if (key == QLatin1String("application.process.id")) {
                curInput.pid = val.toLongLong();
            } else if (key == QLatin1String("application.name")) {
                curInput.appName = val;
            } else if (key == QLatin1String("node.name")) {
                curInput.nodeName = val;
            } else if (key == QLatin1String("application.process.binary")) {
                curInput.binary = val;
            } else if (key == QLatin1String("application.id")) {
                curInput.appId = val;
            } else if (key == QLatin1String("media.role")) {
                curInput.role = val;
            } else if (key == QLatin1String("node.link-group")) {
                curInput.linkGroup = val;
            } else if (key == QLatin1String("target.object")) {
                curInput.targetObject = val;
            }
        }
    }
    flushSection();

    // The Client sections come after the sink inputs, so fill in missing PIDs at the end.
    for (Block &b : inputs) {
        if (b.pid <= 0) {
            b.pid = pidByClientId.value(b.clientId, 0);
        }
    }

    QSet<int> relevantSinkIds;
    for (auto it = sinksById.constBegin(); it != sinksById.constEnd(); ++it) {
        if (isHardwarePlaybackSink(it.value())) {
            relevantSinkIds.insert(it.key());
        }
    }
    if (!defaultSinkName.isEmpty() && sinkIdByName.contains(defaultSinkName)) {
        relevantSinkIds.insert(sinkIdByName.value(defaultSinkName));
    }
    for (const Block &b : inputs) {
        if (b.sinkId >= 0 && isOwnAudioStream(b.pid, b.appName, b.nodeName, b.binary, selfPid, excludedPids, isDescendantOfSelf)) {
            relevantSinkIds.insert(b.sinkId);
        }
    }
    for (const Block &b : inputs) {
        if (!isAudioProcessorStream(b.appName, b.nodeName, b.binary, b.appId, b.role, b.linkGroup)) {
            continue;
        }
        if (b.sinkId >= 0 && relevantSinkIds.contains(b.sinkId)) {
            const QString fam = dspFamilyForStream(b.appName, b.nodeName, b.binary, b.appId);
            for (auto it = sinksById.constBegin(); it != sinksById.constEnd(); ++it) {
                const SinkInfo &si = it.value();
                if ((!b.linkGroup.isEmpty() && si.linkGroup == b.linkGroup) ||
                    (b.pid > 0 && si.pid == b.pid) ||
                    (!fam.isEmpty() && dspFamilyForText(si.name) == fam)) {
                    relevantSinkIds.insert(si.id);
                }
            }
        }
    }

    for (const Block &b : inputs) {
        if (b.corked || b.muted) {
            continue;
        }
        if (b.hasVolume && !b.anyNonZeroVol) {
            continue;
        }
        if (isIgnoredMediaRole(b.role)) {
            continue;
        }
        if (isOwnAudioStream(b.pid, b.appName, b.nodeName, b.binary, selfPid, excludedPids, isDescendantOfSelf)) {
            continue;
        }
        if (isAudioProcessorStream(b.appName, b.nodeName, b.binary, b.appId, b.role, b.linkGroup)) {
            continue;
        }
        if (!sinksById.isEmpty() && b.sinkId >= 0) {
            if (!relevantSinkIds.contains(b.sinkId)) {
                continue;
            }
        } else if (!b.targetObject.isEmpty() && looksLikeVirtualMicTarget(b.targetObject)) {
            continue;
        }
        return true;
    }

    return false;
}

} // namespace wayloom
