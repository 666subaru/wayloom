#pragma once

#include "core/WallpaperItem.h"
#include "core/WallpaperManager.h"

#include <QFrame>
#include <QHash>
#include <QLabel>
#include <QListView>
#include <QPushButton>
#include <QVector>

namespace wayloom {

class PlaylistThumbModel;

class PlaylistBar : public QFrame {
    Q_OBJECT

public:
    explicit PlaylistBar(WallpaperManager *manager, QWidget *parent = nullptr);
    ~PlaylistBar() override;

    void setLibraryItems(const QVector<WallpaperItem> &items);
    void setActiveScreenName(const QString &screenName);
    void addItem(const WallpaperItem &item);
    void refreshThumbnails(bool scrollToActive = false);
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
    void updateActiveHighlight(bool scrollToActive = false);

    WallpaperManager *m_manager = nullptr;
    QVector<WallpaperItem> m_library;
    QHash<QString, int> m_libraryIndex; // storageKey -> index in m_library (O(1) lookup)
    quint64 m_libraryRevision = 0;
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

    QLabel *m_activeNamedBadge = nullptr;
    QLabel *m_emptyHint = nullptr;
    QListView *m_thumbView = nullptr;
    PlaylistThumbModel *m_thumbModel = nullptr;
    QString m_activeItemKey;

    // Snapshot of currently rendered model state so active-only updates stay O(1)
    bool m_renderedShowingNamed = false;
    bool m_renderedShowMature = false;
    QString m_renderedNamedTitle;
    QStringList m_renderedKeys;
    quint64 m_renderedLibraryRev = 0;
};

} // namespace wayloom
