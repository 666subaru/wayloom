#pragma once

#include "X11FrameCapturer.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <atomic>

struct _GstElement;
typedef struct _GstElement GstElement;
struct _GstBus;
typedef struct _GstBus GstBus;

namespace wayloom {

class PipeWireFrameCapturer : public QObject {
    Q_OBJECT

public:
    explicit PipeWireFrameCapturer(QObject *parent = nullptr);
    ~PipeWireFrameCapturer() override;

    bool startNode(quint32 pipewireNodeId);
    void stop();
    bool isRunning() const { return m_pipeline != nullptr; }

Q_SIGNALS:
    void frameReady(const wayloom::CapturedFrame &frame);
    void errorOccurred(const QString &msg);
    void logMessage(const QString &msg);

private Q_SLOTS:
    void pollBusMessages();

private:
    static int onNewSampleCallback(void *appsink, void *userData);
    void handleSample(void *samplePtr);

    GstElement *m_pipeline = nullptr;
    GstElement *m_appsink = nullptr;
    GstBus *m_bus = nullptr;
    QTimer *m_busTimer = nullptr;
    std::atomic<bool> m_loggedMapFailure{false};
    std::atomic<bool> m_loggedFirstSample{false};
};

} // namespace wayloom
