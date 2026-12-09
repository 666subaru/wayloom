#include "X11FrameCapturer.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xcomposite.h>

#include <atomic>
#include <cstring>
#include <sys/ipc.h>
#include <sys/shm.h>

namespace wayloom {

namespace {
std::atomic<bool> g_x11ErrorFlag{false};

int wayloomX11ErrorHandler(Display *, XErrorEvent *) {
    g_x11ErrorFlag.store(true, std::memory_order_relaxed);
    return 0;
}
} // namespace

struct X11FrameCapturer::ShmState {
    XImage *image = nullptr;
    XShmSegmentInfo segInfo{};
    int width = 0;
    int height = 0;
    bool attached = false;
};

X11FrameCapturer::X11FrameCapturer()
    : m_shm(new ShmState()) {}

X11FrameCapturer::~X11FrameCapturer() {
    disconnect();
    delete m_shm;
}

bool X11FrameCapturer::connectToDisplay(const QString &displayName) {
    disconnect();
    XSetErrorHandler(&wayloomX11ErrorHandler);

    const QByteArray dispBytes = displayName.toUtf8();
    m_display = XOpenDisplay(dispBytes.isEmpty() ? nullptr : dispBytes.constData());
    if (!m_display) {
        return false;
    }

    int compEventBase = 0, compErrorBase = 0;
    m_hasComposite = XCompositeQueryExtension(m_display, &compEventBase, &compErrorBase) == True;
    m_hasShm = XShmQueryExtension(m_display) == True;
    return true;
}

void X11FrameCapturer::disconnect() {
    releaseShm();
    m_targetWindow = 0;
    if (m_display) {
        XCloseDisplay(m_display);
        m_display = nullptr;
    }
}

void X11FrameCapturer::resetTargetWindow() {
    releaseShm();
    m_targetWindow = 0;
}

QString X11FrameCapturer::readWindowTitle(Window win) {
    if (!m_display || !win) {
        return {};
    }

    // Try _NET_WM_NAME (UTF-8) first
    Atom netWmName = XInternAtom(m_display, "_NET_WM_NAME", False);
    Atom utf8Type = XInternAtom(m_display, "UTF8_STRING", False);
    Atom actualType = None;
    int actualFormat = 0;
    unsigned long nitems = 0;
    unsigned long bytesAfter = 0;
    unsigned char *prop = nullptr;

    g_x11ErrorFlag.store(false);
    if (XGetWindowProperty(m_display, win, netWmName, 0, 256, False, utf8Type,
                           &actualType, &actualFormat, &nitems, &bytesAfter, &prop) == Success && prop) {
        QString title = QString::fromUtf8(reinterpret_cast<const char *>(prop), static_cast<qsizetype>(nitems));
        XFree(prop);
        if (!title.isEmpty()) {
            return title;
        }
    }

    // Fallback to legacy WM_NAME
    char *wmName = nullptr;
    if (XFetchName(m_display, win, &wmName) && wmName) {
        QString title = QString::fromLocal8Bit(wmName);
        XFree(wmName);
        return title;
    }
    return {};
}

Window X11FrameCapturer::findWindowRecursive(Window node,
                                             const QString &titleHint,
                                             Window &largestWin,
                                             uint64_t &largestArea) {
    if (!m_display || !node) {
        return 0;
    }

    g_x11ErrorFlag.store(false);
    XWindowAttributes attrs{};
    if (XGetWindowAttributes(m_display, node, &attrs) && !g_x11ErrorFlag.load()) {
        if (attrs.map_state == IsViewable && attrs.c_class == InputOutput &&
            attrs.width >= 160 && attrs.height >= 120) {
            const QString title = readWindowTitle(node);
            if (!titleHint.isEmpty() && title.contains(titleHint, Qt::CaseInsensitive)) {
                return node;
            }
            const uint64_t area = static_cast<uint64_t>(attrs.width) * static_cast<uint64_t>(attrs.height);
            if (node != DefaultRootWindow(m_display) && area > largestArea) {
                largestArea = area;
                largestWin = node;
            }
        }
    }

    Window rootRet = 0;
    Window parentRet = 0;
    Window *children = nullptr;
    unsigned int numChildren = 0;
    g_x11ErrorFlag.store(false);
    if (XQueryTree(m_display, node, &rootRet, &parentRet, &children, &numChildren) && children) {
        Window found = 0;
        for (unsigned int i = 0; i < numChildren; ++i) {
            found = findWindowRecursive(children[i], titleHint, largestWin, largestArea);
            if (found != 0) {
                break;
            }
        }
        XFree(children);
        return found;
    }
    return 0;
}

bool X11FrameCapturer::acquireTargetWindow(const QString &titleHint, bool allowLargestFallback) {
    if (!m_display) {
        return false;
    }

    Window root = DefaultRootWindow(m_display);
    Window largestWin = 0;
    uint64_t largestArea = 0;
    Window matched = findWindowRecursive(root, titleHint, largestWin, largestArea);

    if (matched == 0 && allowLargestFallback) {
        matched = largestWin;
    }

    if (matched == 0) {
        return false;
    }

    m_targetWindow = matched;
    if (m_hasComposite) {
        g_x11ErrorFlag.store(false);
        XCompositeRedirectWindow(m_display, m_targetWindow, CompositeRedirectAutomatic);
        XSync(m_display, False);
    }
    return true;
}

void X11FrameCapturer::releaseShm() {
    if (!m_shm) {
        return;
    }
    if (m_shm->attached && m_display) {
        XShmDetach(m_display, &m_shm->segInfo);
        m_shm->attached = false;
    }
    if (m_shm->image) {
        XDestroyImage(m_shm->image);
        m_shm->image = nullptr;
    }
    if (m_shm->segInfo.shmaddr && m_shm->segInfo.shmaddr != reinterpret_cast<char *>(-1)) {
        shmdt(m_shm->segInfo.shmaddr);
        m_shm->segInfo.shmaddr = nullptr;
    }
    if (m_shm->segInfo.shmid >= 0) {
        shmctl(m_shm->segInfo.shmid, IPC_RMID, nullptr);
        m_shm->segInfo.shmid = -1;
    }
    m_shm->width = 0;
    m_shm->height = 0;
}

bool X11FrameCapturer::ensureShm(int width, int height) {
    if (!m_hasShm || !m_display) {
        return false;
    }
    if (m_shm->attached && m_shm->width == width && m_shm->height == height) {
        return true;
    }

    releaseShm();
    std::memset(&m_shm->segInfo, 0, sizeof(m_shm->segInfo));
    m_shm->segInfo.shmid = -1;

    int screen = DefaultScreen(m_display);
    Visual *visual = DefaultVisual(m_display, screen);
    int depth = DefaultDepth(m_display, screen);

    m_shm->image = XShmCreateImage(m_display, visual, static_cast<unsigned int>(depth),
                                   ZPixmap, nullptr, &m_shm->segInfo,
                                   static_cast<unsigned int>(width),
                                   static_cast<unsigned int>(height));
    if (!m_shm->image) {
        return false;
    }

    const size_t totalBytes = static_cast<size_t>(m_shm->image->bytes_per_line) *
                              static_cast<size_t>(m_shm->image->height);
    m_shm->segInfo.shmid = shmget(IPC_PRIVATE, totalBytes, IPC_CREAT | 0600);
    if (m_shm->segInfo.shmid < 0) {
        releaseShm();
        return false;
    }

    m_shm->segInfo.shmaddr = m_shm->image->data =
        static_cast<char *>(shmat(m_shm->segInfo.shmid, nullptr, 0));
    if (m_shm->segInfo.shmaddr == reinterpret_cast<char *>(-1)) {
        m_shm->segInfo.shmaddr = nullptr;
        releaseShm();
        return false;
    }

    m_shm->segInfo.readOnly = False;
    g_x11ErrorFlag.store(false);
    if (!XShmAttach(m_display, &m_shm->segInfo) || g_x11ErrorFlag.load()) {
        releaseShm();
        return false;
    }
    XSync(m_display, False);
    // Mark segment for automatic deletion once detached
    shmctl(m_shm->segInfo.shmid, IPC_RMID, nullptr);
    m_shm->segInfo.shmid = -1;

    m_shm->attached = true;
    m_shm->width = width;
    m_shm->height = height;
    return true;
}

bool X11FrameCapturer::captureFrame(CapturedFrame &outFrame) {
    if (!m_display || !m_targetWindow) {
        return false;
    }

    g_x11ErrorFlag.store(false);
    XWindowAttributes attrs{};
    if (!XGetWindowAttributes(m_display, m_targetWindow, &attrs) || g_x11ErrorFlag.load()) {
        resetTargetWindow();
        return false;
    }
    if (attrs.map_state != IsViewable || attrs.width <= 0 || attrs.height <= 0 ||
        attrs.width > 16384 || attrs.height > 16384) {
        return false;
    }

    const int w = attrs.width;
    const int h = attrs.height;
    const size_t rowBytes = static_cast<size_t>(w) * 4u;
    const size_t dstBytes = rowBytes * static_cast<size_t>(h);

    // Prefer MIT-SHM capture for minimal copy latency
    if (ensureShm(w, h)) {
        g_x11ErrorFlag.store(false);
        if (XShmGetImage(m_display, m_targetWindow, m_shm->image, 0, 0, AllPlanes) && !g_x11ErrorFlag.load()) {
            if (static_cast<size_t>(outFrame.bgraData.size()) != dstBytes) {
                outFrame.bgraData.resize(static_cast<qsizetype>(dstBytes));
            }
            const int stride = m_shm->image->bytes_per_line;
            if (m_shm->image->bits_per_pixel == 32 && stride >= static_cast<int>(rowBytes)) {
                const uint8_t *src = reinterpret_cast<const uint8_t *>(m_shm->image->data);
                uint8_t *dst = reinterpret_cast<uint8_t *>(outFrame.bgraData.data());
                for (int y = 0; y < h; ++y) {
                    std::memcpy(dst + static_cast<size_t>(y) * rowBytes,
                                src + static_cast<size_t>(y) * static_cast<size_t>(stride),
                                rowBytes);
                }
                outFrame.width = w;
                outFrame.height = h;
                return true;
            }
        }
    }

    // Fallback to standard XGetImage
    g_x11ErrorFlag.store(false);
    XImage *img = XGetImage(m_display, m_targetWindow, 0, 0,
                            static_cast<unsigned int>(w), static_cast<unsigned int>(h),
                            AllPlanes, ZPixmap);
    if (!img || g_x11ErrorFlag.load()) {
        if (img) XDestroyImage(img);
        return false;
    }

    if (static_cast<size_t>(outFrame.bgraData.size()) != dstBytes) {
        outFrame.bgraData.resize(static_cast<qsizetype>(dstBytes));
    }
    uint8_t *dst = reinterpret_cast<uint8_t *>(outFrame.bgraData.data());
    if (img->bits_per_pixel == 32 && img->bytes_per_line >= static_cast<int>(rowBytes)) {
        const uint8_t *src = reinterpret_cast<const uint8_t *>(img->data);
        for (int y = 0; y < h; ++y) {
            std::memcpy(dst + static_cast<size_t>(y) * rowBytes,
                        src + static_cast<size_t>(y) * static_cast<size_t>(img->bytes_per_line),
                        rowBytes);
        }
    } else {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                unsigned long px = XGetPixel(img, x, y);
                const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
                dst[idx + 0] = static_cast<uint8_t>(px & 0xFF);
                dst[idx + 1] = static_cast<uint8_t>((px >> 8) & 0xFF);
                dst[idx + 2] = static_cast<uint8_t>((px >> 16) & 0xFF);
                dst[idx + 3] = 255;
            }
        }
    }
    XDestroyImage(img);
    outFrame.width = w;
    outFrame.height = h;
    return true;
}

} // namespace wayloom
