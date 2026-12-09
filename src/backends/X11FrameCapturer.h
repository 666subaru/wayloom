#pragma once

#include <QByteArray>
#include <QMetaType>
#include <QSize>
#include <QString>
#include <cstdint>

struct _XDisplay;
typedef struct _XDisplay Display;
typedef unsigned long Window;

namespace wayloom {

struct CapturedFrame {
    int width = 0;
    int height = 0;
    QByteArray bgraData;
    bool valid() const { return width > 0 && height > 0 && bgraData.size() >= width * height * 4; }
};

class X11FrameCapturer {
public:
    X11FrameCapturer();
    ~X11FrameCapturer();

    bool connectToDisplay(const QString &displayName);
    void disconnect();
    bool isConnected() const { return m_display != nullptr; }

    // Finds window matching titleHint (or largest viewable window in headless gamescope mode)
    bool acquireTargetWindow(const QString &titleHint, bool allowLargestFallback);
    bool hasTargetWindow() const { return m_targetWindow != 0; }
    void resetTargetWindow();

    bool captureFrame(CapturedFrame &outFrame);

private:
    struct ShmState;

    Window findWindowRecursive(Window root, const QString &titleHint, Window &largestWin, uint64_t &largestArea);
    QString readWindowTitle(Window win);
    void releaseShm();
    bool ensureShm(int width, int height);

    Display *m_display = nullptr;
    Window m_targetWindow = 0;
    bool m_hasComposite = false;
    bool m_hasShm = false;
    ShmState *m_shm = nullptr;
};

} // namespace wayloom

Q_DECLARE_METATYPE(wayloom::CapturedFrame)
