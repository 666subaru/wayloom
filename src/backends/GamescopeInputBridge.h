#pragma once

#include <QObject>
#include <QSize>
#include <QSocketNotifier>
#include <QString>
#include <cstdint>

struct ei;
struct ei_device;

namespace wayloom {

// Injects pointer motion, mouse clicks, scroll wheel, and keyboard events into a headless
// gamescope instance using gamescope's native libei socket ($XDG_RUNTIME_DIR/gamescope-N-ei).
class GamescopeInputBridge : public QObject {
    Q_OBJECT

public:
    explicit GamescopeInputBridge(QObject *parent = nullptr);
    ~GamescopeInputBridge() override;

    bool connectToGamescopeDisplay(const QString &waylandDisplayName, const QSize &fallbackSize);
    void disconnect();
    bool isReady() const;

    void sendPointerMoveNormalized(double nx, double ny);
    void sendMouseButton(uint32_t linuxButtonCode, bool pressed);
    void sendScroll(int deltaX, int deltaY);
    void sendKey(uint32_t evdevKeycode, bool pressed);

Q_SIGNALS:
    void readyChanged(bool ready);
    void logMessage(const QString &msg);

private Q_SLOTS:
    void onSocketReadable();

private:
    void processEvents();

    ei *m_ei = nullptr;
    ei_device *m_absPointerDev = nullptr;
    ei_device *m_buttonDev = nullptr;
    ei_device *m_scrollDev = nullptr;
    ei_device *m_keyboardDev = nullptr;
    QSocketNotifier *m_notifier = nullptr;

    double m_regionX = 0.0;
    double m_regionY = 0.0;
    double m_regionW = 1920.0;
    double m_regionH = 1080.0;
    uint32_t m_sequence = 0;
    bool m_absPointerReady = false;
    bool m_buttonReady = false;
    bool m_scrollReady = false;
    bool m_keyboardReady = false;
};

} // namespace wayloom
