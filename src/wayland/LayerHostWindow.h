#pragma once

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

private:
    void configureWaylandLayer();

    QScreen *m_screen = nullptr;
    QVBoxLayout *m_layout = nullptr;
    QWidget *m_content = nullptr;
    bool m_configured = false;
};

} // namespace wayloom
