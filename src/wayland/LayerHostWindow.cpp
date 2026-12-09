#include "LayerHostWindow.h"

#include <LayerShellQt/Window>
#include <QGuiApplication>
#include <QPalette>
#include <QWindow>

namespace wayloom {

namespace {
template <typename LayerWin>
void applyOptionalLayerSize(LayerWin *lw, const QSize &size) {
    if constexpr (requires(LayerWin *w, const QSize &s) { w->setDesiredSize(s); }) {
        lw->setDesiredSize(size);
    }
}

template <typename LayerWin>
void applyOptionalLayerProps(LayerWin *lw, QScreen *screen) {
    if constexpr (requires(LayerWin *w) { w->setActivateOnShow(false); }) {
        lw->setActivateOnShow(false);
    }
    if (screen) {
        if constexpr (requires(LayerWin *w, QScreen *s) { w->setScreen(s); }) {
            lw->setScreen(screen);
        }
        applyOptionalLayerSize(lw, screen->size());
    }
}
} // namespace

LayerHostWindow::LayerHostWindow(QScreen *targetScreen, QWidget *parent)
    : QWidget(parent)
    , m_screen(targetScreen ? targetScreen : QGuiApplication::primaryScreen())
    , m_layout(new QVBoxLayout(this)) {
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFocusPolicy(Qt::NoFocus);

    // Pure black background avoids white flashes during transitions
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setAutoFillBackground(true);
    setPalette(pal);

    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);

    const bool isWayland = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    if (isWayland) {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    } else {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnBottomHint | Qt::Tool | Qt::WindowDoesNotAcceptFocus);
    }

    if (m_screen) {
        setGeometry(m_screen->geometry());
        connect(m_screen, &QScreen::geometryChanged, this, [this](const QRect &rect) {
            setGeometry(rect);
            if (windowHandle() && QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive)) {
                if (auto *lw = LayerShellQt::Window::get(windowHandle())) {
                    applyOptionalLayerSize(lw, rect.size());
                }
            }
        });
    }
}

void LayerHostWindow::configureWaylandLayer() {
    if (m_configured) {
        return;
    }

    // Force native QWindow creation before applying LayerShellQt properties
    winId();
    QWindow *win = windowHandle();
    if (!win) {
        return;
    }

    if (m_screen) {
        win->setScreen(m_screen);
    }

    const bool isWayland = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    if (isWayland) {
        auto *layerWindow = LayerShellQt::Window::get(win);
        if (layerWindow) {
            layerWindow->setLayer(LayerShellQt::Window::LayerBackground);
            LayerShellQt::Window::Anchors anchors;
            anchors.setFlag(LayerShellQt::Window::AnchorTop);
            anchors.setFlag(LayerShellQt::Window::AnchorBottom);
            anchors.setFlag(LayerShellQt::Window::AnchorLeft);
            anchors.setFlag(LayerShellQt::Window::AnchorRight);
            layerWindow->setAnchors(anchors);
            // -1 tells the compositor to span the entire output behind panels/docks
            layerWindow->setExclusiveZone(-1);
            layerWindow->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
            layerWindow->setScope(QStringLiteral("wayloom-background"));
            applyOptionalLayerProps(layerWindow, m_screen);
        }
    }

    m_configured = true;
}

void LayerHostWindow::setContentWidget(QWidget *content) {
    clearContentWidget();
    m_content = content;
    if (m_content) {
        m_content->setParent(this);
        m_layout->addWidget(m_content);
        m_content->show();
    }
}

void LayerHostWindow::clearContentWidget() {
    if (m_content) {
        m_layout->removeWidget(m_content);
        m_content->hide();
        m_content->deleteLater();
        m_content = nullptr;
    }
}

void LayerHostWindow::presentOnBackground() {
    configureWaylandLayer();
    if (m_screen) {
        setGeometry(m_screen->geometry());
    }
    show();
}

} // namespace wayloom
