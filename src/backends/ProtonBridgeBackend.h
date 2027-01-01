#pragma once

#include "GamescopeInputBridge.h"
#include "PipeWireFrameCapturer.h"
#include "WallpaperBackend.h"
#include "X11FrameCapturer.h"
#include "core/ProtonFinder.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QProcess>
#include <QSet>
#include <QStringList>
#include <QTimer>

namespace wayloom {

class ProtonGlCanvas : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT

public:
    explicit ProtonGlCanvas(QWidget *parent = nullptr);
    ~ProtonGlCanvas() override;

    void submitFrame(const CapturedFrame &frame, bool clearOverlay = true);
    void setScaleMode(ScaleMode mode);
    void setFlipHorizontal(bool flip);
    void setUvCrop(const QRectF &crop);
    void setOverlayMessage(const QString &msg);

Q_SIGNALS:
    void pointerMoved(double nx, double ny);
    void mouseButtonChanged(uint32_t linuxButton, bool pressed);
    void wheelScrolled(int dx, int dy);
    void keyStateChanged(uint32_t evdevKey, bool pressed);

protected:
    void initializeGL() override;
    void paintGL() override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;

private Q_SLOTS:
    void cleanupGl();

private:
    QMutex m_mutex;
    CapturedFrame m_latestFrame;
    bool m_frameDirty = false;
    GLuint m_texId = 0;
    int m_texW = 0;
    int m_texH = 0;
    QOpenGLShaderProgram *m_shader = nullptr;
    ScaleMode m_scaleMode = ScaleMode::Fill;
    bool m_flipHorizontal = false;
    QRectF m_uvCrop{0.0, 0.0, 1.0, 1.0};
    QString m_overlayMsg;
};

class ProtonBridgeBackend : public WallpaperBackend {
    Q_OBJECT

public:
    ProtonBridgeBackend(const EnvironmentStatus &env,
                        const QString &screenName,
                        const QString &preferredProton,
                        const QString &preferredGpuPciId,
                        bool useHeadlessGamescope,
                        QObject *parent = nullptr);
    ~ProtonBridgeBackend() override;

    QString backendName() const override { return QStringLiteral("Proton Bridge (GPU PipeWire)"); }
    QWidget *widget() override { return m_canvas; }
    QString activeProtonName() const { return m_activeRuntime.name; }
    quint32 activePipeWireNodeId() const { return m_pipewireNodeId; }
    QString activeDisplay() const { return m_activeDisplay; }

    bool start(const WallpaperItem &item, const QSize &targetSize) override;
    void stop() override;
    void setPaused(bool paused) override;
    void setVolume(int volume) override;
    void setMuted(bool muted) override;
    void setScaleMode(ScaleMode mode) override;
    void setFpsLimit(int fps) override;
    void setQualityPreset(const QString &preset) override;
    void setPlaybackSpeed(double speed) override;
    void setFlipHorizontal(bool flip) override;
    void setInteractive(bool interactive) override;
    void setUvCrop(const QRectF &crop) override;
    void applyCustomProperties(const QJsonObject &props) override;
    QVector<qint64> ownedAudioPids() const override { return findWallpaperProcessPids(); }

    // For automated verification / external cursor forwarding
    void injectTestKey(uint32_t evdevKey, bool pressed) { m_inputBridge.sendKey(evdevKey, pressed); }
    void injectTestClickNormalized(double nx, double ny);
    bool isInputBridgeReady() const { return m_inputBridge.isReady(); }

    CapturedFrame latestFrameSnapshot() const;

    static QString logFilePath();
    static QString appLogFilePath();
    static QString isolatedCompatDataPath();
    static QString isolatedCompatDataPath(const ProtonRuntime &rt, const QString &screenSlug = {});
    static void cleanupIsolatedPrefix(const EnvironmentStatus &env,
                                      const QString &preferredProton = {},
                                      const QString &targetCompatDir = {});
    static bool sceneContainsVideoTexture(const QString &wallpaperDir);
    static QString prepareColorFixedMfMediaEngine(const ProtonRuntime &rt, const QString &compatDir);
    static QString prepareIsolatedRuntimeDir(const QString &steamWeExe,
                                             const QString &compatDir,
                                             QString *resolvedVersionOut = nullptr,
                                             bool *usedDistributionOut = nullptr);
    static bool syncIsolatedWeConfig(const QString &steamWeDir,
                                     const QString &runtimeDir,
                                     int fpsLimit,
                                     const QString &sceneQuality = QStringLiteral("high"));
    static quint32 findGamescopePipeWireNodeForPid(qint64 bridgePid);

Q_SIGNALS:
    void frameCaptured(int width, int height, double nonBlackPercent);
    void frameUpdated(const wayloom::CapturedFrame &frame, bool clearOverlay);

private Q_SLOTS:
    void onCaptureTick();
    void onDetectDisplayTick();
    void onProcessOutput();
    void onPipeWireFrame(const wayloom::CapturedFrame &frame);
    void onFrameWatchdog();
    void onCrashWatchTick();
    void onFreezeTimer();
    void onAudioGuardTick();
    void onFpsApplyTimer();
    void flushPendingProperties();

private:
    bool launchWithCurrentStrategy(bool appendLogFile = false, bool preserveCanvasFrame = false);
    void stopBridgeRuntimeOnly();
    QVector<qint64> findWallpaperProcessPids() const;
    void freezeWallpaperProcesses(bool freeze);
    void setBridgeAudioStreamsMuted(bool mute);
    QSet<QString> listCrashDumps(const QString &weDir) const;
    QString findNewCrashDump() const;
    ProtonRuntime selectProtonRuntime() const;
    quint32 queryGamescopePipeWireNode() const;
    void attachPipeWireNode(quint32 nodeId);
    void appendLog(const QString &text, bool parseStream = true);
    void handleCapturedFrame(const CapturedFrame &frame);
    void sendControlCommand(const QStringList &weArgs);
    void queueBatLines(const QStringList &lines);
    void schedulePropertiesFlush();
    static QJsonObject flattenPropertiesForCli(const QJsonObject &props);

    EnvironmentStatus m_env;
    QString m_screenName;
    QString m_preferredProton;
    QString m_preferredGpuPciId;
    bool m_useHeadlessGamescope = true;

    ProtonGlCanvas *m_canvas = nullptr;
    X11FrameCapturer m_x11Capturer;
    PipeWireFrameCapturer m_pwCapturer;
    GamescopeInputBridge m_inputBridge;
    QString m_gamescopeWaylandDisplay;
    CapturedFrame m_frameBuffer;
    mutable QMutex m_snapshotMutex;
    CapturedFrame m_lastSnapshot;

    QProcess *m_bridgeProcess = nullptr;
    QProcess *m_audioDumpProc = nullptr;
    QTimer *m_captureTimer = nullptr;
    QTimer *m_displayPollTimer = nullptr;
    QTimer *m_frameWatchdogTimer = nullptr;
    QTimer *m_crashWatchTimer = nullptr;
    QTimer *m_freezeTimer = nullptr;
    QTimer *m_audioGuardTimer = nullptr;
    QTimer *m_fpsApplyTimer = nullptr;
    QTimer *m_propsFlushTimer = nullptr;

    WallpaperItem m_currentItem;
    ProtonRuntime m_activeRuntime;
    QString m_activeWeDir;
    QString m_activeWeExe;
    QString m_activeCompatDir;
    QVector<qint64> m_frozenPids;
    bool m_audioMuteTarget = false;
    bool m_audioMutePending = false;
    int m_lastMutedLogState = -1;
    bool m_propsDeferredWhileFrozen = false;
    QSet<QString> m_mdmpSnapshot;
    QString m_forcedRuntimeScript;
    bool m_disableWineDmo = false;
    int m_fallbackStage = 0;

    QString m_displayHandshakeFile;
    QString m_cmdQueueFile;
    QString m_propsTempFile;
    QString m_activeDisplay;
    quint32 m_pipewireNodeId = 0;
    QString m_windowTitle;
    QString m_currentTargetFile;
    QString m_pendingLineBuf;
    QStringList m_recentLogLines;
    QJsonObject m_flatProps;
    QSize m_targetSize{1920, 1080};
    int m_fpsLimit = 60;
    int m_appliedFpsLimit = 0;
    QString m_qualityPreset = QStringLiteral("high");
    QString m_appliedQualityPreset;
    bool m_fpsDeferredWhilePaused = false;
    bool m_preserveCanvasOnRestart = false;
    int m_volume = 50;
    double m_playbackSpeed = 1.0;
    bool m_muted = false;
    bool m_paused = false;
    bool m_stopping = false;
    int m_pollAttempts = 0;
    int m_receivedFrames = 0;
    int m_visibleFrames = 0;
    bool m_seenWeExeInWsi = false;
    bool m_wallpaperSurfaceReady = false;
    bool m_deferredPauseScheduled = false;
    QElapsedTimer m_launchClock;
};

} // namespace wayloom
