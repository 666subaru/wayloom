#include "WebEngineBackend.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMutex>
#include <QUrl>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestInfo>
#include <QWebEngineUrlRequestInterceptor>

namespace wayloom {

// Sandboxes local Web wallpapers so they can only read files inside their own directory.
// External network egress (HTTP/HTTPS/WS/WSS/DNS/STUN/TURN-UDP/TURN-TCP, including from
// synchronous dynamic iframes) is blocked at the Chromium engine layer via dead-proxy +
// host-resolver-rules + disable_non_proxied_udp in main.cpp, with this interceptor and
// DocumentCreation hardening acting as defense-in-depth.
class WallpaperRequestInterceptor : public QWebEngineUrlRequestInterceptor {
public:
    explicit WallpaperRequestInterceptor(QObject *parent = nullptr)
        : QWebEngineUrlRequestInterceptor(parent) {}

    void setAllowedRootDir(const QString &dirPath) {
        QMutexLocker lock(&m_mutex);
        const QString canon = QFileInfo(dirPath).canonicalFilePath();
        m_allowedPrefix = canon.isEmpty() ? QString() : (canon + QLatin1Char('/'));
    }

    void interceptRequest(QWebEngineUrlRequestInfo &info) override {
        const QUrl url = info.requestUrl();
        const QString scheme = url.scheme().toLower();
        if (scheme == QLatin1String("about") || scheme == QLatin1String("data") || scheme == QLatin1String("blob")) {
            return;
        }
        if (scheme == QLatin1String("file")) {
            QMutexLocker lock(&m_mutex);
            if (m_allowedPrefix.isEmpty()) {
                info.block(true);
                return;
            }
            const QString reqPath = QFileInfo(url.toLocalFile()).canonicalFilePath();
            if (reqPath.isEmpty() || !reqPath.startsWith(m_allowedPrefix)) {
                info.block(true);
            }
            return;
        }
        // Block arbitrary external network calls from untrusted local file:// web wallpapers
        info.block(true);
    }

private:
    QMutex m_mutex;
    QString m_allowedPrefix;
};

WebEngineBackend::WebEngineBackend(QObject *parent)
    : WallpaperBackend(parent)
    , m_profile(new QWebEngineProfile(this)) // Off-the-record ephemeral profile
    , m_interceptor(new WallpaperRequestInterceptor(this))
    , m_view(new QWebEngineView()) {
    m_profile->setHttpCacheType(QWebEngineProfile::NoCache);
    m_profile->setPersistentCookiesPolicy(QWebEngineProfile::NoPersistentCookies);
    m_profile->setUrlRequestInterceptor(m_interceptor);
    auto *page = new QWebEnginePage(m_profile, m_view);
    m_view->setPage(page);
    m_view->setContextMenuPolicy(Qt::NoContextMenu);

    page->setBackgroundColor(Qt::black);
    page->setAudioMuted(true);

    auto *settings = m_view->settings();
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
    settings->setAttribute(QWebEngineSettings::PlaybackRequiresUserGesture, false);
    settings->setAttribute(QWebEngineSettings::WebGLEnabled, true);
    settings->setAttribute(QWebEngineSettings::Accelerated2dCanvasEnabled, true);
    settings->setAttribute(QWebEngineSettings::ShowScrollBars, false);
    settings->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, false);
    settings->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, false);
    settings->setAttribute(QWebEngineSettings::DnsPrefetchEnabled, false);
    settings->setAttribute(QWebEngineSettings::HyperlinkAuditingEnabled, false);
    settings->setAttribute(QWebEngineSettings::WebRTCPublicInterfacesOnly, true);

    installWallpaperEngineShim();

    connect(m_view, &QWebEngineView::loadFinished, this, [this](bool ok) {
        if (ok) {
            dispatchProperties();
            setUvCrop(m_uvCrop);
        } else {
            Q_EMIT errorOccurred(QStringLiteral("Failed to load web wallpaper page"));
        }
    });
}

WebEngineBackend::~WebEngineBackend() {
    stop();
}

void WebEngineBackend::installWallpaperEngineShim() {
    QWebEngineScript shim;
    shim.setName(QStringLiteral("wayloom_we_api_shim"));
    shim.setInjectionPoint(QWebEngineScript::DocumentCreation);
    shim.setWorldId(QWebEngineScript::MainWorld);
    shim.setRunsOnSubFrames(false);
    shim.setSourceCode(QStringLiteral(R"js(
        (function() {
            window.__wayloomAudioListeners = [];
            window.wallpaperRegisterAudioListener = function(callback) {
                if (typeof callback === 'function') {
                    window.__wayloomAudioListeners.push(callback);
                }
            };
            window.wallpaperRequestRandomFileForProperty = function(prop, callback) {
                if (typeof callback === 'function') callback(prop, '');
            };
            // Provide a gentle silent 128-band audio tick so audio-reactive web wallpapers stay alive
            setInterval(function() {
                if (window.__wayloomAudioListeners.length > 0) {
                    var silent = new Array(128).fill(0.0);
                    for (var i = 0; i < window.__wayloomAudioListeners.length; i++) {
                        try { window.__wayloomAudioListeners[i](silent); } catch (e) {}
                    }
                }
            }, 33);
        })();
    )js"));

    m_view->page()->scripts().insert(shim);

    // Disable WebRTC / WebTransport constructors in main frame and subframes as defense-in-depth
    // alongside Chromium's --force-webrtc-ip-handling-policy=disable_non_proxied_udp flag.
    QWebEngineScript netHardening;
    netHardening.setName(QStringLiteral("wayloom_net_hardening"));
    netHardening.setInjectionPoint(QWebEngineScript::DocumentCreation);
    netHardening.setWorldId(QWebEngineScript::MainWorld);
    netHardening.setRunsOnSubFrames(true);
    netHardening.setSourceCode(QStringLiteral(R"js(
        (function() {
            const blocked = function() {
                throw new DOMException('Disabled by Wayloom wallpaper sandbox', 'SecurityError');
            };
            for (const name of ['RTCPeerConnection', 'webkitRTCPeerConnection', 'mozRTCPeerConnection', 'WebTransport']) {
                try {
                    Object.defineProperty(window, name, {
                        value: blocked, writable: false, configurable: false
                    });
                } catch (e) {}
            }
        })();
    )js"));
    m_view->page()->scripts().insert(netHardening);
}

void WebEngineBackend::dispatchProperties() {
    if (!m_view || !m_view->page()) {
        return;
    }

    // Encode JSON via Base64 so untrusted property strings can never break out of JS syntax
    const QByteArray jsonUtf8 = QJsonDocument(m_properties).toJson(QJsonDocument::Compact);
    const QString b64 = QString::fromLatin1(jsonUtf8.toBase64());
    const QString script = QStringLiteral(R"js(
        (function() {
            if (window.wallpaperPropertyListener) {
                if (typeof window.wallpaperPropertyListener.applyGeneralProperties === 'function') {
                    try { window.wallpaperPropertyListener.applyGeneralProperties({ fps: %1 }); } catch (e) {}
                }
                if (typeof window.wallpaperPropertyListener.applyUserProperties === 'function') {
                    try {
                        var bin = atob('%2');
                        var bytes = new Uint8Array(bin.length);
                        for (var i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
                        var props = JSON.parse(new TextDecoder('utf-8').decode(bytes));
                        window.wallpaperPropertyListener.applyUserProperties(props);
                    } catch (e) {}
                }
            }
        })();
    )js").arg(m_fpsLimit).arg(b64);

    m_view->page()->runJavaScript(script);
}

bool WebEngineBackend::start(const WallpaperItem &item, const QSize &targetSize) {
    Q_UNUSED(targetSize);
    const QFileInfo fi(item.filePath);
    if (!fi.exists() || !fi.isFile()) {
        Q_EMIT errorOccurred(QStringLiteral("Web wallpaper entry file not found: ") + item.filePath);
        return false;
    }

    const QString rootDir = !item.dirPath.isEmpty() ? item.dirPath : fi.absolutePath();
    m_interceptor->setAllowedRootDir(rootDir);

    m_properties = item.properties;
    m_view->load(QUrl::fromLocalFile(fi.canonicalFilePath()));
    Q_EMIT statusMessage(QStringLiteral("Loading native web wallpaper: ") + item.title);
    return true;
}

void WebEngineBackend::stop() {
    if (m_view) {
        m_view->setUrl(QUrl(QStringLiteral("about:blank")));
    }
}

void WebEngineBackend::setPaused(bool paused) {
    if (!m_view || !m_view->page()) {
        return;
    }
    m_view->page()->setAudioMuted(paused ? true : m_muted);
    if (paused) {
        // Qt6 Chromium refuses to freeze a visible page; mark it hidden first
        m_view->page()->setVisible(false);
        m_view->page()->setLifecycleState(QWebEnginePage::LifecycleState::Frozen);
    } else {
        m_view->page()->setLifecycleState(QWebEnginePage::LifecycleState::Active);
        m_view->page()->setVisible(true);
    }
}

void WebEngineBackend::setVolume(int volume) {
    if (!m_view || !m_view->page()) {
        return;
    }
    const double normalized = qBound(0.0, volume / 100.0, 1.0);
    const QString js = QStringLiteral(
        "document.querySelectorAll('audio,video').forEach(el => { el.volume = %1; });"
    ).arg(normalized, 0, 'f', 2);
    m_view->page()->runJavaScript(js);
}

void WebEngineBackend::setMuted(bool muted) {
    m_muted = muted;
    if (m_view && m_view->page()) {
        m_view->page()->setAudioMuted(muted);
    }
}

void WebEngineBackend::setScaleMode(ScaleMode mode) {
    Q_UNUSED(mode);
}

void WebEngineBackend::setFpsLimit(int fps) {
    m_fpsLimit = qBound(10, fps, 144);
    dispatchProperties();
}

void WebEngineBackend::setFlipHorizontal(bool flip) {
    m_flipHorizontal = flip;
    setUvCrop(m_uvCrop);
}

void WebEngineBackend::setUvCrop(const QRectF &crop) {
    m_uvCrop = (crop.isValid() && crop.width() > 0.01 && crop.height() > 0.01)
        ? crop
        : QRectF(0.0, 0.0, 1.0, 1.0);
    if (!m_view || !m_view->page()) return;
    const bool hasSubCrop = (m_uvCrop.x() > 0.001 || m_uvCrop.y() > 0.001 ||
                             m_uvCrop.width() < 0.999 || m_uvCrop.height() < 0.999);
    QStringList xforms;
    if (hasSubCrop) {
        const double sx = 1.0 / m_uvCrop.width();
        const double sy = 1.0 / m_uvCrop.height();
        const double txPct = -m_uvCrop.left() * 100.0;
        const double tyPct = -m_uvCrop.top() * 100.0;
        xforms << QStringLiteral("scale(%1, %2) translate(%3%, %4%)")
                      .arg(sx, 0, 'f', 4).arg(sy, 0, 'f', 4)
                      .arg(txPct, 0, 'f', 3).arg(tyPct, 0, 'f', 3);
    }
    if (m_flipHorizontal) {
        xforms << QStringLiteral("scaleX(-1)");
    }
    const QString origin = hasSubCrop ? QStringLiteral("0 0") : QStringLiteral("50% 50%");
    const QString js = QStringLiteral(
        "document.documentElement.style.transformOrigin='%1';"
        "document.documentElement.style.transform='%2';"
    ).arg(origin, xforms.join(QLatin1Char(' ')));
    m_view->page()->runJavaScript(js);
}

void WebEngineBackend::applyCustomProperties(const QJsonObject &props) {
    for (auto it = props.begin(); it != props.end(); ++it) {
        m_properties.insert(it.key(), it.value());
    }
    dispatchProperties();
}

} // namespace wayloom
