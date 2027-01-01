#pragma once

#include "core/WallpaperItem.h"
#include "core/WallpaperManager.h"
#include "core/WorkshopApiClient.h"
#include "ui/DiscoverBrowser.h"
#include "ui/PlaylistBar.h"
#include "ui/WallpaperCard.h"
#include "ui/WorkshopBrowser.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileSystemWatcher>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QVBoxLayout>
#include <QVector>

namespace wayloom {

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(WallpaperManager *manager, QWidget *parent = nullptr);
    ~MainWindow() override = default;

    void refreshLibrary();
    void retranslateUi();
    void openDiscoverTab();
    void openWorkshopTab();
    void openFavoritesTab() { switchPage(1); }
    void openMonitorDialog();
    bool selectWallpaperById(const QString &id);
    QWidget *inspectorWidget() const { return m_detailScroll ? m_detailScroll->widget() : nullptr; }
    void scrollInspectorToBottom();

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private Q_SLOTS:
    void rebuildGrid();
    void onFilterChanged();
    void onResetFilters();
    void onCardClicked(const WallpaperItem &item);
    void onApplyClicked();
    void onToggleFavorite();
    void onOpenFolder();
    void onStopScreenClicked();
    void onAddCustomFolder();
    void onTogglePauseAll();
    void onOpenSettings();
    void onResetCustomProperties();
    void onCopyPropertiesJson();
    void onSetAgeRatingOverride(const WallpaperItem &item, int ratingOverride);
    void onAssignWallpaperHotkey(const WallpaperItem &item);
    void onClearWallpaperHotkey(const WallpaperItem &item);
    void refreshHotkeyBadges();

private:
    void setupUi();
    void setupTrayIcon();
    void setupWorkshopWatcher();
    void populateScreens();
    void rebuildTagFilters();
    void rebuildCustomPropertiesUi(const WallpaperItem &item);
    void updateInspector(const WallpaperItem &item);
    void clearInspector();
    void syncInspectorToActiveWallpaper();
    void applyAgeRatingOverride(WallpaperItem &item) const;
    void applyAgeRatingOverrides(QVector<WallpaperItem> &items) const;
    void scheduleWorkshopRatingSync(bool forceFullRefresh = false);
    void onWorkshopRatingsSynced(const QHash<QString, AgeRating> &fetched,
                                 const QSet<QString> &checkedIds,
                                 bool complete);
    bool isItemAllowedByAgeFilter(const WallpaperItem &item) const;
    void updateTabCounts();
    void loadFilterUiFromConfig();
    void saveFilterUiToConfig();
    void switchPage(int pageIndex); // 0=Installed, 1=Favorites, 2=Discover, 3=Workshop
    QString itemKey(const WallpaperItem &item) const;
    QScreen *selectedScreen() const;
    ScreenWallpaperConfig currentScreenConfig() const;

    WallpaperManager *m_manager = nullptr;
    QVector<WallpaperItem> m_allItems;
    QVector<WallpaperCard *> m_cards;
    WallpaperItem m_selectedItem;
    bool m_allPaused = false;
    int m_currentTab = 0;
    int m_currentPage = 0;
    int m_lastViewportW = -1;
    bool m_sortAscending = true;
    bool m_loadingFilters = false;

    QFileSystemWatcher *m_workshopWatcher = nullptr;
    WorkshopApiClient *m_ratingSyncClient = nullptr;
    QPropertyAnimation *m_filterSlideAnim = nullptr;
    QTimer *m_resizeTimer = nullptr;

    // Top Header Bar
    QPushButton *m_installedTabBtn = nullptr;
    QPushButton *m_favoritesTabBtn = nullptr;
    QPushButton *m_discoverTabBtn = nullptr;
    QPushButton *m_workshopTabBtn = nullptr;
    QPushButton *m_toggleFilterBtn = nullptr;
    QLabel *m_screenLabel = nullptr;
    QComboBox *m_screenCombo = nullptr;
    QPushButton *m_monitorsBtn = nullptr;
    QPushButton *m_addFolderBtn = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QPushButton *m_settingsBtn = nullptr;

    // Stacked Pages (Library, Discover, Workshop Browser)
    QStackedWidget *m_mainStack = nullptr;
    DiscoverBrowser *m_discoverBrowser = nullptr;
    WorkshopBrowser *m_workshopBrowser = nullptr;

    // Left Filter Sidebar & Library Top Toolbar
    QScrollArea *m_filterPanel = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_resetFiltersBtn = nullptr;
    QPushButton *m_sortDirBtn = nullptr;
    QComboBox *m_sortCombo = nullptr;
    QLabel *m_ageSectionLbl = nullptr;
    QCheckBox *m_rateEveryoneCheck = nullptr;
    QCheckBox *m_rateQuestionableCheck = nullptr;
    QCheckBox *m_rateMatureCheck = nullptr;
    QLabel *m_typeSectionLbl = nullptr;
    QCheckBox *m_typeSceneCheck = nullptr;
    QCheckBox *m_typeVideoCheck = nullptr;
    QCheckBox *m_typeWebCheck = nullptr;
    QCheckBox *m_typeAppCheck = nullptr;
    QLabel *m_srcSectionLbl = nullptr;
    QCheckBox *m_srcWorkshopCheck = nullptr;
    QCheckBox *m_srcDefaultCheck = nullptr;
    QCheckBox *m_srcLocalCheck = nullptr;
    QLabel *m_tagsSectionLbl = nullptr;
    QPushButton *m_tagsAllBtn = nullptr;
    QPushButton *m_tagsClearBtn = nullptr;
    QVBoxLayout *m_tagsLayout = nullptr;
    QVector<QCheckBox *> m_tagChecks;
    QSet<QString> m_selectedTags;

    // Center Tile Grid & Pagination
    QScrollArea *m_gridScroll = nullptr;
    QWidget *m_gridContainer = nullptr;
    QGridLayout *m_gridLayout = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QWidget *m_paginationBar = nullptr;
    QHBoxLayout *m_paginationLayout = nullptr;

    // Right Detail & Properties Panel
    QScrollArea *m_detailScroll = nullptr;
    QLabel *m_previewLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_metaLabel = nullptr;
    QLabel *m_tagsBadgeLabel = nullptr;
    QWidget *m_ageOverrideBar = nullptr;
    QLabel *m_ageOverrideLbl = nullptr;
    QPushButton *m_markEveryoneBtn = nullptr;
    QPushButton *m_markQuestionableBtn = nullptr;
    QPushButton *m_markMatureBtn = nullptr;
    QPushButton *m_resetAgeBtn = nullptr;
    QPushButton *m_applyBtn = nullptr;
    QPushButton *m_favBtn = nullptr;
    QPushButton *m_openDirBtn = nullptr;
    QPushButton *m_hotkeyBtn = nullptr;
    QLabel *m_propsSectionLbl = nullptr;
    QLabel *m_scaleRowLbl = nullptr;
    QLabel *m_backendRowLbl = nullptr;
    QLabel *m_fpsRowLbl = nullptr;
    QLabel *m_speedRowLbl = nullptr;
    QLabel *m_volRowLbl = nullptr;
    QComboBox *m_backendCombo = nullptr;
    QComboBox *m_scaleCombo = nullptr;
    QSpinBox *m_fpsSpin = nullptr;
    QSlider *m_speedSlider = nullptr;
    QLabel *m_speedValueLbl = nullptr;
    QCheckBox *m_flipCheck = nullptr;
    QCheckBox *m_interactiveCheck = nullptr;
    QCheckBox *m_muteCheck = nullptr;
    QSlider *m_volumeSlider = nullptr;
    QLabel *m_volValueLbl = nullptr;

    // Dynamic project.json customizable properties container
    QLabel *m_customPropsSectionLbl = nullptr;
    QWidget *m_customPropsWidget = nullptr;
    QFormLayout *m_customPropsLayout = nullptr;
    QPushButton *m_resetPropsBtn = nullptr;
    QPushButton *m_copyJsonBtn = nullptr;

    QPushButton *m_pauseBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;

    // Bottom Playlist Bar
    PlaylistBar *m_playlistBar = nullptr;

    QSystemTrayIcon *m_trayIcon = nullptr;
    QAction *m_trayShowAct = nullptr;
    QAction *m_trayInteractiveAct = nullptr;
    QAction *m_trayNextAct = nullptr;
    QAction *m_trayPauseAct = nullptr;
    QAction *m_trayStopAct = nullptr;
    QAction *m_trayQuitAct = nullptr;
};

} // namespace wayloom
