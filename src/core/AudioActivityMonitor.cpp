#include "AudioActivityMonitor.h"

#include "HostEnv.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>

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
    m_pollTimer->setInterval(1000);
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
            m_probeProc->disconnect(this);
            if (m_probeProc->state() != QProcess::NotRunning) {
                m_probeProc->kill();
            }
            m_probeProc->deleteLater();
            m_probeProc = nullptr;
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
        proc->start(m_pwDumpPath, {QStringLiteral("Node")});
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
        // Require 2 consecutive silent polls (~2s) before unmuting so track gaps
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

    for (const QJsonValue &val : doc.array()) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        if (obj.value(QStringLiteral("type")).toString() != QLatin1String("PipeWire:Interface:Node")) {
            continue;
        }
        const QJsonObject info = obj.value(QStringLiteral("info")).toObject();
        if (info.value(QStringLiteral("state")).toString() != QLatin1String("running")) {
            continue;
        }

        const QJsonObject props = info.value(QStringLiteral("props")).toObject();
        const QString mediaClass = props.value(QStringLiteral("media.class")).toString();
        if (!mediaClass.contains(QStringLiteral("Stream/Output/Audio"), Qt::CaseInsensitive)) {
            continue;
        }
        if (isIgnoredMediaRole(props.value(QStringLiteral("media.role")).toString())) {
            continue;
        }

        // Skip muted or zero-volume streams
        bool mutedOrSilent = false;
        const QJsonArray paramProps = info.value(QStringLiteral("params")).toObject()
                                          .value(QStringLiteral("Props")).toArray();
        for (const QJsonValue &pv : paramProps) {
            if (!pv.isObject()) {
                continue;
            }
            const QJsonObject po = pv.toObject();
            if (po.value(QStringLiteral("mute")).toBool(false) ||
                po.value(QStringLiteral("softMute")).toBool(false)) {
                mutedOrSilent = true;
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
                    mutedOrSilent = true;
                    break;
                }
            } else if (po.contains(QStringLiteral("volume")) && po.value(QStringLiteral("volume")).toDouble(1.0) <= 0.0001) {
                mutedOrSilent = true;
                break;
            }
        }
        if (mutedOrSilent) {
            continue;
        }

        const qint64 pid = props.value(QStringLiteral("application.process.id")).toVariant().toLongLong();
        const QString appName = props.value(QStringLiteral("application.name")).toString();
        const QString nodeName = props.value(QStringLiteral("node.name")).toString();
        const QString binary = props.value(QStringLiteral("application.process.binary")).toString();
        if (isOwnAudioStream(pid, appName, nodeName, binary, selfPid, excludedPids, isDescendantOfSelf)) {
            continue;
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

    static const QRegularExpression sinkRe(QStringLiteral(R"re(^Sink Input #(\d+))re"));
    static const QRegularExpression propRe(QStringLiteral(R"re(^\s*([a-zA-Z0-9._-]+)\s*=\s*"([^"]*)")re"));
    static const QRegularExpression pctRe(QStringLiteral(R"re((\d+)%)re"));

    struct Block {
        bool valid = false;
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

    auto evalBlock = [&](const Block &b) -> bool {
        if (!b.valid || b.corked || b.muted) {
            return false;
        }
        if (b.hasVolume && !b.anyNonZeroVol) {
            return false;
        }
        if (isIgnoredMediaRole(b.role)) {
            return false;
        }
        if (isOwnAudioStream(b.pid, b.appName, b.nodeName, b.binary, selfPid, excludedPids, isDescendantOfSelf)) {
            return false;
        }
        return true;
    };

    Block cur;
    for (const QString &line : pactlText.split(QLatin1Char('\n'))) {
        if (sinkRe.match(line).hasMatch()) {
            if (evalBlock(cur)) {
                return true;
            }
            cur = Block{};
            cur.valid = true;
            continue;
        }
        if (!cur.valid) {
            continue;
        }
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1String("Corked:"))) {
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

    return evalBlock(cur);
}

} // namespace wayloom
