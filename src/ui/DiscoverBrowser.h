#pragma once

#include "core/WorkshopApiClient.h"
#include "ui/WorkshopBrowser.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>

namespace wayloom {

class DiscoverBrowser : public QWidget {
    Q_OBJECT

public:
    explicit DiscoverBrowser(QWidget *parent = nullptr);

    void retranslateUi();
    void ensureLoaded();
    void setInstalledIds(const QSet<QString> &ids);

Q_SIGNALS:
    void statusMessage(const QString &msg);
    void seeMoreRequested(const wayloom::WorkshopQuery &query);
    void applyInstalledRequested(const QString &workshopId);

private:
    struct Shelf {
        QString titleKey;
        WorkshopQuery query;
        WorkshopApiClient *api = nullptr;
        QLabel *titleLbl = nullptr;
        QPushButton *moreBtn = nullptr;
        QHBoxLayout *rowLayout = nullptr;
        QLabel *placeholderLbl = nullptr;
        QVector<WorkshopTile *> tiles;
    };

    void loadAllShelves();
    void populateShelf(int shelfIdx, const QVector<WorkshopRemoteItem> &items);

    QSet<QString> m_installedIds;
    QComboBox *m_ageCombo = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QProgressBar *m_loadingBar = nullptr;
    QVector<Shelf> m_shelves;
    bool m_loaded = false;
    int m_pendingShelves = 0;
};

} // namespace wayloom
