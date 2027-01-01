#include "NativeSceneBackend.h"
#include "core/HostEnv.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <csignal>

namespace wayloom {

NativeSceneBackend::NativeSceneBackend(const QString &binaryPath, const QString &screenName, QObject *parent)
    : WallpaperBackend(parent)
    , m_binaryPath(binaryPath)
    , m_screenName(screenName)
    , m_fpsApplyTimer(new QTimer(this)) {
    m_fpsApplyTimer->setSingleShot(true);
    m_fpsApplyTimer->setInterval(400);
    connect(m_fpsApplyTimer, &QTimer::timeout, this, [this]() {
        if (!m_paused && m_process && m_currentItem.isValid() && m_fpsLimit != m_appliedFpsLimit) {
            relaunch();
        }
    });
}

NativeSceneBackend::~NativeSceneBackend() {
    stop();
}

bool NativeSceneBackend::start(const WallpaperItem &item, const QSize &targetSize) {
    Q_UNUSED(targetSize);
    if (m_binaryPath.isEmpty() || !QFileInfo::exists(m_binaryPath)) {
        Q_EMIT errorOccurred(QStringLiteral("linux-wallpaperengine binary not found on PATH."));
        return false;
    }

    m_currentItem = item;
    relaunch();
    return m_process != nullptr && m_process->state() != QProcess::NotRunning;
}

void NativeSceneBackend::relaunch() {
    m_fpsDeferredWhilePaused = false;
    stop();
    if (!m_currentItem.isValid()) {
        return;
    }

    m_process = new QProcess(this);
    m_process->setProcessEnvironment(cleanHostEnvironment());
    m_process->setProcessChannelMode(QProcess::MergedChannels);

    m_appliedFpsLimit = m_fpsLimit;
    QStringList args;
    args << QStringLiteral("--screen-root") << m_screenName
         << QStringLiteral("--fps") << QString::number(m_fpsLimit);

    m_launchedSilent = m_muted || m_volume <= 0;
    if (m_launchedSilent) {
        args << QStringLiteral("--silent");
    } else {
        args << QStringLiteral("--volume") << QString::number(m_volume);
    }

    switch (m_scaleMode) {
    case ScaleMode::Fill: args << QStringLiteral("--scaling") << QStringLiteral("fill"); break;
    case ScaleMode::Fit: args << QStringLiteral("--scaling") << QStringLiteral("fit"); break;
    case ScaleMode::Stretch: args << QStringLiteral("--scaling") << QStringLiteral("stretch"); break;
    }

    args << m_currentItem.dirPath;

    m_process->start(m_binaryPath, args);
    if (!m_process->waitForStarted(3000)) {
        Q_EMIT errorOccurred(QStringLiteral("Failed to launch linux-wallpaperengine: ") + m_process->errorString());
        return;
    }
    if (m_paused && m_process->processId() > 0) {
        ::kill(static_cast<pid_t>(m_process->processId()), SIGSTOP);
    }
    Q_EMIT statusMessage(QStringLiteral("Running native scene via linux-wallpaperengine: ") + m_currentItem.title);
}

void NativeSceneBackend::stop() {
    if (m_fpsApplyTimer) {
        m_fpsApplyTimer->stop();
    }
    if (m_process) {
        if (m_process->state() != QProcess::NotRunning) {
            if (m_process->processId() > 0) {
                ::kill(static_cast<pid_t>(m_process->processId()), SIGCONT);
            }
            m_process->terminate();
            if (!m_process->waitForFinished(1500)) {
                m_process->kill();
                m_process->waitForFinished(1000);
            }
        }
        m_process->deleteLater();
        m_process = nullptr;
    }
}

void NativeSceneBackend::setPaused(bool paused) {
    if (m_paused == paused) {
        return;
    }
    m_paused = paused;
    if (paused) {
        if (m_fpsApplyTimer && m_fpsApplyTimer->isActive()) {
            m_fpsApplyTimer->stop();
            if (m_fpsLimit != m_appliedFpsLimit) {
                m_fpsDeferredWhilePaused = true;
            }
        }
        if (m_process && m_process->processId() > 0) {
            ::kill(static_cast<pid_t>(m_process->processId()), SIGSTOP);
        }
        return;
    }

    if (m_process && m_currentItem.isValid() && m_fpsLimit != m_appliedFpsLimit) {
        m_fpsDeferredWhilePaused = false;
        relaunch();
        return;
    }
    m_fpsDeferredWhilePaused = false;
    if (m_process && m_process->processId() > 0) {
        ::kill(static_cast<pid_t>(m_process->processId()), SIGCONT);
    }
}

void NativeSceneBackend::setVolume(int volume) {
    m_volume = qBound(0, volume, 100);
}

void NativeSceneBackend::setMuted(bool muted) {
    if (m_muted == muted) {
        return;
    }
    m_muted = muted;
    // A process started with --silent has no audio stream to unmute, so restart it with sound
    if (!muted && m_launchedSilent && m_volume > 0 && m_process &&
        m_process->state() != QProcess::NotRunning) {
        relaunch();
        return;
    }
    applyProcessAudioMute(muted);
}

QVector<qint64> NativeSceneBackend::ownedAudioPids() const {
    if (m_process && m_process->state() != QProcess::NotRunning && m_process->processId() > 0) {
        return {m_process->processId()};
    }
    return {};
}

void NativeSceneBackend::applyProcessAudioMute(bool mute) {
    if (!m_process || m_process->state() == QProcess::NotRunning || m_process->processId() <= 0) {
        return;
    }
    const QString pidStr = QString::number(m_process->processId());
    const QString pwDump = QStandardPaths::findExecutable(QStringLiteral("pw-dump"));
    const QString wpctl = QStandardPaths::findExecutable(QStringLiteral("wpctl"));
    if (pwDump.isEmpty() || wpctl.isEmpty()) {
        return;
    }
    auto *proc = new QProcess(this);
    proc->setProcessEnvironment(cleanHostEnvironment());
    connect(proc, &QProcess::finished, this, [proc, wpctl, pidStr, mute](int exitCode, QProcess::ExitStatus) {
        const QByteArray raw = proc->readAllStandardOutput();
        proc->deleteLater();
        if (exitCode != 0 || raw.isEmpty()) {
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (!doc.isArray()) {
            return;
        }
        for (const QJsonValue &val : doc.array()) {
            const QJsonObject obj = val.toObject();
            if (obj.value(QStringLiteral("type")).toString() != QLatin1String("PipeWire:Interface:Node")) {
                continue;
            }
            const QJsonObject props = obj.value(QStringLiteral("info")).toObject()
                                          .value(QStringLiteral("props")).toObject();
            if (!props.value(QStringLiteral("media.class")).toString().contains(QStringLiteral("Stream/Output/Audio"), Qt::CaseInsensitive)) {
                continue;
            }
            if (props.value(QStringLiteral("application.process.id")).toVariant().toString() != pidStr) {
                continue;
            }
            const int nodeId = obj.value(QStringLiteral("id")).toInt(0);
            if (nodeId > 0) {
                QProcess wp;
                wp.setProgram(wpctl);
                wp.setArguments({QStringLiteral("set-mute"), QString::number(nodeId),
                                 mute ? QStringLiteral("1") : QStringLiteral("0")});
                wp.setProcessEnvironment(cleanHostEnvironment());
                wp.startDetached();
            }
        }
    });
    proc->start(pwDump, {QStringLiteral("Node")});
}

void NativeSceneBackend::setScaleMode(ScaleMode mode) {
    m_scaleMode = mode;
}

void NativeSceneBackend::setFpsLimit(int fps) {
    const int clamped = qBound(10, fps, 240);
    if (m_fpsLimit == clamped) {
        return;
    }
    m_fpsLimit = clamped;
    if (m_process && m_currentItem.isValid()) {
        if (m_paused) {
            if (m_fpsApplyTimer) {
                m_fpsApplyTimer->stop();
            }
            m_fpsDeferredWhilePaused = (m_fpsLimit != m_appliedFpsLimit);
            return;
        }
        if (m_fpsLimit != m_appliedFpsLimit) {
            m_fpsApplyTimer->start();
        } else {
            m_fpsApplyTimer->stop();
        }
    }
}

} // namespace wayloom
