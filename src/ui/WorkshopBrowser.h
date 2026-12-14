#pragma once

#include "core/WorkshopApiClient.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QStackedWidget>
#include <QVariantAnimation>
#include <QVector>
#include <QWidget>

namespace wayloom {

class WorkshopTile : public QWidget {
    Q_OBJECT

public:
    explicit WorkshopTile(const WorkshopRemoteItem &item, bool installed, int tileSize = 172, QWidget *parent = nullptr);

    const WorkshopRemoteItem &item() const { return m_item; }
    void setPixmap(const QPixmap &px);
    void setSelected(bool selected);
    void setInstalled(bool installed);

Q_SIGNALS:
    void clicked(const wayloom::WorkshopRemoteItem &item);
    void doubleClicked(const wayloom::WorkshopRemoteItem &item);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    WorkshopRemoteItem m_item;
    QPixmap m_cover;
    bool m_installed = false;
    bool m_selected = false;
    qreal m_hoverProg = 0.0;
    qreal m_pressProg = 0.0;
    QVariantAnimation *m_hoverAnim = nullptr;
    QVariantAnimation *m_pressAnim = nullptr;
};

class WorkshopBrowser : public QWidget {
    Q_OBJECT

public:
    explicit WorkshopBrowser(QWidget *parent = nullptr);

    void retranslateUi();
    void ensureLoaded();
    void applyExternalFilter(const WorkshopQuery &query);
    void setInstalledIds(const QSet<QString> &ids);

Q_SIGNALS:
    void statusMessage(const QString &msg);
    void applyInstalledRequested(const QString &workshopId);

protected:
    void resizeEvent(QResizeEvent *event) override;

private Q_SLOTS:
    void runQuery(int page = 1);
    void onPageLoaded(const QVector<wayloom::WorkshopRemoteItem> &items,
                      int currentPage,
                      int totalPages,
                      int totalCount);
    void onImageLoaded(const QString &cacheKey, const QPixmap &pixmap);
    void onTileClicked(const wayloom::WorkshopRemoteItem &item);
    void onPrimaryActionClicked();
    void onOpenInWebBrowser();

private:
    void rebuildGrid();
    void updateDetailPane(const WorkshopRemoteItem &item);
    void setLoadingState(bool loading, const QString &message = {}, bool showRetry = false);

    WorkshopApiClient *m_api = nullptr;
    QSet<QString> m_installedIds;
    QVector<WorkshopRemoteItem> m_items;
    QVector<WorkshopTile *> m_tiles;
    WorkshopRemoteItem m_selected;
    int m_currentPage = 1;
    int m_totalPages = 1;
    int m_totalCount = 0;
    int m_lastViewportW = -1;
    bool m_loaded = false;
    bool m_loading = false;
    QTimer *m_resizeTimer = nullptr;

    // Top Filter Bar
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_searchBtn = nullptr;
    QComboBox *m_sortCombo = nullptr;
    QComboBox *m_typeCombo = nullptr;
    QComboBox *m_categoryCombo = nullptr;
    QComboBox *m_ageCombo = nullptr;
    QComboBox *m_resCombo = nullptr;
    QProgressBar *m_loadingBar = nullptr;

    // Center Stack (Status/Loading/Error vs Grid) & Pagination
    QStackedWidget *m_centerStack = nullptr;
    QWidget *m_statusPage = nullptr;
    QLabel *m_statusLabel = nullptr;
    QPushButton *m_retryBtn = nullptr;
    QScrollArea *m_gridScroll = nullptr;
    QWidget *m_gridContainer = nullptr;
    QGridLayout *m_gridLayout = nullptr;
    QWidget *m_paginationBar = nullptr;
    QHBoxLayout *m_paginationLayout = nullptr;

    // Right Detail Pane
    QLabel *m_previewLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_authorLabel = nullptr;
    QLabel *m_statsLabel = nullptr;
    QLabel *m_tagsLabel = nullptr;
    QLabel *m_descLabel = nullptr;
    QPushButton *m_primaryBtn = nullptr;
    QPushButton *m_webBtn = nullptr;
    QLabel *m_hintLabel = nullptr;
};

} // namespace wayloom
