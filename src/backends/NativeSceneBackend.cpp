#include "NativeSceneBackend.h"
#include "core/HostEnv.h"

#include <QFileInfo>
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
        if (m_process && m_currentItem.isValid() && m_fpsLimit != m_appliedFpsLimit) {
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

    if (m_muted || m_volume <= 0) {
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
    Q_EMIT statusMessage(QStringLiteral("Running native scene via linux-wallpaperengine: ") + m_currentItem.title);
}

void NativeSceneBackend::stop() {
    if (m_fpsApplyTimer) {
        m_fpsApplyTimer->stop();
    }
    if (m_process) {
        if (m_process->state() != QProcess::NotRunning) {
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
    if (m_process && m_process->processId() > 0) {
        ::kill(static_cast<pid_t>(m_process->processId()), paused ? SIGSTOP : SIGCONT);
    }
}

void NativeSceneBackend::setVolume(int volume) {
    m_volume = qBound(0, volume, 100);
}

void NativeSceneBackend::setMuted(bool muted) {
    m_muted = muted;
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
        if (m_fpsLimit != m_appliedFpsLimit) {
            m_fpsApplyTimer->start();
        } else {
            m_fpsApplyTimer->stop();
        }
    }
}

} // namespace wayloom
