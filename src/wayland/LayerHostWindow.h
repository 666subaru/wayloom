#pragma once

#include <QPointer>
#include <QScreen>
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
    void setInteractive(bool interactive);
    bool isInteractive() const { return m_interactive; }

Q_SIGNALS:
    void exitInteractiveRequested();

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void configureWaylandLayer();
    void applyInputPassThrough();

    QPointer<QScreen> m_screen;
    QVBoxLayout *m_layout = nullptr;
    QWidget *m_content = nullptr;
    bool m_configured = false;
    bool m_interactive = false;
};

} // namespace wayloom
