#include "LayerHostWindow.h"

#include <LayerShellQt/Window>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QPalette>
#include <QResizeEvent>
#include <QShowEvent>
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
    , m_layout(new QVBoxLayout(this))
    , m_recoveryTimer(new QTimer(this)) {
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);

    m_recoveryTimer->setSingleShot(true);
    connect(m_recoveryTimer, &QTimer::timeout, this, &LayerHostWindow::recoverLayerSurface);

    // Pure black background avoids white flashes during transitions
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setAutoFillBackground(true);
    setPalette(pal);

    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);

    const bool isWayland = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    if (isWayland) {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
    } else {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnBottomHint | Qt::Tool |
                       Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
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
    win->setFlag(Qt::WindowTransparentForInput, !m_interactive);

    const bool isWayland = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    if (isWayland) {
        auto *layerWindow = LayerShellQt::Window::get(win);
        if (layerWindow) {
            // On KDE Plasma (KWin), plasmashell's static desktop also occupies LayerBackground (layer 0),
            // so clicking/right-clicking the desktop raises plasmashell above LayerBackground and hides the
            // animated wallpaper. Using LayerBottom (layer 1) keeps Wayloom permanently above plasmashell's
            // static desktop while staying strictly below all normal windows (layer 2), panels (layer 3),
            // and right-click context menus — and WindowTransparentForInput passes desktop clicks through.
            const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
            const bool isKde = desktop.contains(QStringLiteral("KDE"), Qt::CaseInsensitive) ||
                               !qEnvironmentVariableIsEmpty("KDE_FULL_SESSION");
            layerWindow->setLayer(isKde ? LayerShellQt::Window::LayerBottom
                                        : LayerShellQt::Window::LayerBackground);
            LayerShellQt::Window::Anchors anchors;
            anchors.setFlag(LayerShellQt::Window::AnchorTop);
            anchors.setFlag(LayerShellQt::Window::AnchorBottom);
            anchors.setFlag(LayerShellQt::Window::AnchorLeft);
            anchors.setFlag(LayerShellQt::Window::AnchorRight);
            layerWindow->setAnchors(anchors);
            // -1 tells the compositor to span the entire output behind panels/docks
            layerWindow->setExclusiveZone(-1);
            layerWindow->setKeyboardInteractivity(
                m_interactive
                    ? LayerShellQt::Window::KeyboardInteractivityOnDemand
                    : LayerShellQt::Window::KeyboardInteractivityNone);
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
        applyInputPassThrough();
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
    m_allowClose = false;
    configureWaylandLayer();
    if (m_screen) {
        setGeometry(m_screen->geometry());
    }
    applyInputPassThrough();
    show();
}

void LayerHostWindow::allowCloseAndClose() {
    m_allowClose = true;
    if (m_recoveryTimer) {
        m_recoveryTimer->stop();
    }
    close();
}

void LayerHostWindow::setInteractive(bool interactive) {
    if (m_interactive == interactive) {
        return;
    }
    m_interactive = interactive;
    applyInputPassThrough();
}

void LayerHostWindow::closeEvent(QCloseEvent *event) {
    if (m_allowClose) {
        QWidget::closeEvent(event);
        return;
    }

    // If the associated physical screen was disconnected/removed, allow the close
    // so WallpaperManager::onScreenRemoved cleans up cleanly without fighting the compositor.
    if (!m_screen || !QGuiApplication::screens().contains(m_screen)) {
        QWidget::closeEvent(event);
        return;
    }

    // Desktop wallpaper host windows must never vanish when the user presses Alt+F4 on the
    // desktop (KWin/compositors treat focused layer-shell surfaces as closeable and send
    // zwlr_layer_surface_v1::closed, which LayerShellQt turns into QWindow::close()).
    event->ignore();
    scheduleLayerSurfaceRecovery();
}

void LayerHostWindow::scheduleLayerSurfaceRecovery() {
    if (m_allowClose || m_recovering) {
        return;
    }
    const bool isWayland = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    if (!isWayland) {
        if (!isVisible()) {
            presentOnBackground();
        }
        return;
    }

    if (!m_recoveryWindow.isValid() || m_recoveryWindow.elapsed() > 2000) {
        m_recoveryWindow.restart();
        m_recentRecoveries = 0;
    }
    ++m_recentRecoveries;
    const int delayMs = (m_recentRecoveries > 6) ? 350 : 0;
    if (!m_recoveryTimer->isActive()) {
        m_recoveryTimer->start(delayMs);
    }
}

void LayerHostWindow::recoverLayerSurface() {
    if (m_allowClose || m_recovering) {
        return;
    }
    if (!m_screen || !QGuiApplication::screens().contains(m_screen)) {
        return;
    }

    m_recovering = true;
    // Per zwlr_layer_surface_v1 protocol, once the compositor sends `closed`, the old layer
    // surface is permanently dead (KWin ignores future configure events on it; wlroots unmaps it).
    // Hiding and re-showing destroys the closed surface and creates a fresh zwlr_layer_surface_v1
    // with activateOnShow=false so the wallpaper stays visible without stealing keyboard focus.
    hide();
    m_configured = false;
    configureWaylandLayer();
    setGeometry(m_screen->geometry());
    applyInputPassThrough();
    show();
    if (m_content) {
        m_content->update();
    }
    m_recovering = false;
    Q_EMIT layerSurfaceRecovered();
}

void LayerHostWindow::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    applyInputPassThrough();
}

void LayerHostWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    applyInputPassThrough();
}

void LayerHostWindow::applyInputPassThrough() {
    const bool passThrough = !m_interactive;
    setAttribute(Qt::WA_TransparentForMouseEvents, passThrough);
    setMouseTracking(m_interactive);
    setFocusPolicy(m_interactive ? Qt::StrongFocus : Qt::NoFocus);

    if (m_content) {
        m_content->setAttribute(Qt::WA_TransparentForMouseEvents, passThrough);
        m_content->setMouseTracking(m_interactive);
        m_content->setFocusPolicy(m_interactive ? Qt::StrongFocus : Qt::NoFocus);
        if (m_interactive && !m_recovering) {
            m_content->setFocus();
        }
    }

    if (QWindow *win = windowHandle()) {
        win->setFlag(Qt::WindowTransparentForInput, passThrough);
        win->setFlag(Qt::WindowDoesNotAcceptFocus, passThrough);
        // Explicitly update the Wayland wl_surface input region mask on live toggles
        // so disabling Interactive Mode immediately restores desktop right-click on KWin 6.
        win->setMask(passThrough ? QRegion(0, 0, 0, 0) : QRegion());

        const bool isWayland = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
        if (isWayland) {
            if (auto *layerWindow = LayerShellQt::Window::get(win)) {
                layerWindow->setKeyboardInteractivity(
                    m_interactive
                        ? LayerShellQt::Window::KeyboardInteractivityOnDemand
                        : LayerShellQt::Window::KeyboardInteractivityNone);
            }
        }
        win->requestUpdate();
    }
    update();
}

} // namespace wayloom
