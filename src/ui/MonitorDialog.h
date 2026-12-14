#pragma once

#include "core/WallpaperManager.h"

#include <QComboBox>
#include <QDialog>
#include <QPushButton>
#include <QRectF>
#include <QVector>
#include <QWidget>

namespace wayloom {

class MonitorLayoutWidget : public QWidget {
    Q_OBJECT

public:
    explicit MonitorLayoutWidget(WallpaperManager *manager, QWidget *parent = nullptr);

    QString selectedScreenName() const { return m_selectedScreen; }
    void setSelectedScreenName(const QString &name);
    void refresh();

Q_SIGNALS:
    void screenSelected(const QString &screenName);
    void screenDoubleClicked(const QString &screenName);
    void muteToggled(const QString &screenName, bool muted);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    struct ScreenTileRect {
        QString name;
        QString resolutionLabel;
        QRectF rect;
        QRectF muteBtnRect;
        int index = 1;
    };

    void recomputeLayout();

    WallpaperManager *m_manager = nullptr;
    QString m_selectedScreen;
    QVector<ScreenTileRect> m_tiles;
};

class MonitorDialog : public QDialog {
    Q_OBJECT

public:
    explicit MonitorDialog(WallpaperManager *manager,
                           const QString &initialScreenName,
                           QWidget *parent = nullptr);

    QString selectedScreenName() const;

Q_SIGNALS:
    void screenChosen(const QString &screenName);

private Q_SLOTS:
    void onModeChanged(int idx);
    void onLoadProfile();
    void onSaveProfile();
    void onRemoveWallpaper();

private:
    WallpaperManager *m_manager = nullptr;
    QComboBox *m_modeCombo = nullptr;
    MonitorLayoutWidget *m_canvas = nullptr;
    QPushButton *m_loadProfileBtn = nullptr;
    QPushButton *m_saveProfileBtn = nullptr;
    QPushButton *m_changeBtn = nullptr;
    QPushButton *m_removeBtn = nullptr;
};

} // namespace wayloom
