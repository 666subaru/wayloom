#pragma once

#include <QElapsedTimer>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace wayloom {

class LayerHostWindow : public QWidget {
    Q_OBJECT

public:
    explicit LayerHostWindow(QScreen *targetScreen, QWidget *parent = nullptr);
    ~LayerHostWindow() override = default;

    QScreen *targetScreen() const { return m_screen; }
    void setContentWidget(QWidget *content);
    void clearContentWidget();
    void presentOnBackground();
    void allowCloseAndClose();
    void setInteractive(bool interactive);
    bool isInteractive() const { return m_interactive; }

Q_SIGNALS:
    void exitInteractiveRequested();
    void layerSurfaceRecovered();

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void configureWaylandLayer();
    void applyInputPassThrough();
    void scheduleLayerSurfaceRecovery();
    void recoverLayerSurface();

    QPointer<QScreen> m_screen;
    QVBoxLayout *m_layout = nullptr;
    QWidget *m_content = nullptr;
    QTimer *m_recoveryTimer = nullptr;
    QElapsedTimer m_recoveryWindow;
    int m_recentRecoveries = 0;
    bool m_configured = false;
    bool m_interactive = false;
    bool m_allowClose = false;
    bool m_recovering = false;
};

} // namespace wayloom
