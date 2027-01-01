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

namespace wayloom {

namespace {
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
} // namespace

AudioActivityMonitor::AudioActivityMonitor(QObject *parent)
    : QObject(parent)
    , m_pollTimer(new QTimer(this))
    , m_pwDumpPath(QStandardPaths::findExecutable(QStringLiteral("pw-dump")))
    , m_pactlPath(QStandardPaths::findExecutable(QStringLiteral("pactl"))) {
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
}

void AudioActivityMonitor::setExcludedPidsProvider(std::function<QSet<qint64>()> provider) {
    m_excludedPidsProvider = std::move(provider);
}

void AudioActivityMonitor::setEnabled(bool enabled) {
    if (m_enabled == enabled) {
        return;
    }
    m_enabled = enabled;
    m_silentStreak = 0;

    if (!m_enabled) {
        m_pollTimer->stop();
        if (m_probeProc) {
            QProcess *old = m_probeProc;
            m_probeProc = nullptr;
            old->disconnect(this);
            if (old->state() != QProcess::NotRunning) {
                connect(old, &QProcess::finished, old, &QObject::deleteLater);
                connect(old, &QProcess::errorOccurred, old, &QObject::deleteLater);
                old->kill();
            } else {
                old->deleteLater();
            }
        }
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
        const bool detected = usePwDump
                                  ? detectExternalAudioFromPwDump(raw, selfPid, excluded, descendantCheck)
                                  : detectExternalAudioFromPactl(QString::fromUtf8(raw), selfPid, excluded, descendantCheck);
        handleSampleResult(detected);
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError) {
        if (m_probeProc == proc) {
            m_probeProc = nullptr;
        }
        proc->deleteLater();
    });

    if (usePwDump) {
        // Full pw-dump includes Nodes, Links, and Metadata (default.audio.sink) so we can
        // ignore virtual-microphone / off-sink streams (e.g. pacat -> urdp_tablet_mic_in).
        proc->start(m_pwDumpPath, {});
    } else {
        proc->start(m_pactlPath, {QStringLiteral("list"), QStringLiteral("sink-inputs")});
    }
}

void AudioActivityMonitor::handleSampleResult(bool detectedNow) {
    if (!m_enabled) {
        return;
    }
    if (detectedNow) {
        m_silentStreak = 0;
        if (!m_otherAudioPlaying) {
            m_otherAudioPlaying = true;
            Q_EMIT otherAudioPlayingChanged(true);
        }
    } else if (m_otherAudioPlaying) {
        // Require 2 consecutive silent polls (~3s) before unmuting so track gaps
        // in music players (Spotify/YouTube) don't briefly leak wallpaper audio.
        ++m_silentStreak;
        if (m_silentStreak >= 2) {
            m_silentStreak = 0;
            m_otherAudioPlaying = false;
            Q_EMIT otherAudioPlayingChanged(false);
        }
    }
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
    if (jsonBytes.isEmpty()) {
        return false;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        return false;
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
        bool running = false;
        bool mutedOrSilent = false;
        bool ignoredRole = false;
        bool isOwn = false;
        QString targetObject;
    };

    QString defaultSinkName;
    QString configuredDefaultSinkName;
    QHash<int, QString> sinkNameById;
    QHash<QString, int> sinkIdByName;
    QHash<QString, int> sinkIdBySerial;
    QHash<int, QSet<int>> linkedInputNodes;
    QVector<StreamInfo> streams;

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
            const QString name = props.value(QStringLiteral("node.name")).toString().trimmed();
            if (nodeId > 0 && !name.isEmpty()) {
                sinkNameById.insert(nodeId, name);
                sinkIdByName.insert(name, nodeId);
                const QString serial = props.value(QStringLiteral("object.serial")).toVariant().toString().trimmed();
                if (!serial.isEmpty()) {
                    sinkIdBySerial.insert(serial, nodeId);
                }
            }
            continue;
        }

        if (!mediaClass.contains(QStringLiteral("Stream/Output/Audio"), Qt::CaseInsensitive)) {
            continue;
        }

        StreamInfo st;
        st.id = nodeId;
        st.running = (info.value(QStringLiteral("state")).toString() == QLatin1String("running"));
        st.ignoredRole = isIgnoredMediaRole(props.value(QStringLiteral("media.role")).toString());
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

        const qint64 pid = props.value(QStringLiteral("application.process.id")).toVariant().toLongLong();
        const QString appName = props.value(QStringLiteral("application.name")).toString();
        const QString nodeName = props.value(QStringLiteral("node.name")).toString();
        const QString binary = props.value(QStringLiteral("application.process.binary")).toString();
        st.isOwn = isOwnAudioStream(pid, appName, nodeName, binary, selfPid, excludedPids, isDescendantOfSelf);
        streams.append(std::move(st));
    }

    auto resolveSinkId = [&](const QString &target) -> int {
        if (target.isEmpty()) return 0;
        if (sinkIdByName.contains(target)) return sinkIdByName.value(target);
        if (sinkIdBySerial.contains(target)) return sinkIdBySerial.value(target);
        bool ok = false;
        const int asId = target.toInt(&ok);
        if (ok && sinkNameById.contains(asId)) return asId;
        return 0;
    };

    // Relevant sinks = system default playback sink + any sink currently receiving Wayloom's own audio.
    // Streams routed exclusively to unrelated sinks (e.g. virtual microphones like urdp_tablet_mic_in,
    // DroidCam/OBS mic null-sinks, or EasyEffects internal hardware output) will not falsely mute wallpapers.
    QSet<int> relevantSinkIds;
    const QString effectiveDefaultSink = !defaultSinkName.isEmpty() ? defaultSinkName : configuredDefaultSinkName;
    if (!effectiveDefaultSink.isEmpty()) {
        const int defId = sinkIdByName.value(effectiveDefaultSink, 0);
        if (defId > 0) {
            relevantSinkIds.insert(defId);
        }
    }
    for (const StreamInfo &st : streams) {
        if (!st.isOwn) continue;
        for (int inId : linkedInputNodes.value(st.id)) {
            if (sinkNameById.contains(inId)) {
                relevantSinkIds.insert(inId);
            }
        }
        const int tId = resolveSinkId(st.targetObject);
        if (tId > 0) {
            relevantSinkIds.insert(tId);
        }
    }

    for (const StreamInfo &st : streams) {
        if (st.isOwn || !st.running || st.mutedOrSilent || st.ignoredRole) {
            continue;
        }

        if (!relevantSinkIds.isEmpty()) {
            QSet<int> streamSinks;
            for (int inId : linkedInputNodes.value(st.id)) {
                if (sinkNameById.contains(inId)) {
                    streamSinks.insert(inId);
                }
            }
            if (!streamSinks.isEmpty()) {
                bool onRelevantSink = false;
                for (int sid : streamSinks) {
                    if (relevantSinkIds.contains(sid)) {
                        onRelevantSink = true;
                        break;
                    }
                }
                if (!onRelevantSink) {
                    continue;
                }
            } else if (!st.targetObject.isEmpty()) {
                const int targetSid = resolveSinkId(st.targetObject);
                if (targetSid > 0 && !relevantSinkIds.contains(targetSid)) {
                    continue;
                }
                if (targetSid == 0 && !effectiveDefaultSink.isEmpty() && st.targetObject != effectiveDefaultSink) {
                    continue;
                }
            }
        }

        return true;
    }

    return false;
}

bool AudioActivityMonitor::detectExternalAudioFromPactl(
    const QString &pactlText,
    qint64 selfPid,
    const QSet<qint64> &excludedPids,
    const std::function<bool(qint64)> &isDescendantOfSelf) {
    if (pactlText.isEmpty()) {
        return false;
    }

    static const QRegularExpression sinkInputRe(QStringLiteral(R"re(^Sink Input #(\d+))re"));
    static const QRegularExpression propRe(QStringLiteral(R"re(^\s*([a-zA-Z0-9._-]+)\s*=\s*"([^"]*)")re"));
    static const QRegularExpression pctRe(QStringLiteral(R"re((\d+)%)re"));

    struct Block {
        bool valid = false;
        int sinkId = -1;
        bool corked = false;
        bool muted = false;
        bool hasVolume = false;
        bool anyNonZeroVol = false;
        qint64 pid = 0;
        QString appName;
        QString nodeName;
        QString binary;
        QString role;
    };

    QVector<Block> blocks;
    Block cur;
    for (const QString &line : pactlText.split(QLatin1Char('\n'))) {
        if (sinkInputRe.match(line).hasMatch()) {
            if (cur.valid) {
                blocks.append(cur);
            }
            cur = Block{};
            cur.valid = true;
            continue;
        }
        if (!cur.valid) {
            continue;
        }
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1String("Sink:"))) {
            bool ok = false;
            const int sid = trimmed.mid(5).trimmed().toInt(&ok);
            if (ok) cur.sinkId = sid;
        } else if (trimmed.startsWith(QLatin1String("Corked:"))) {
            cur.corked = trimmed.mid(7).trimmed().compare(QStringLiteral("yes"), Qt::CaseInsensitive) == 0;
        } else if (trimmed.startsWith(QLatin1String("Mute:"))) {
            cur.muted = trimmed.mid(5).trimmed().compare(QStringLiteral("yes"), Qt::CaseInsensitive) == 0;
        } else if (trimmed.startsWith(QLatin1String("Volume:"))) {
            cur.hasVolume = true;
            auto it = pctRe.globalMatch(trimmed);
            while (it.hasNext()) {
                if (it.next().captured(1).toInt() > 0) {
                    cur.anyNonZeroVol = true;
                    break;
                }
            }
        } else {
            const auto pm = propRe.match(line);
            if (pm.hasMatch()) {
                const QString key = pm.captured(1);
                const QString val = pm.captured(2);
                if (key == QLatin1String("application.process.id")) {
                    cur.pid = val.toLongLong();
                } else if (key == QLatin1String("application.name")) {
                    cur.appName = val;
                } else if (key == QLatin1String("node.name")) {
                    cur.nodeName = val;
                } else if (key == QLatin1String("application.process.binary")) {
                    cur.binary = val;
                } else if (key == QLatin1String("media.role")) {
                    cur.role = val;
                }
            }
        }
    }
    if (cur.valid) {
        blocks.append(cur);
    }

    QSet<int> ownSinkIds;
    for (const Block &b : blocks) {
        if (b.sinkId >= 0 && isOwnAudioStream(b.pid, b.appName, b.nodeName, b.binary, selfPid, excludedPids, isDescendantOfSelf)) {
            ownSinkIds.insert(b.sinkId);
        }
    }

    for (const Block &b : blocks) {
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
        if (!ownSinkIds.isEmpty() && b.sinkId >= 0 && !ownSinkIds.contains(b.sinkId)) {
            continue;
        }
        return true;
    }

    return false;
}

} // namespace wayloom
