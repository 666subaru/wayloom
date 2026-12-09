#include "PipeWireFrameCapturer.h"

#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gst/video/video.h>

#include <cstring>
#include <mutex>

namespace wayloom {

namespace {
std::once_flag g_gstInitOnce;
void ensureGstInit() {
    std::call_once(g_gstInitOnce, []() {
        gst_init(nullptr, nullptr);
    });
}
} // namespace

PipeWireFrameCapturer::PipeWireFrameCapturer(QObject *parent)
    : QObject(parent)
    , m_busTimer(new QTimer(this)) {
    ensureGstInit();
    connect(m_busTimer, &QTimer::timeout, this, &PipeWireFrameCapturer::pollBusMessages);
}

PipeWireFrameCapturer::~PipeWireFrameCapturer() {
    stop();
}

int PipeWireFrameCapturer::onNewSampleCallback(void *appsink, void *userData) {
    auto *self = static_cast<PipeWireFrameCapturer *>(userData);
    GstSample *sample = gst_app_sink_pull_sample(GST_APP_SINK(appsink));
    if (sample) {
        self->handleSample(sample);
        gst_sample_unref(sample);
    }
    return GST_FLOW_OK;
}

void PipeWireFrameCapturer::handleSample(void *samplePtr) {
    auto *sample = static_cast<GstSample *>(samplePtr);
    GstCaps *caps = gst_sample_get_caps(sample);
    GstBuffer *buffer = gst_sample_get_buffer(sample);
    if (!caps || !buffer) {
        return;
    }

    GstVideoInfo vinfo;
    if (!gst_video_info_from_caps(&vinfo, caps)) {
        if (!m_loggedMapFailure.exchange(true)) {
            Q_EMIT logMessage(QStringLiteral("GStreamer failed to parse video caps from PipeWire sample."));
        }
        return;
    }

    GstMapInfo map;
    if (!gst_buffer_map(buffer, &map, GST_MAP_READ)) {
        if (!m_loggedMapFailure.exchange(true)) {
            Q_EMIT logMessage(QStringLiteral("GStreamer failed to map PipeWire video buffer for CPU read."));
        }
        return;
    }

    const int w = GST_VIDEO_INFO_WIDTH(&vinfo);
    const int h = GST_VIDEO_INFO_HEIGHT(&vinfo);
    const int stride = GST_VIDEO_INFO_PLANE_STRIDE(&vinfo, 0);
    const size_t rowBytes = (w > 0 && w <= 16384) ? static_cast<size_t>(w) * 4u : 0u;

    if (w > 0 && h > 0 && w <= 16384 && h <= 16384 &&
        stride >= static_cast<int>(rowBytes) &&
        map.size >= static_cast<gsize>(stride) * static_cast<gsize>(h)) {
        if (!m_loggedFirstSample.exchange(true)) {
            Q_EMIT logMessage(QStringLiteral("GStreamer PipeWire first sample mapped: %1x%2 (stride=%3, bytes=%4)")
                                  .arg(w).arg(h).arg(stride).arg(static_cast<qulonglong>(map.size)));
        }
        CapturedFrame frame;
        frame.width = w;
        frame.height = h;
        frame.bgraData.resize(static_cast<qsizetype>(rowBytes * static_cast<size_t>(h)));
        uint8_t *dst = reinterpret_cast<uint8_t *>(frame.bgraData.data());
        for (int y = 0; y < h; ++y) {
            std::memcpy(dst + static_cast<size_t>(y) * rowBytes,
                        map.data + static_cast<size_t>(y) * static_cast<size_t>(stride),
                        rowBytes);
        }
        gst_buffer_unmap(buffer, &map);
        Q_EMIT frameReady(frame);
        return;
    }

    if (!m_loggedMapFailure.exchange(true)) {
        Q_EMIT logMessage(QStringLiteral("PipeWire buffer size mismatch: %1x%2 stride=%3 map.size=%4")
                              .arg(w).arg(h).arg(stride).arg(static_cast<qulonglong>(map.size)));
    }
    gst_buffer_unmap(buffer, &map);
}

bool PipeWireFrameCapturer::startNode(quint32 pipewireNodeId) {
    stop();
    m_loggedMapFailure.store(false);
    m_loggedFirstSample.store(false);

    // IMPORTANT: Do NOT set keepalive-time on pipewiresrc! In PipeWire 1.6.x,
    // keepalive-time > 0 busy-spins at 100% CPU while waiting for the first frame.
    const QString desc = QStringLiteral(
        "pipewiresrc path=%1 client-name=wayloom-capture do-timestamp=true ! "
        "videoconvert ! video/x-raw,format=BGRx ! "
        "appsink name=sink emit-signals=true max-buffers=1 drop=true sync=false"
    ).arg(pipewireNodeId);

    GError *err = nullptr;
    m_pipeline = gst_parse_launch(desc.toUtf8().constData(), &err);
    if (err || !m_pipeline) {
        const QString msg = err ? QString::fromUtf8(err->message) : QStringLiteral("Failed to build GStreamer pipeline");
        if (err) g_error_free(err);
        stop();
        Q_EMIT errorOccurred(msg);
        return false;
    }

    m_appsink = gst_bin_get_by_name(GST_BIN(m_pipeline), "sink");
    if (!m_appsink) {
        stop();
        Q_EMIT errorOccurred(QStringLiteral("Missing appsink element"));
        return false;
    }

    m_bus = gst_element_get_bus(m_pipeline);
    g_signal_connect(m_appsink, "new-sample", G_CALLBACK(&PipeWireFrameCapturer::onNewSampleCallback), this);

    if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        stop();
        Q_EMIT errorOccurred(QStringLiteral("Failed to start PipeWire capture pipeline"));
        return false;
    }

    m_busTimer->start(250);
    return true;
}

void PipeWireFrameCapturer::pollBusMessages() {
    if (!m_bus) {
        return;
    }
    while (GstMessage *msg = gst_bus_pop(m_bus)) {
        switch (GST_MESSAGE_TYPE(msg)) {
        case GST_MESSAGE_ERROR: {
            GError *err = nullptr;
            gchar *dbg = nullptr;
            gst_message_parse_error(msg, &err, &dbg);
            const QString text = QStringLiteral("GStreamer error: %1 (%2)")
                .arg(err ? QString::fromUtf8(err->message) : QStringLiteral("unknown"),
                     dbg ? QString::fromUtf8(dbg) : QStringLiteral("no debug"));
            if (err) g_error_free(err);
            if (dbg) g_free(dbg);
            Q_EMIT errorOccurred(text);
            break;
        }
        case GST_MESSAGE_WARNING: {
            GError *err = nullptr;
            gchar *dbg = nullptr;
            gst_message_parse_warning(msg, &err, &dbg);
            const QString text = QStringLiteral("GStreamer warning: %1 (%2)")
                .arg(err ? QString::fromUtf8(err->message) : QStringLiteral("unknown"),
                     dbg ? QString::fromUtf8(dbg) : QStringLiteral(""));
            if (err) g_error_free(err);
            if (dbg) g_free(dbg);
            Q_EMIT logMessage(text);
            break;
        }
        case GST_MESSAGE_EOS:
            Q_EMIT logMessage(QStringLiteral("PipeWire capture stream reached EOS."));
            break;
        default:
            break;
        }
        gst_message_unref(msg);
    }
}

void PipeWireFrameCapturer::stop() {
    m_busTimer->stop();
    if (m_pipeline) {
        gst_element_set_state(m_pipeline, GST_STATE_NULL);
        if (m_bus) {
            gst_object_unref(m_bus);
            m_bus = nullptr;
        }
        if (m_appsink) {
            gst_object_unref(m_appsink);
            m_appsink = nullptr;
        }
        gst_object_unref(m_pipeline);
        m_pipeline = nullptr;
    }
}

} // namespace wayloom
