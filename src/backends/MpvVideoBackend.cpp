#include "MpvVideoBackend.h"

#include <QFileInfo>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions>

namespace wayloom {

MpvGlWidget::MpvGlWidget(QWidget *parent)
    : QOpenGLWidget(parent) {
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);

    m_mpv = mpv_create();
    if (!m_mpv) {
        return;
    }

    mpv_set_option_string(m_mpv, "terminal", "no");
    mpv_set_option_string(m_mpv, "ytdl", "no");
    mpv_set_option_string(m_mpv, "load-scripts", "no");
    mpv_set_option_string(m_mpv, "msg-level", "all=warn");
    mpv_set_option_string(m_mpv, "vo", "libmpv");
    mpv_set_option_string(m_mpv, "hwdec", "auto-safe");
    mpv_set_option_string(m_mpv, "loop-file", "inf");
    mpv_set_option_string(m_mpv, "keep-open", "yes");
    mpv_set_option_string(m_mpv, "osc", "no");
    mpv_set_option_string(m_mpv, "osd-level", "0");
    mpv_set_option_string(m_mpv, "input-default-bindings", "no");
    mpv_set_option_string(m_mpv, "input-vo-keyboard", "no");
    mpv_set_option_string(m_mpv, "audio-display", "no");
    mpv_set_option_string(m_mpv, "panscan", "1.0");
    mpv_set_option_string(m_mpv, "mute", "yes");

    if (mpv_initialize(m_mpv) < 0) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

MpvGlWidget::~MpvGlWidget() {
    if (m_mpvGl) {
        makeCurrent();
        mpv_render_context_set_update_callback(m_mpvGl, nullptr, nullptr);
        mpv_render_context_free(m_mpvGl);
        m_mpvGl = nullptr;
        doneCurrent();
    }
    if (m_mpv) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

void MpvGlWidget::cleanupGl() {
    if (m_mpvGl) {
        makeCurrent();
        mpv_render_context_set_update_callback(m_mpvGl, nullptr, nullptr);
        mpv_render_context_free(m_mpvGl);
        m_mpvGl = nullptr;
        doneCurrent();
    }
    m_glInitialized = false;
}

void *MpvGlWidget::getProcAddress(void *ctx, const char *name) {
    Q_UNUSED(ctx);
    QOpenGLContext *glctx = QOpenGLContext::currentContext();
    if (!glctx) {
        return nullptr;
    }
    return reinterpret_cast<void *>(glctx->getProcAddress(QByteArray(name)));
}

void MpvGlWidget::onRenderUpdateCallback(void *ctx) {
    auto *self = static_cast<MpvGlWidget *>(ctx);
    QMetaObject::invokeMethod(self, "onMpvUpdate", Qt::QueuedConnection);
}

void MpvGlWidget::initializeGL() {
    if (!m_mpv || m_mpvGl) {
        return;
    }

    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &MpvGlWidget::cleanupGl,
            static_cast<Qt::ConnectionType>(Qt::DirectConnection | Qt::UniqueConnection));

    mpv_opengl_init_params glInitParams{getProcAddress, nullptr};
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInitParams},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };

    if (mpv_render_context_create(&m_mpvGl, m_mpv, params) < 0) {
        Q_EMIT mpvError(QStringLiteral("Failed to create libmpv OpenGL render context"));
        return;
    }

    mpv_render_context_set_update_callback(m_mpvGl, &MpvGlWidget::onRenderUpdateCallback, this);
    m_glInitialized = true;
    if (!m_fileLoaded) {
        applyPendingLoad();
    } else {
        update();
    }
}

void MpvGlWidget::paintGL() {
    if (!m_mpvGl) {
        QOpenGLFunctions *f = QOpenGLContext::currentContext()->functions();
        f->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        f->glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    const qreal dpr = devicePixelRatioF();
    const int pixelW = qMax(1, static_cast<int>(width() * dpr));
    const int pixelH = qMax(1, static_cast<int>(height() * dpr));

    mpv_opengl_fbo fbo{
        static_cast<int>(defaultFramebufferObject()),
        pixelW,
        pixelH,
        0
    };
    int flipY = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    mpv_render_context_render(m_mpvGl, params);
}

void MpvGlWidget::onMpvUpdate() {
    if (m_mpvGl && (mpv_render_context_update(m_mpvGl) & MPV_RENDER_UPDATE_FRAME)) {
        update();
    }
}

void MpvGlWidget::applyPendingLoad() {
    if (!m_mpv || !m_glInitialized || m_pendingFile.isEmpty()) {
        return;
    }
    const QByteArray utf8 = m_pendingFile.toUtf8();
    const char *cmd[] = {"loadfile", utf8.constData(), "replace", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
    m_fileLoaded = true;
    setScaleMode(m_scaleMode);
    setVolume(m_volume);
    setMuted(m_muted);
    setPaused(m_paused);
}

bool MpvGlWidget::loadFile(const QString &filePath) {
    if (!m_mpv || !QFileInfo::exists(filePath)) {
        Q_EMIT mpvError(QStringLiteral("Video file not found: ") + filePath);
        return false;
    }
    m_pendingFile = filePath;
    m_fileLoaded = false;
    if (m_glInitialized) {
        applyPendingLoad();
    }
    return true;
}

void MpvGlWidget::stopPlayback() {
    m_pendingFile.clear();
    m_fileLoaded = false;
    if (m_mpv) {
        const char *cmd[] = {"stop", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
    }
}

void MpvGlWidget::setPaused(bool paused) {
    m_paused = paused;
    if (m_mpv) {
        int flag = paused ? 1 : 0;
        mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
    }
}

void MpvGlWidget::setVolume(int volume) {
    m_volume = qBound(0, volume, 100);
    if (m_mpv) {
        double v = static_cast<double>(m_volume);
        mpv_set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &v);
    }
}

void MpvGlWidget::setMuted(bool muted) {
    m_muted = muted;
    if (m_mpv) {
        int flag = muted ? 1 : 0;
        mpv_set_property_async(m_mpv, 0, "mute", MPV_FORMAT_FLAG, &flag);
    }
}

void MpvGlWidget::setScaleMode(ScaleMode mode) {
    m_scaleMode = mode;
    if (!m_mpv) {
        return;
    }
    switch (mode) {
    case ScaleMode::Fill:
        mpv_set_option_string(m_mpv, "keepaspect", "yes");
        mpv_set_option_string(m_mpv, "panscan", "1.0");
        break;
    case ScaleMode::Fit:
        mpv_set_option_string(m_mpv, "keepaspect", "yes");
        mpv_set_option_string(m_mpv, "panscan", "0.0");
        break;
    case ScaleMode::Stretch:
        mpv_set_option_string(m_mpv, "keepaspect", "no");
        mpv_set_option_string(m_mpv, "panscan", "0.0");
        break;
    }
}

void MpvGlWidget::setFpsLimit(int fps) {
    Q_UNUSED(fps);
}

void MpvGlWidget::setPlaybackSpeed(double speed) {
    if (m_mpv) {
        double s = qBound(0.25, speed, 2.5);
        mpv_set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &s);
    }
}

void MpvGlWidget::setFlipHorizontal(bool flip) {
    m_flipHorizontal = flip;
    setUvCrop(m_uvCrop);
}

void MpvGlWidget::setUvCrop(const QRectF &crop) {
    m_uvCrop = (crop.isValid() && crop.width() > 0.01 && crop.height() > 0.01)
        ? crop
        : QRectF(0.0, 0.0, 1.0, 1.0);
    if (!m_mpv) {
        return;
    }
    QStringList filters;
    const bool hasSubCrop = (m_uvCrop.x() > 0.001 || m_uvCrop.y() > 0.001 ||
                             m_uvCrop.width() < 0.999 || m_uvCrop.height() < 0.999);
    if (hasSubCrop) {
        filters << QStringLiteral("crop=iw*%1:ih*%2:iw*%3:ih*%4")
                       .arg(m_uvCrop.width(), 0, 'f', 5)
                       .arg(m_uvCrop.height(), 0, 'f', 5)
                       .arg(m_uvCrop.left(), 0, 'f', 5)
                       .arg(m_uvCrop.top(), 0, 'f', 5);
    }
    if (m_flipHorizontal) {
        filters << QStringLiteral("hflip");
    }
    const QByteArray vf = filters.join(QLatin1Char(',')).toUtf8();
    mpv_set_option_string(m_mpv, "vf", vf.constData());
}

// --- MpvVideoBackend ---

MpvVideoBackend::MpvVideoBackend(QObject *parent)
    : WallpaperBackend(parent)
    , m_widget(new MpvGlWidget()) {
    connect(m_widget, &MpvGlWidget::mpvError, this, &WallpaperBackend::errorOccurred);
}

MpvVideoBackend::~MpvVideoBackend() {
    stop();
}

bool MpvVideoBackend::start(const WallpaperItem &item, const QSize &targetSize) {
    Q_UNUSED(targetSize);
    if (!m_widget->loadFile(item.filePath)) {
        return false;
    }
    Q_EMIT statusMessage(QStringLiteral("Playing native video: ") + item.title);
    return true;
}

void MpvVideoBackend::stop() {
    if (m_widget) {
        m_widget->stopPlayback();
    }
}

void MpvVideoBackend::setPaused(bool paused) {
    if (m_widget) {
        m_widget->setPaused(paused);
    }
}

void MpvVideoBackend::setVolume(int volume) {
    if (m_widget) {
        m_widget->setVolume(volume);
    }
}

void MpvVideoBackend::setMuted(bool muted) {
    if (m_widget) {
        m_widget->setMuted(muted);
    }
}

void MpvVideoBackend::setScaleMode(ScaleMode mode) {
    if (m_widget) {
        m_widget->setScaleMode(mode);
    }
}

void MpvVideoBackend::setFpsLimit(int fps) {
    if (m_widget) {
        m_widget->setFpsLimit(fps);
    }
}

void MpvVideoBackend::setPlaybackSpeed(double speed) {
    if (m_widget) {
        m_widget->setPlaybackSpeed(speed);
    }
}

void MpvVideoBackend::setFlipHorizontal(bool flip) {
    if (m_widget) {
        m_widget->setFlipHorizontal(flip);
    }
}

void MpvVideoBackend::setUvCrop(const QRectF &crop) {
    if (m_widget) {
        m_widget->setUvCrop(crop);
    }
}

} // namespace wayloom
