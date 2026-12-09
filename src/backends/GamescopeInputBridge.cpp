#include "GamescopeInputBridge.h"

#include <QFileInfo>
#include <QRegularExpression>

#ifdef WAYLOOM_HAS_LIBEI
#include <libei.h>
#endif

namespace wayloom {

GamescopeInputBridge::GamescopeInputBridge(QObject *parent)
    : QObject(parent) {}

GamescopeInputBridge::~GamescopeInputBridge() {
    disconnect();
}

bool GamescopeInputBridge::connectToGamescopeDisplay(const QString &waylandDisplayName,
                                                     const QSize &fallbackSize) {
    disconnect();

#ifndef WAYLOOM_HAS_LIBEI
    Q_UNUSED(waylandDisplayName);
    Q_UNUSED(fallbackSize);
    return false;
#else
    static const QRegularExpression validDispRe(QStringLiteral("^gamescope-[0-9]+$"));
    if (!validDispRe.match(waylandDisplayName).hasMatch()) {
        return false;
    }

    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtimeDir.isEmpty()) {
        return false;
    }
    const QString socketPath = runtimeDir + QLatin1Char('/') + waylandDisplayName + QStringLiteral("-ei");
    if (!QFileInfo::exists(socketPath)) {
        return false;
    }

    m_regionX = 0.0;
    m_regionY = 0.0;
    m_regionW = fallbackSize.width() > 0 ? static_cast<double>(fallbackSize.width()) : 1920.0;
    m_regionH = fallbackSize.height() > 0 ? static_cast<double>(fallbackSize.height()) : 1080.0;

    m_ei = ei_new_sender(nullptr);
    if (!m_ei) {
        return false;
    }
    ei_configure_name(m_ei, "wayloom");
    if (ei_setup_backend_socket(m_ei, socketPath.toUtf8().constData()) != 0) {
        ei_unref(m_ei);
        m_ei = nullptr;
        return false;
    }

    const int fd = ei_get_fd(m_ei);
    if (fd < 0) {
        disconnect();
        return false;
    }

    m_notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &GamescopeInputBridge::onSocketReadable);
    processEvents();
    Q_EMIT logMessage(QStringLiteral("libei input bridge connected to %1").arg(waylandDisplayName));
    return true;
#endif
}

void GamescopeInputBridge::disconnect() {
    const bool wasReady = isReady();
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
#ifdef WAYLOOM_HAS_LIBEI
    if (m_absPointerDev) {
        if (m_absPointerReady) ei_device_stop_emulating(m_absPointerDev);
        ei_device_unref(m_absPointerDev);
        m_absPointerDev = nullptr;
    }
    if (m_buttonDev) {
        if (m_buttonReady) ei_device_stop_emulating(m_buttonDev);
        ei_device_unref(m_buttonDev);
        m_buttonDev = nullptr;
    }
    if (m_scrollDev) {
        if (m_scrollReady) ei_device_stop_emulating(m_scrollDev);
        ei_device_unref(m_scrollDev);
        m_scrollDev = nullptr;
    }
    if (m_keyboardDev) {
        if (m_keyboardReady) ei_device_stop_emulating(m_keyboardDev);
        ei_device_unref(m_keyboardDev);
        m_keyboardDev = nullptr;
    }
    if (m_ei) {
        ei_unref(m_ei);
        m_ei = nullptr;
    }
#endif
    m_absPointerReady = false;
    m_buttonReady = false;
    m_scrollReady = false;
    m_keyboardReady = false;
    if (wasReady) {
        Q_EMIT readyChanged(false);
    }
}

bool GamescopeInputBridge::isReady() const {
    return m_absPointerReady || m_buttonReady || m_keyboardReady;
}

void GamescopeInputBridge::onSocketReadable() {
#ifdef WAYLOOM_HAS_LIBEI
    if (!m_ei) return;
    ei_dispatch(m_ei);
    processEvents();
#endif
}

void GamescopeInputBridge::processEvents() {
#ifdef WAYLOOM_HAS_LIBEI
    if (!m_ei) return;
    const bool wasReady = isReady();

    while (struct ei_event *ev = ei_get_event(m_ei)) {
        const enum ei_event_type type = ei_event_get_type(ev);
        switch (type) {
        case EI_EVENT_SEAT_ADDED: {
            struct ei_seat *seat = ei_event_get_seat(ev);
            if (seat) {
                ei_seat_bind_capabilities(
                    seat,
                    EI_DEVICE_CAP_POINTER_ABSOLUTE,
                    EI_DEVICE_CAP_KEYBOARD,
                    EI_DEVICE_CAP_BUTTON,
                    EI_DEVICE_CAP_SCROLL,
                    nullptr
                );
            }
            break;
        }
        case EI_EVENT_DEVICE_ADDED: {
            struct ei_device *dev = ei_event_get_device(ev);
            if (!dev) break;
            if (!m_absPointerDev && ei_device_has_capability(dev, EI_DEVICE_CAP_POINTER_ABSOLUTE)) {
                m_absPointerDev = ei_device_ref(dev);
                if (struct ei_region *reg = ei_device_get_region(dev, 0)) {
                    const uint32_t rw = ei_region_get_width(reg);
                    const uint32_t rh = ei_region_get_height(reg);
                    // Gamescope sets an unbounded INT32_MAX region and expects actual framebuffer pixels
                    if (rw > 0 && rh > 0 && rw <= 32768 && rh <= 32768) {
                        m_regionX = static_cast<double>(ei_region_get_x(reg));
                        m_regionY = static_cast<double>(ei_region_get_y(reg));
                        m_regionW = static_cast<double>(rw);
                        m_regionH = static_cast<double>(rh);
                    }
                }
            }
            if (!m_buttonDev && ei_device_has_capability(dev, EI_DEVICE_CAP_BUTTON)) {
                m_buttonDev = ei_device_ref(dev);
            }
            if (!m_scrollDev && ei_device_has_capability(dev, EI_DEVICE_CAP_SCROLL)) {
                m_scrollDev = ei_device_ref(dev);
            }
            if (!m_keyboardDev && ei_device_has_capability(dev, EI_DEVICE_CAP_KEYBOARD)) {
                m_keyboardDev = ei_device_ref(dev);
            }
            break;
        }
        case EI_EVENT_DEVICE_RESUMED: {
            struct ei_device *dev = ei_event_get_device(ev);
            if (!dev) break;
            bool started = false;
            auto ensureStarted = [&]() {
                if (!started) {
                    ei_device_start_emulating(dev, ++m_sequence);
                    started = true;
                }
            };
            if (dev == m_absPointerDev && !m_absPointerReady) {
                ensureStarted();
                m_absPointerReady = true;
            }
            if (dev == m_buttonDev && !m_buttonReady) {
                ensureStarted();
                m_buttonReady = true;
            }
            if (dev == m_scrollDev && !m_scrollReady) {
                ensureStarted();
                m_scrollReady = true;
            }
            if (dev == m_keyboardDev && !m_keyboardReady) {
                ensureStarted();
                m_keyboardReady = true;
            }
            break;
        }
        case EI_EVENT_DEVICE_PAUSED: {
            struct ei_device *dev = ei_event_get_device(ev);
            if (dev == m_absPointerDev) m_absPointerReady = false;
            if (dev == m_buttonDev) m_buttonReady = false;
            if (dev == m_scrollDev) m_scrollReady = false;
            if (dev == m_keyboardDev) m_keyboardReady = false;
            break;
        }
        case EI_EVENT_DEVICE_REMOVED: {
            struct ei_device *dev = ei_event_get_device(ev);
            if (dev == m_absPointerDev) { ei_device_unref(m_absPointerDev); m_absPointerDev = nullptr; m_absPointerReady = false; }
            if (dev == m_buttonDev) { ei_device_unref(m_buttonDev); m_buttonDev = nullptr; m_buttonReady = false; }
            if (dev == m_scrollDev) { ei_device_unref(m_scrollDev); m_scrollDev = nullptr; m_scrollReady = false; }
            if (dev == m_keyboardDev) { ei_device_unref(m_keyboardDev); m_keyboardDev = nullptr; m_keyboardReady = false; }
            break;
        }
        case EI_EVENT_DISCONNECT:
            ei_event_unref(ev);
            disconnect();
            return;
        default:
            break;
        }
        ei_event_unref(ev);
    }

    const bool nowReady = isReady();
    if (nowReady != wasReady) {
        if (nowReady) {
            Q_EMIT logMessage(QStringLiteral("libei devices ready (ptr=%1 btn=%2 kbd=%3 region=%4x%5)")
                                  .arg(m_absPointerReady ? 1 : 0)
                                  .arg(m_buttonReady ? 1 : 0)
                                  .arg(m_keyboardReady ? 1 : 0)
                                  .arg(static_cast<int>(m_regionW))
                                  .arg(static_cast<int>(m_regionH)));
        }
        Q_EMIT readyChanged(nowReady);
    }
#endif
}

void GamescopeInputBridge::sendPointerMoveNormalized(double nx, double ny) {
#ifdef WAYLOOM_HAS_LIBEI
    if (!m_ei || !m_absPointerDev || !m_absPointerReady) return;
    const double cx = qBound(0.0, nx, 1.0);
    const double cy = qBound(0.0, ny, 1.0);
    const double x = m_regionX + cx * m_regionW;
    const double y = m_regionY + cy * m_regionH;
    ei_device_pointer_motion_absolute(m_absPointerDev, x, y);
    ei_device_frame(m_absPointerDev, ei_now(m_ei));
#else
    Q_UNUSED(nx);
    Q_UNUSED(ny);
#endif
}

void GamescopeInputBridge::sendMouseButton(uint32_t linuxButtonCode, bool pressed) {
#ifdef WAYLOOM_HAS_LIBEI
    if (!m_ei || !m_buttonDev || !m_buttonReady || linuxButtonCode == 0) return;
    ei_device_button_button(m_buttonDev, linuxButtonCode, pressed);
    ei_device_frame(m_buttonDev, ei_now(m_ei));
#else
    Q_UNUSED(linuxButtonCode);
    Q_UNUSED(pressed);
#endif
}

void GamescopeInputBridge::sendScroll(int deltaX, int deltaY) {
#ifdef WAYLOOM_HAS_LIBEI
    if (!m_ei || !m_scrollDev || !m_scrollReady) return;
    if (deltaX == 0 && deltaY == 0) return;
    ei_device_scroll_discrete(m_scrollDev, deltaX, deltaY);
    ei_device_frame(m_scrollDev, ei_now(m_ei));
#else
    Q_UNUSED(deltaX);
    Q_UNUSED(deltaY);
#endif
}

void GamescopeInputBridge::sendKey(uint32_t evdevKeycode, bool pressed) {
#ifdef WAYLOOM_HAS_LIBEI
    if (!m_ei || !m_keyboardDev || !m_keyboardReady || evdevKeycode == 0) return;
    ei_device_keyboard_key(m_keyboardDev, evdevKeycode, pressed);
    ei_device_frame(m_keyboardDev, ei_now(m_ei));
#else
    Q_UNUSED(evdevKeycode);
    Q_UNUSED(pressed);
#endif
}

} // namespace wayloom
