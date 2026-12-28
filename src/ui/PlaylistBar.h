#pragma once

#include "core/WallpaperItem.h"
#include "core/WallpaperManager.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVector>

namespace wayloom {

class PlaylistBar : public QFrame {
    Q_OBJECT

public:
    explicit PlaylistBar(WallpaperManager *manager, QWidget *parent = nullptr);

    void setLibraryItems(const QVector<WallpaperItem> &items);
    void setActiveScreenName(const QString &screenName);
    void addItem(const WallpaperItem &item);
    void refreshThumbnails();
    void retranslateUi();

Q_SIGNALS:
    void itemActivated(const WallpaperItem &item);
    void addSelectedRequested();

private Q_SLOTS:
    void onTogglePlay();
    void onConfigure();
    void onHotkeys();
    bool onSaveNamed();
    void onLoadNamed();
    void onClear();

private:
    WallpaperManager *m_manager = nullptr;
    QVector<WallpaperItem> m_library;
    QString m_screenName;

    QLabel *m_titleLabel = nullptr;
    QPushButton *m_addBtn = nullptr;
    QPushButton *m_playBtn = nullptr;
    QPushButton *m_nextBtn = nullptr;
    QPushButton *m_configBtn = nullptr;
    QPushButton *m_hotkeysBtn = nullptr;
    QPushButton *m_saveBtn = nullptr;
    QPushButton *m_loadBtn = nullptr;
    QPushButton *m_clearBtn = nullptr;
    QHBoxLayout *m_thumbsLayout = nullptr;
    QWidget *m_thumbsContainer = nullptr;
    QString m_activeItemKey;
};

} // namespace wayloom
