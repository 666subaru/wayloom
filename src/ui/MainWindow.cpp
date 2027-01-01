#include "MainWindow.h"
#include "core/HostEnv.h"

#include "core/I18n.h"
#include "core/WorkshopScanner.h"
#include "ui/HotkeyDialog.h"
#include "ui/MonitorDialog.h"
#include "ui/SettingsDialog.h"
#include "ui/UiIcons.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QCollator>
#include <QColorDialog>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QEasingCurve>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QMenu>
#include <QPixmap>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <cmath>
#include <memory>

namespace wayloom {

namespace {
QLabel *makeSectionTitle(const QString &text, QWidget *parent) {
    auto *lbl = new QLabel(text, parent);
    lbl->setStyleSheet(QStringLiteral(
        "color:#8f96a3; font-size:10px; font-weight:700; "
        "letter-spacing:0.7px; padding-top:10px; padding-bottom:4px; border-bottom:1px solid #262a32;"
    ));
    return lbl;
}

QColor parseWeColor(const QString &str) {
    const QStringList parts = str.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() >= 3) {
        return QColor::fromRgbF(
            qBound(0.0, parts[0].toDouble(), 1.0),
            qBound(0.0, parts[1].toDouble(), 1.0),
            qBound(0.0, parts[2].toDouble(), 1.0)
        );
    }
    return QColor(56, 189, 248);
}

QString formatWeColor(const QColor &c) {
    return QStringLiteral("%1 %2 %3")
        .arg(c.redF(), 0, 'f', 3)
        .arg(c.greenF(), 0, 'f', 3)
        .arg(c.blueF(), 0, 'f', 3);
}

QString sanitizeWeRichText(const QString &raw) {
    // Allow ONLY safe, attribute-free formatting tags (blocks <img>, <a>, CSS, remote tracking)
    QString out = raw;
    // Normalize common safe tags into temporary tokens before HTML-escaping everything else
    static const QList<QPair<QRegularExpression, QString>> safeTags = {
        {QRegularExpression(QStringLiteral(R"(<\s*br\s*/?\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01BR\x02")},
        {QRegularExpression(QStringLiteral(R"(<\s*small\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01SMALL\x02")},
        {QRegularExpression(QStringLiteral(R"(<\s*/\s*small\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01/SMALL\x02")},
        {QRegularExpression(QStringLiteral(R"(<\s*b\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01B\x02")},
        {QRegularExpression(QStringLiteral(R"(<\s*/\s*b\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01/B\x02")},
        {QRegularExpression(QStringLiteral(R"(<\s*i\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01I\x02")},
        {QRegularExpression(QStringLiteral(R"(<\s*/\s*i\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01/I\x02")},
        {QRegularExpression(QStringLiteral(R"(<\s*u\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01U\x02")},
        {QRegularExpression(QStringLiteral(R"(<\s*/\s*u\s*>)"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\x01/U\x02")},
    };
    out.remove(QRegularExpression(QStringLiteral(R"([\x01\x02])")));
    for (const auto &rule : safeTags) {
        out.replace(rule.first, rule.second);
    }
    // Strip any remaining unsafe HTML tags (e.g. <img>, <a>, <style>, <script>)
    out.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    // Decode standard entities once, then re-escape safely
    out.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    out.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    out.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    out = out.toHtmlEscaped();
    // Restore whitelisted tags
    out.replace(QStringLiteral("\x01BR\x02"), QStringLiteral("<br/>"));
    out.replace(QStringLiteral("\x01SMALL\x02"), QStringLiteral("<small>"));
    out.replace(QStringLiteral("\x01/SMALL\x02"), QStringLiteral("</small>"));
    out.replace(QStringLiteral("\x01B\x02"), QStringLiteral("<b>"));
    out.replace(QStringLiteral("\x01/B\x02"), QStringLiteral("</b>"));
    out.replace(QStringLiteral("\x01I\x02"), QStringLiteral("<i>"));
    out.replace(QStringLiteral("\x01/I\x02"), QStringLiteral("</i>"));
    out.replace(QStringLiteral("\x01U\x02"), QStringLiteral("<u>"));
    out.replace(QStringLiteral("\x01/U\x02"), QStringLiteral("</u>"));
    return out;
}

bool evalWeConditionAtom(QString atom, const QJsonObject &values) {
    atom = atom.trimmed();
    if (atom.isEmpty()) return true;
    while (atom.startsWith(QLatin1Char('(')) && atom.endsWith(QLatin1Char(')'))) {
        atom = atom.mid(1, atom.size() - 2).trimmed();
    }

    auto resolvePropVal = [&](const QString &lhs) -> QJsonValue {
        QString k = lhs.trimmed();
        if (k.endsWith(QStringLiteral(".value"))) {
            k.chop(6);
        }
        return values.value(k);
    };

    static const QRegularExpression cmpRe(QStringLiteral(R"(^([A-Za-z0-9_]+(?:\.value)?)\s*(==|!=|>=|<=|>|<)\s*(.+)$)"));
    const auto m = cmpRe.match(atom);
    if (m.hasMatch()) {
        const QJsonValue lhs = resolvePropVal(m.captured(1));
        const QString op = m.captured(2);
        QString rhs = m.captured(3).trimmed();
        if ((rhs.startsWith(QLatin1Char('"')) && rhs.endsWith(QLatin1Char('"'))) ||
            (rhs.startsWith(QLatin1Char('\'')) && rhs.endsWith(QLatin1Char('\'')))) {
            rhs = rhs.mid(1, rhs.size() - 2);
        }
        if (rhs == QLatin1String("true") || rhs == QLatin1String("false")) {
            const bool rb = (rhs == QLatin1String("true"));
            const bool lb = lhs.isBool() ? lhs.toBool() : (lhs.toDouble() != 0.0);
            return (op == QLatin1String("==")) ? (lb == rb) : (lb != rb);
        }
        bool numOk = false;
        const double rn = rhs.toDouble(&numOk);
        if (numOk && (lhs.isDouble() || lhs.isBool())) {
            const double ln = lhs.isBool() ? (lhs.toBool() ? 1.0 : 0.0) : lhs.toDouble();
            if (op == QLatin1String("==")) return qAbs(ln - rn) < 1e-6;
            if (op == QLatin1String("!=")) return qAbs(ln - rn) >= 1e-6;
            if (op == QLatin1String(">"))  return ln > rn;
            if (op == QLatin1String(">=")) return ln >= rn;
            if (op == QLatin1String("<"))  return ln < rn;
            if (op == QLatin1String("<=")) return ln <= rn;
        }
        const QString ls = lhs.isString() ? lhs.toString() : lhs.toVariant().toString();
        if (op == QLatin1String("==")) return ls == rhs;
        if (op == QLatin1String("!=")) return ls != rhs;
        return true;
    }

    bool negate = false;
    if (atom.startsWith(QLatin1Char('!'))) {
        negate = true;
        atom = atom.mid(1).trimmed();
    }
    const QJsonValue v = resolvePropVal(atom);
    bool truthy = false;
    if (v.isBool()) truthy = v.toBool();
    else if (v.isDouble()) truthy = qAbs(v.toDouble()) > 1e-9;
    else if (v.isString()) truthy = !v.toString().isEmpty() && v.toString() != QLatin1String("0") && v.toString() != QLatin1String("false");
    return negate ? !truthy : truthy;
}

bool evaluateWeCondition(const QString &expr, const QJsonObject &values) {
    const QString trimmed = expr.trimmed();
    if (trimmed.isEmpty()) return true;
    const QStringList orParts = trimmed.split(QStringLiteral("||"), Qt::SkipEmptyParts);
    for (const QString &orPart : orParts) {
        bool andOk = true;
        const QStringList andParts = orPart.split(QStringLiteral("&&"), Qt::SkipEmptyParts);
        for (const QString &atom : andParts) {
            if (!evalWeConditionAtom(atom, values)) {
                andOk = false;
                break;
            }
        }
        if (andOk) return true;
    }
    return false;
}
} // namespace

MainWindow::MainWindow(WallpaperManager *manager, QWidget *parent)
    : QMainWindow(parent)
    , m_manager(manager) {
    setWindowTitle(QStringLiteral("Wayloom %1 — %2")
                       .arg(QCoreApplication::applicationVersion(), L("app.subtitle")));
    setWindowIcon(QIcon(QStringLiteral(":/icons/wayloom.png")));
    resize(1320, 820);
    setMinimumSize(980, 620);

    setupUi();
    setupTrayIcon();
    setupWorkshopWatcher();
    if (m_manager && m_manager->hotkeyManager()) {
        m_manager->hotkeyManager()->setInAppHost(this);
    }
    populateScreens();
    loadFilterUiFromConfig();
    retranslateUi();
    refreshLibrary();
    QTimer::singleShot(1500, this, [this]() { scheduleWorkshopRatingSync(false); });

    connect(m_manager, &WallpaperManager::hotkeysChanged, this, &MainWindow::refreshHotkeyBadges);

    connect(m_manager, &WallpaperManager::statusChanged, this, [this](const QString &msg) {
        statusBar()->showMessage(msg, 8000);
    });
    connect(m_manager, &WallpaperManager::errorOccurred, this, [this](const QString &err) {
        statusBar()->showMessage(QStringLiteral("Hata: ") + err, 10000);
    });
    connect(m_manager, &WallpaperManager::userPauseChanged, this, [this](bool paused) {
        m_allPaused = paused;
        if (m_pauseBtn) {
            m_pauseBtn->setText(m_allPaused ? L("btn.resume") : L("btn.pause"));
            m_pauseBtn->setIcon(UiIcons::icon(
                m_allPaused ? UiIcons::Name::Play : UiIcons::Name::Pause, QColor(0xc8, 0xd0, 0xdc), 14));
        }
    });
    connect(m_manager, &WallpaperManager::activeWallpaperChanged, this,
            [this](const QString &screenName, const WallpaperItem &item) {
                QScreen *cur = selectedScreen();
                if (!cur || cur->name() == screenName) {
                    // Prefer the fully-scanned library entry when available so metadata/tags/size match
                    const QString targetKey = itemKey(item);
                    WallpaperItem resolved = item;
                    for (const auto &it : m_allItems) {
                        if (itemKey(it) == targetKey) {
                            resolved = it;
                            break;
                        }
                    }
                    applyAgeRatingOverride(resolved);
                    if (isItemAllowedByAgeFilter(resolved)) {
                        onCardClicked(resolved);
                    }
                }
            });
    connect(qApp, &QGuiApplication::screenAdded, this, &MainWindow::populateScreens);
    connect(qApp, &QGuiApplication::screenRemoved, this, &MainWindow::populateScreens);
}

QString MainWindow::itemKey(const WallpaperItem &item) const {
    return item.storageKey();
}

void MainWindow::setupUi() {
    // Refined Neutral Graphite Desktop Identity
    setStyleSheet(QStringLiteral(R"qss(
        QMainWindow { background:#121316; color:#e5e9f0; }
        QWidget { color:#e5e9f0; font-family: "Noto Sans", "Inter", sans-serif; font-size:12px; }

        QFrame#TopHeader { background:#181a1f; border-bottom:1px solid #282c34; }
        QPushButton#NavTab {
            background:transparent; border:none; border-bottom:2px solid transparent;
            border-radius:0px; padding:12px 16px; color:#8f96a3; font-weight:600; font-size:12px;
        }
        QPushButton#NavTab:hover { color:#eceff4; background:rgba(255,255,255,0.03); }
        QPushButton#NavTab[active="true"] {
            color:#ffffff; background:transparent; border-bottom:2px solid #3b82f6;
        }

        QPushButton {
            background:#242832; border:1px solid transparent; border-radius:5px;
            padding:6px 12px; color:#dce1ea; font-weight:600;
        }
        QPushButton:hover { background:#2d323e; color:#ffffff; }
        QPushButton:pressed { background:#1d2028; }
        QPushButton:disabled { color:#5a606c; background:#1c1f26; }

        QPushButton#GhostBtn {
            background:transparent; border:1px solid transparent; border-radius:5px;
            padding:6px 10px; color:#c8d0dc; font-weight:600;
        }
        QPushButton#GhostBtn:hover { background:#242832; color:#ffffff; }
        QPushButton#GhostBtn:pressed { background:#1c1f27; }
        QPushButton#GhostBtn:checked { background:#242a36; color:#ffffff; }
        QPushButton#GhostBtn:disabled { color:#525864; background:transparent; }

        QPushButton#PrimaryBtn {
            background:#3b82f6; border:1px solid transparent; border-radius:5px;
            color:#ffffff; padding:8px 14px; font-weight:600;
        }
        QPushButton#PrimaryBtn:hover { background:#4f8ff7; }
        QPushButton#PrimaryBtn:pressed { background:#2563eb; }
        QPushButton#PrimaryBtn:disabled { background:#232c3d; color:#69758a; }

        QPushButton#DangerBtn {
            background:#2d1b1e; border:1px solid transparent; border-radius:5px; color:#f28b95;
        }
        QPushButton#DangerBtn:hover { background:#3c2227; color:#ffb3ba; }
        QPushButton#DangerBtn:pressed { background:#261619; }

        QLineEdit, QComboBox, QSpinBox {
            background:#121316; border:1px solid #2b2f38; border-radius:5px;
            padding:5px 9px; color:#eceff4;
        }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color:#5b9bf8; }
        QComboBox::drop-down { border:none; width:20px; }

        QCheckBox { spacing:8px; padding:2px 0; color:#cfd5df; }
        QCheckBox::indicator {
            width:15px; height:15px; border:1px solid #3c424f; border-radius:4px; background:#121316;
        }
        QCheckBox::indicator:hover { border-color:#5b9bf8; }
        QCheckBox::indicator:checked {
            background:#3b82f6; border-color:#3b82f6;
            image: url(:/icons/check.png);
        }

        QScrollArea { border:none; background:transparent; }
        QScrollArea#FilterPanel { background:#181a1f; border-right:1px solid #282c34; }
        QScrollArea#GridScroll { background:#121316; }
        QFrame#DetailPane { background:#181a1f; border-left:1px solid #282c34; }

        QSlider::groove:horizontal { height:4px; background:#2b2f38; border-radius:2px; }
        QSlider::sub-page:horizontal { background:#3b82f6; border-radius:2px; }
        QSlider::handle:horizontal {
            background:#eceff4; width:12px; height:12px; margin:-4px 0; border-radius:6px;
        }

        QScrollBar:vertical { background:transparent; width:7px; margin:2px; }
        QScrollBar::handle:vertical { background:#2e333e; border-radius:3px; min-height:24px; }
        QScrollBar::handle:vertical:hover { background:#3f4654; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0px; }
        QScrollBar:horizontal { background:transparent; height:7px; margin:2px; }
        QScrollBar::handle:horizontal { background:#2e333e; border-radius:3px; min-width:24px; }
        QScrollBar::handle:horizontal:hover { background:#3f4654; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0px; }

        QStatusBar { background:#16181d; border-top:1px solid #262a32; color:#8f96a3; font-size:11px; }
    )qss"));

    auto *central = new QWidget(this);
    auto *rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // ================= TOP HEADER BAR =================
    auto *header = new QFrame(this);
    header->setObjectName(QStringLiteral("TopHeader"));
    header->setFixedHeight(46);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(10, 0, 10, 0);
    headerLayout->setSpacing(6);

    // Brand Mascot Icon + Name
    auto *logoIcon = new QLabel(header);
    logoIcon->setPixmap(QPixmap(QStringLiteral(":/icons/wayloom.png")).scaled(28, 28, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    auto *brandLbl = new QLabel(QStringLiteral("Wayloom"), header);
    brandLbl->setStyleSheet(QStringLiteral("font-size:14px; font-weight:700; color:#f1f4f9; padding-right:12px; letter-spacing:0.2px;"));
    headerLayout->addWidget(logoIcon);
    headerLayout->addWidget(brandLbl);

    m_installedTabBtn = new QPushButton(header);
    m_installedTabBtn->setObjectName(QStringLiteral("NavTab"));
    m_installedTabBtn->setProperty("active", true);

    m_favoritesTabBtn = new QPushButton(header);
    m_favoritesTabBtn->setObjectName(QStringLiteral("NavTab"));
    m_favoritesTabBtn->setProperty("active", false);

    m_discoverTabBtn = new QPushButton(header);
    m_discoverTabBtn->setObjectName(QStringLiteral("NavTab"));
    m_discoverTabBtn->setProperty("active", false);

    m_workshopTabBtn = new QPushButton(header);
    m_workshopTabBtn->setObjectName(QStringLiteral("NavTab"));
    m_workshopTabBtn->setProperty("active", false);

    connect(m_installedTabBtn, &QPushButton::clicked, this, [this]() { switchPage(0); });
    connect(m_favoritesTabBtn, &QPushButton::clicked, this, [this]() { switchPage(1); });
    connect(m_discoverTabBtn, &QPushButton::clicked, this, [this]() { switchPage(2); });
    connect(m_workshopTabBtn, &QPushButton::clicked, this, [this]() { switchPage(3); });

    headerLayout->addWidget(m_installedTabBtn);
    headerLayout->addWidget(m_favoritesTabBtn);
    headerLayout->addWidget(m_discoverTabBtn);
    headerLayout->addWidget(m_workshopTabBtn);
    headerLayout->addStretch(1);

    const QColor ghostInk(0xc8, 0xd0, 0xdc);
    m_screenLabel = new QLabel(header);
    m_screenLabel->setStyleSheet(QStringLiteral("color:#8f96a3; padding-left:6px;"));
    m_screenCombo = new QComboBox(header);
    m_screenCombo->setMinimumWidth(165);
    connect(m_screenCombo, &QComboBox::currentIndexChanged, this, [this]() {
        const QString scrName = m_screenCombo->currentData().toString();
        if (m_manager) {
            m_manager->setPreferredScreenName(scrName);
        }
        if (m_playlistBar) {
            m_playlistBar->setActiveScreenName(scrName);
        }
        syncInspectorToActiveWallpaper();
    });

    m_monitorsBtn = new QPushButton(header);
    m_monitorsBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_monitorsBtn->setIcon(UiIcons::icon(UiIcons::Name::Monitor, ghostInk, 15));
    m_monitorsBtn->setIconSize(QSize(15, 15));
    connect(m_monitorsBtn, &QPushButton::clicked, this, &MainWindow::openMonitorDialog);

    m_addFolderBtn = new QPushButton(header);
    m_addFolderBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_addFolderBtn->setIcon(UiIcons::icon(UiIcons::Name::FolderPlus, ghostInk, 15));
    m_addFolderBtn->setIconSize(QSize(15, 15));
    connect(m_addFolderBtn, &QPushButton::clicked, this, &MainWindow::onAddCustomFolder);

    m_refreshBtn = new QPushButton(header);
    m_refreshBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_refreshBtn->setIcon(UiIcons::icon(UiIcons::Name::Refresh, ghostInk, 15));
    m_refreshBtn->setIconSize(QSize(15, 15));
    connect(m_refreshBtn, &QPushButton::clicked, this, [this]() {
        refreshLibrary();
        scheduleWorkshopRatingSync(true);
    });

    m_settingsBtn = new QPushButton(header);
    m_settingsBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_settingsBtn->setIcon(UiIcons::icon(UiIcons::Name::Settings, ghostInk, 15));
    m_settingsBtn->setIconSize(QSize(15, 15));
    connect(m_settingsBtn, &QPushButton::clicked, this, &MainWindow::onOpenSettings);

    headerLayout->addWidget(m_screenLabel);
    headerLayout->addWidget(m_screenCombo);
    headerLayout->addWidget(m_monitorsBtn);
    headerLayout->addWidget(m_addFolderBtn);
    headerLayout->addWidget(m_refreshBtn);
    headerLayout->addWidget(m_settingsBtn);

    rootLayout->addWidget(header);

    // ================= MAIN STACK (LIBRARY + WORKSHOP) =================
    m_mainStack = new QStackedWidget(this);

    // --- Page 0: Library 3-zone body ---
    auto *libraryPage = new QWidget(m_mainStack);
    auto *bodyLayout = new QHBoxLayout(libraryPage);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(0);

    // LEFT: Animated Collapsible Filter Sidebar
    m_filterPanel = new QScrollArea(libraryPage);
    m_filterPanel->setObjectName(QStringLiteral("FilterPanel"));
    m_filterPanel->setWidgetResizable(true);
    m_filterPanel->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_filterPanel->setMinimumWidth(248);
    m_filterPanel->setMaximumWidth(248);

    m_filterSlideAnim = new QPropertyAnimation(m_filterPanel, "maximumWidth", this);
    m_filterSlideAnim->setDuration(180);
    m_filterSlideAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_filterSlideAnim, &QPropertyAnimation::finished, this, [this]() {
        if (m_toggleFilterBtn->isChecked()) {
            m_filterPanel->setMinimumWidth(248);
        }
        // Defer rebuild until after Qt applies the updated sidebar layout width
        QTimer::singleShot(0, this, &MainWindow::rebuildGrid);
    });

    m_resizeTimer = new QTimer(this);
    m_resizeTimer->setSingleShot(true);
    m_resizeTimer->setInterval(120);
    connect(m_resizeTimer, &QTimer::timeout, this, [this]() {
        if (m_currentTab == 0 || m_currentTab == 1) rebuildGrid();
    });

    auto *filterContent = new QWidget(m_filterPanel);
    filterContent->setObjectName(QStringLiteral("FilterContent"));
    filterContent->setStyleSheet(QStringLiteral("#FilterContent { background:#181a1f; }"));
    auto *fLayout = new QVBoxLayout(filterContent);
    fLayout->setContentsMargins(12, 10, 12, 14);
    fLayout->setSpacing(6);

    m_resetFiltersBtn = new QPushButton(filterContent);
    m_resetFiltersBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_resetFiltersBtn->setIcon(UiIcons::icon(UiIcons::Name::Reset, ghostInk, 14));
    m_resetFiltersBtn->setIconSize(QSize(14, 14));
    connect(m_resetFiltersBtn, &QPushButton::clicked, this, &MainWindow::onResetFilters);
    fLayout->addWidget(m_resetFiltersBtn);

    m_ageSectionLbl = makeSectionTitle(QStringLiteral("Age"), filterContent);
    fLayout->addWidget(m_ageSectionLbl);
    m_rateEveryoneCheck = new QCheckBox(filterContent);
    m_rateQuestionableCheck = new QCheckBox(filterContent);
    m_rateMatureCheck = new QCheckBox(filterContent);
    connect(m_rateEveryoneCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    connect(m_rateQuestionableCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    connect(m_rateMatureCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    fLayout->addWidget(m_rateEveryoneCheck);
    fLayout->addWidget(m_rateQuestionableCheck);
    fLayout->addWidget(m_rateMatureCheck);

    m_typeSectionLbl = makeSectionTitle(QStringLiteral("Type"), filterContent);
    fLayout->addWidget(m_typeSectionLbl);
    m_typeSceneCheck = new QCheckBox(filterContent);
    m_typeVideoCheck = new QCheckBox(filterContent);
    m_typeWebCheck = new QCheckBox(filterContent);
    m_typeAppCheck = new QCheckBox(filterContent);
    connect(m_typeSceneCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    connect(m_typeVideoCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    connect(m_typeWebCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    connect(m_typeAppCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    fLayout->addWidget(m_typeSceneCheck);
    fLayout->addWidget(m_typeVideoCheck);
    fLayout->addWidget(m_typeWebCheck);
    fLayout->addWidget(m_typeAppCheck);

    m_srcSectionLbl = makeSectionTitle(QStringLiteral("Source"), filterContent);
    fLayout->addWidget(m_srcSectionLbl);
    m_srcWorkshopCheck = new QCheckBox(filterContent);
    m_srcDefaultCheck = new QCheckBox(filterContent);
    m_srcLocalCheck = new QCheckBox(filterContent);
    connect(m_srcWorkshopCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    connect(m_srcDefaultCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    connect(m_srcLocalCheck, &QCheckBox::toggled, this, &MainWindow::onFilterChanged);
    fLayout->addWidget(m_srcWorkshopCheck);
    fLayout->addWidget(m_srcDefaultCheck);
    fLayout->addWidget(m_srcLocalCheck);

    m_tagsSectionLbl = makeSectionTitle(QStringLiteral("Tags"), filterContent);
    fLayout->addWidget(m_tagsSectionLbl);

    auto *tagsBtnRow = new QHBoxLayout();
    tagsBtnRow->setContentsMargins(0, 2, 0, 4);
    tagsBtnRow->setSpacing(6);
    m_tagsAllBtn = new QPushButton(filterContent);
    m_tagsAllBtn->setFixedHeight(25);
    m_tagsAllBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#21252e; border:none; border-radius:4px; "
        "padding:2px 8px; font-size:11px; color:#c8d0dc; }"
        "QPushButton:hover { color:#ffffff; background:#2b303c; }"));
    m_tagsClearBtn = new QPushButton(filterContent);
    m_tagsClearBtn->setFixedHeight(25);
    m_tagsClearBtn->setStyleSheet(m_tagsAllBtn->styleSheet());
    connect(m_tagsAllBtn, &QPushButton::clicked, this, [this]() {
        m_selectedTags.clear();
        for (QCheckBox *cb : m_tagChecks) {
            const QSignalBlocker blk(cb);
            cb->setChecked(true);
            const QString tag = cb->property("tagName").toString();
            if (!tag.isEmpty()) m_selectedTags.insert(tag);
        }
        m_currentPage = 0;
        rebuildGrid();
    });
    connect(m_tagsClearBtn, &QPushButton::clicked, this, [this]() {
        m_selectedTags.clear();
        for (QCheckBox *cb : m_tagChecks) {
            const QSignalBlocker blk(cb);
            cb->setChecked(false);
        }
        m_currentPage = 0;
        rebuildGrid();
    });
    tagsBtnRow->addWidget(m_tagsAllBtn, 1);
    tagsBtnRow->addWidget(m_tagsClearBtn, 1);
    fLayout->addLayout(tagsBtnRow);

    m_tagsLayout = new QVBoxLayout();
    m_tagsLayout->setContentsMargins(0, 0, 0, 0);
    m_tagsLayout->setSpacing(2);
    fLayout->addLayout(m_tagsLayout);
    fLayout->addStretch(1);

    m_filterPanel->setWidget(filterContent);
    bodyLayout->addWidget(m_filterPanel);

    // CENTER: Library Search/Sort Bar + Dynamic Tile Grid + Pagination Bar
    auto *centerColumn = new QWidget(libraryPage);
    auto *centerLayout = new QVBoxLayout(centerColumn);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(0);

    // Wallpaper Engine-style Library Top Bar (Search + Filter Toggle + Asc/Desc + Sort)
    auto *libBar = new QFrame(centerColumn);
    libBar->setObjectName(QStringLiteral("LibTopBar"));
    libBar->setStyleSheet(QStringLiteral("#LibTopBar { background:#16181d; border-bottom:1px solid #262a32; }"));
    auto *libBarLay = new QHBoxLayout(libBar);
    libBarLay->setContentsMargins(12, 7, 12, 7);
    libBarLay->setSpacing(8);

    m_searchEdit = new QLineEdit(libBar);
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() {
        m_currentPage = 0;
        rebuildGrid();
    });

    m_toggleFilterBtn = new QPushButton(libBar);
    m_toggleFilterBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_toggleFilterBtn->setIcon(UiIcons::icon(UiIcons::Name::Sliders, ghostInk, 14));
    m_toggleFilterBtn->setIconSize(QSize(14, 14));
    m_toggleFilterBtn->setCheckable(true);
    m_toggleFilterBtn->setChecked(true);
    connect(m_toggleFilterBtn, &QPushButton::toggled, this, [this](bool visible) {
        m_filterSlideAnim->stop();
        m_filterPanel->setMinimumWidth(0);
        m_filterSlideAnim->setStartValue(m_filterPanel->width());
        m_filterSlideAnim->setEndValue(visible ? 248 : 0);
        m_filterSlideAnim->start();
    });

    m_sortDirBtn = new QPushButton(libBar);
    m_sortDirBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_sortDirBtn->setFixedWidth(32);
    m_sortDirBtn->setIcon(UiIcons::icon(UiIcons::Name::SortAsc, ghostInk, 14));
    m_sortDirBtn->setIconSize(QSize(14, 14));
    connect(m_sortDirBtn, &QPushButton::clicked, this, [this]() {
        m_sortAscending = !m_sortAscending;
        m_sortDirBtn->setIcon(UiIcons::icon(
            m_sortAscending ? UiIcons::Name::SortAsc : UiIcons::Name::SortDesc, QColor(0xc8, 0xd0, 0xdc), 14));
        onFilterChanged();
    });

    m_sortCombo = new QComboBox(libBar);
    m_sortCombo->setMinimumWidth(165);
    m_sortCombo->addItem(QStringLiteral("Name"), QStringLiteral("title"));
    m_sortCombo->addItem(QStringLiteral("Favorites"), QStringLiteral("favorites"));
    m_sortCombo->addItem(QStringLiteral("Size"), QStringLiteral("size"));
    m_sortCombo->addItem(QStringLiteral("Subscribed"), QStringLiteral("subscribed"));
    m_sortCombo->addItem(QStringLiteral("Updated"), QStringLiteral("updated"));
    m_sortCombo->addItem(QStringLiteral("Type"), QStringLiteral("type"));
    connect(m_sortCombo, &QComboBox::currentIndexChanged, this, &MainWindow::onFilterChanged);

    libBarLay->addWidget(m_searchEdit, 1);
    libBarLay->addWidget(m_toggleFilterBtn);
    libBarLay->addSpacing(8);
    libBarLay->addWidget(m_sortDirBtn);
    libBarLay->addWidget(m_sortCombo);
    centerLayout->addWidget(libBar);

    m_gridScroll = new QScrollArea(centerColumn);
    m_gridScroll->setObjectName(QStringLiteral("GridScroll"));
    m_gridScroll->setWidgetResizable(true);
    m_gridScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_gridContainer = new QWidget(m_gridScroll);
    m_gridContainer->setStyleSheet(QStringLiteral("background:#121316;"));
    m_gridLayout = new QGridLayout(m_gridContainer);
    m_gridLayout->setContentsMargins(12, 12, 12, 12);
    m_gridLayout->setSpacing(10);
    m_gridLayout->setAlignment(Qt::AlignTop | Qt::AlignLeft);

    m_emptyLabel = new QLabel(m_gridContainer);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setStyleSheet(QStringLiteral("color:#8a919e; font-size:13px; padding:56px 36px; line-height:1.5;"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->hide();

    m_gridScroll->setWidget(m_gridContainer);
    centerLayout->addWidget(m_gridScroll, 1);

    m_paginationBar = new QWidget(centerColumn);
    m_paginationBar->setFixedHeight(38);
    m_paginationBar->setStyleSheet(QStringLiteral("background:#16181d; border-top:1px solid #262a32;"));
    m_paginationLayout = new QHBoxLayout(m_paginationBar);
    m_paginationLayout->setContentsMargins(8, 4, 8, 4);
    m_paginationLayout->setSpacing(4);
    m_paginationLayout->setAlignment(Qt::AlignCenter);
    centerLayout->addWidget(m_paginationBar);

    bodyLayout->addWidget(centerColumn, 1);

    // RIGHT: Detail, Standard Properties & Dynamic project.json Properties Pane
    auto *detailFrame = new QFrame(libraryPage);
    detailFrame->setObjectName(QStringLiteral("DetailPane"));
    detailFrame->setFixedWidth(342);

    m_detailScroll = new QScrollArea(detailFrame);
    m_detailScroll->setWidgetResizable(true);
    m_detailScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *detailScroll = m_detailScroll;

    auto *detailInner = new QWidget(detailScroll);
    detailInner->setObjectName(QStringLiteral("DetailInner"));
    detailInner->setMaximumWidth(322);
    detailInner->setStyleSheet(QStringLiteral("#DetailInner { background:#181a1f; }"));
    auto *dLayout = new QVBoxLayout(detailInner);
    dLayout->setContentsMargins(12, 12, 12, 12);
    dLayout->setSpacing(8);

    m_previewLabel = new QLabel(detailInner);
    m_previewLabel->setFixedSize(296, 170);
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setStyleSheet(QStringLiteral("background:#121316; border:1px solid #262a32; border-radius:6px; color:#6b7280;"));
    dLayout->addWidget(m_previewLabel);

    m_titleLabel = new QLabel(QStringLiteral("Wayloom"), detailInner);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size:15px; font-weight:700; color:#f1f4f9; padding-top:2px;"));
    dLayout->addWidget(m_titleLabel);

    m_metaLabel = new QLabel(detailInner);
    m_metaLabel->setWordWrap(true);
    m_metaLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#9aa1ad;"));
    dLayout->addWidget(m_metaLabel);

    m_tagsBadgeLabel = new QLabel(detailInner);
    m_tagsBadgeLabel->setWordWrap(true);
    m_tagsBadgeLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#7eb6ff;"));
    dLayout->addWidget(m_tagsBadgeLabel);

    // Manual age-rating override bar (shown for unrated or user-marked wallpapers; never edits project.json)
    m_ageOverrideBar = new QWidget(detailInner);
    auto *ageBarOuter = new QVBoxLayout(m_ageOverrideBar);
    ageBarOuter->setContentsMargins(0, 2, 0, 2);
    ageBarOuter->setSpacing(4);

    auto *ageHeaderRow = new QHBoxLayout();
    ageHeaderRow->setContentsMargins(0, 0, 0, 0);
    ageHeaderRow->setSpacing(6);
    m_ageOverrideLbl = new QLabel(m_ageOverrideBar);
    m_ageOverrideLbl->setStyleSheet(QStringLiteral("color:#f59e0b; font-size:11px; font-weight:600;"));
    m_resetAgeBtn = new QPushButton(m_ageOverrideBar);
    m_resetAgeBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_resetAgeBtn->setFixedHeight(22);
    m_resetAgeBtn->setIcon(UiIcons::icon(UiIcons::Name::Reset, ghostInk, 12));
    m_resetAgeBtn->setIconSize(QSize(12, 12));
    m_resetAgeBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#21252e; border:1px solid #303642; border-radius:4px; padding:1px 7px; font-size:11px; color:#cbd5e1; }"
        "QPushButton:hover { background:#2b313e; color:#ffffff; }"));
    ageHeaderRow->addWidget(m_ageOverrideLbl);
    ageHeaderRow->addStretch(1);
    ageHeaderRow->addWidget(m_resetAgeBtn);
    ageBarOuter->addLayout(ageHeaderRow);

    auto *ageBtnRow = new QHBoxLayout();
    ageBtnRow->setContentsMargins(0, 0, 0, 0);
    ageBtnRow->setSpacing(5);
    m_markEveryoneBtn = new QPushButton(m_ageOverrideBar);
    m_markEveryoneBtn->setFixedHeight(24);
    m_markEveryoneBtn->setCheckable(true);
    m_markEveryoneBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#21252e; border:1px solid #303642; border-radius:4px; padding:2px 8px; font-size:11px; color:#cfd5df; }"
        "QPushButton:hover { background:#2b313e; color:#ffffff; }"
        "QPushButton:checked { background:#1d4ed8; border-color:#3b82f6; color:#ffffff; }"));
    m_markQuestionableBtn = new QPushButton(m_ageOverrideBar);
    m_markQuestionableBtn->setFixedHeight(24);
    m_markQuestionableBtn->setCheckable(true);
    m_markQuestionableBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#21252e; border:1px solid #303642; border-radius:4px; padding:2px 8px; font-size:11px; color:#cfd5df; }"
        "QPushButton:hover { background:#3a2f1c; color:#fde68a; }"
        "QPushButton:checked { background:#92400e; border-color:#f59e0b; color:#fef3c7; }"));
    m_markMatureBtn = new QPushButton(m_ageOverrideBar);
    m_markMatureBtn->setFixedHeight(24);
    m_markMatureBtn->setCheckable(true);
    m_markMatureBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#21252e; border:1px solid #303642; border-radius:4px; padding:2px 8px; font-size:11px; color:#cfd5df; }"
        "QPushButton:hover { background:#3a2024; color:#ffb3ba; }"
        "QPushButton:checked { background:#991b1b; border-color:#dc2626; color:#ffffff; }"));
    connect(m_markEveryoneBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedItem.isValid()) {
            onSetAgeRatingOverride(m_selectedItem, static_cast<int>(AgeRating::Everyone));
        }
    });
    connect(m_markQuestionableBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedItem.isValid()) {
            onSetAgeRatingOverride(m_selectedItem, static_cast<int>(AgeRating::Questionable));
        }
    });
    connect(m_markMatureBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedItem.isValid()) {
            onSetAgeRatingOverride(m_selectedItem, static_cast<int>(AgeRating::Mature));
        }
    });
    connect(m_resetAgeBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedItem.isValid()) {
            onSetAgeRatingOverride(m_selectedItem, -1);
        }
    });
    ageBtnRow->addWidget(m_markEveryoneBtn);
    ageBtnRow->addWidget(m_markQuestionableBtn);
    ageBtnRow->addWidget(m_markMatureBtn);
    ageBtnRow->addStretch(1);
    ageBarOuter->addLayout(ageBtnRow);
    m_ageOverrideBar->hide();
    dLayout->addWidget(m_ageOverrideBar);

    m_applyBtn = new QPushButton(detailInner);
    m_applyBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_applyBtn->setIcon(UiIcons::icon(UiIcons::Name::Play, Qt::white, 14));
    m_applyBtn->setIconSize(QSize(14, 14));
    m_applyBtn->setEnabled(false);
    connect(m_applyBtn, &QPushButton::clicked, this, &MainWindow::onApplyClicked);
    dLayout->addWidget(m_applyBtn);

    auto *subActions = new QHBoxLayout();
    subActions->setSpacing(6);
    m_favBtn = new QPushButton(detailInner);
    m_favBtn->setIcon(UiIcons::icon(UiIcons::Name::StarOutline, ghostInk, 14));
    m_favBtn->setIconSize(QSize(14, 14));
    m_favBtn->setEnabled(false);
    connect(m_favBtn, &QPushButton::clicked, this, &MainWindow::onToggleFavorite);

    m_openDirBtn = new QPushButton(detailInner);
    m_openDirBtn->setIcon(UiIcons::icon(UiIcons::Name::FolderOpen, ghostInk, 14));
    m_openDirBtn->setIconSize(QSize(14, 14));
    m_openDirBtn->setEnabled(false);
    connect(m_openDirBtn, &QPushButton::clicked, this, &MainWindow::onOpenFolder);

    subActions->addWidget(m_favBtn);
    subActions->addWidget(m_openDirBtn);
    dLayout->addLayout(subActions);

    m_hotkeyBtn = new QPushButton(detailInner);
    m_hotkeyBtn->setIcon(UiIcons::icon(UiIcons::Name::Keyboard, ghostInk, 14));
    m_hotkeyBtn->setIconSize(QSize(14, 14));
    m_hotkeyBtn->setEnabled(false);
    connect(m_hotkeyBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedItem.isValid()) {
            onAssignWallpaperHotkey(m_selectedItem);
        }
    });
    dLayout->addWidget(m_hotkeyBtn);

    // Standard Properties
    m_propsSectionLbl = makeSectionTitle(QStringLiteral("Properties"), detailInner);
    dLayout->addWidget(m_propsSectionLbl);

    auto *propForm = new QFormLayout();
    propForm->setContentsMargins(0, 4, 0, 4);
    propForm->setSpacing(8);
    propForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    propForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

    m_scaleCombo = new QComboBox(detailInner);
    m_scaleCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_scaleCombo->setMinimumContentsLength(12);
    m_scaleCombo->addItem(QStringLiteral("Fill"), static_cast<int>(ScaleMode::Fill));
    m_scaleCombo->addItem(QStringLiteral("Fit"), static_cast<int>(ScaleMode::Fit));
    m_scaleCombo->addItem(QStringLiteral("Stretch"), static_cast<int>(ScaleMode::Stretch));
    connect(m_scaleCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (auto *scr = selectedScreen()) {
            m_manager->setScaleMode(scr->name(), static_cast<ScaleMode>(m_scaleCombo->currentData().toInt()));
        }
    });

    m_backendCombo = new QComboBox(detailInner);
    m_backendCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_backendCombo->setMinimumContentsLength(12);
    m_backendCombo->addItem(L("engine.auto"), static_cast<int>(BackendMode::Auto));
    m_backendCombo->addItem(L("engine.native_mpv"), static_cast<int>(BackendMode::NativeMpv));
    m_backendCombo->addItem(L("engine.native_web"), static_cast<int>(BackendMode::NativeWeb));
    m_backendCombo->addItem(L("engine.proton"), static_cast<int>(BackendMode::ProtonBridge));
    m_backendCombo->addItem(L("engine.native_scene"), static_cast<int>(BackendMode::NativeScene));

    m_fpsSpin = new QSpinBox(detailInner);
    m_fpsSpin->setRange(10, qBound(144, m_manager->hardware().primaryRefreshHz, 240));
    m_fpsSpin->setValue(m_manager->hardware().recommendedFps);
    m_fpsSpin->setSuffix(QStringLiteral(" FPS"));
    connect(m_fpsSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int fps) {
        if (auto *scr = selectedScreen()) m_manager->setFpsLimit(scr->name(), fps);
    });

    auto *speedRow = new QHBoxLayout();
    m_speedSlider = new QSlider(Qt::Horizontal, detailInner);
    m_speedSlider->setRange(25, 200);
    m_speedSlider->setValue(100);
    m_speedValueLbl = new QLabel(QStringLiteral("100%"), detailInner);
    m_speedValueLbl->setFixedWidth(36);
    m_speedValueLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_speedValueLbl->setStyleSheet(QStringLiteral("color:#9aa1ad;"));
    connect(m_speedSlider, &QSlider::valueChanged, this, [this](int val) {
        m_speedValueLbl->setText(QString::number(val) + QLatin1Char('%'));
        if (auto *scr = selectedScreen()) m_manager->setPlaybackSpeed(scr->name(), val / 100.0);
    });
    speedRow->addWidget(m_speedSlider, 1);
    speedRow->addWidget(m_speedValueLbl);

    m_flipCheck = new QCheckBox(detailInner);
    connect(m_flipCheck, &QCheckBox::toggled, this, [this](bool flip) {
        if (auto *scr = selectedScreen()) m_manager->setFlipHorizontal(scr->name(), flip);
    });

    m_interactiveCheck = new QCheckBox(detailInner);
    m_interactiveCheck->setChecked(false);
    connect(m_interactiveCheck, &QCheckBox::toggled, this, [this](bool interactive) {
        if (m_trayInteractiveAct) {
            const QSignalBlocker blk(m_trayInteractiveAct);
            m_trayInteractiveAct->setChecked(interactive);
        }
        if (auto *scr = selectedScreen()) m_manager->setInteractive(scr->name(), interactive);
    });

    m_muteCheck = new QCheckBox(detailInner);
    m_muteCheck->setChecked(false);
    connect(m_muteCheck, &QCheckBox::toggled, this, [this](bool muted) {
        if (auto *scr = selectedScreen()) m_manager->setMuted(scr->name(), muted);
    });

    auto *volRow = new QHBoxLayout();
    m_volumeSlider = new QSlider(Qt::Horizontal, detailInner);
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(50);
    m_volValueLbl = new QLabel(QStringLiteral("50"), detailInner);
    m_volValueLbl->setFixedWidth(36);
    m_volValueLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_volValueLbl->setStyleSheet(QStringLiteral("color:#9aa1ad;"));
    connect(m_volumeSlider, &QSlider::valueChanged, this, [this](int vol) {
        m_volValueLbl->setText(QString::number(vol));
        if (auto *scr = selectedScreen()) m_manager->setVolume(scr->name(), vol);
    });
    volRow->addWidget(m_volumeSlider, 1);
    volRow->addWidget(m_volValueLbl);

    m_scaleRowLbl = new QLabel(detailInner);
    m_backendRowLbl = new QLabel(detailInner);
    m_fpsRowLbl = new QLabel(detailInner);
    m_speedRowLbl = new QLabel(detailInner);
    m_volRowLbl = new QLabel(detailInner);
    for (QLabel *rl : {m_scaleRowLbl, m_backendRowLbl, m_fpsRowLbl, m_speedRowLbl, m_volRowLbl}) {
        rl->setStyleSheet(QStringLiteral("color:#9aa1ad;"));
        rl->setMinimumWidth(92);
    }

    propForm->addRow(m_scaleRowLbl, m_scaleCombo);
    propForm->addRow(m_backendRowLbl, m_backendCombo);
    propForm->addRow(m_fpsRowLbl, m_fpsSpin);
    propForm->addRow(m_speedRowLbl, speedRow);
    propForm->addRow(m_volRowLbl, volRow);
    propForm->addRow(m_flipCheck);
    propForm->addRow(m_interactiveCheck);
    propForm->addRow(m_muteCheck);
    dLayout->addLayout(propForm);

    // Dynamic Customizable Wallpaper Properties (from project.json)
    m_customPropsSectionLbl = makeSectionTitle(QStringLiteral("Customizable Options"), detailInner);
    m_customPropsSectionLbl->hide();
    dLayout->addWidget(m_customPropsSectionLbl);

    m_customPropsWidget = new QWidget(detailInner);
    m_customPropsLayout = new QFormLayout(m_customPropsWidget);
    m_customPropsLayout->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_customPropsLayout->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_customPropsLayout->setContentsMargins(0, 4, 0, 4);
    m_customPropsLayout->setSpacing(7);
    m_customPropsWidget->hide();
    dLayout->addWidget(m_customPropsWidget);

    auto *presetBtns = new QHBoxLayout();
    presetBtns->setSpacing(6);
    m_copyJsonBtn = new QPushButton(L("prop.copy_json"), detailInner);
    m_copyJsonBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_copyJsonBtn->setIcon(UiIcons::icon(UiIcons::Name::Copy, ghostInk, 14));
    m_copyJsonBtn->setIconSize(QSize(14, 14));
    m_resetPropsBtn = new QPushButton(detailInner);
    m_resetPropsBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_resetPropsBtn->setIcon(UiIcons::icon(UiIcons::Name::Reset, ghostInk, 14));
    m_resetPropsBtn->setIconSize(QSize(14, 14));
    connect(m_copyJsonBtn, &QPushButton::clicked, this, &MainWindow::onCopyPropertiesJson);
    connect(m_resetPropsBtn, &QPushButton::clicked, this, &MainWindow::onResetCustomProperties);
    m_copyJsonBtn->hide();
    m_resetPropsBtn->hide();
    presetBtns->addWidget(m_copyJsonBtn);
    presetBtns->addWidget(m_resetPropsBtn);
    dLayout->addLayout(presetBtns);

    dLayout->addStretch(1);

    // Bottom Playback Controls
    auto *playStrip = new QHBoxLayout();
    playStrip->setSpacing(6);
    m_pauseBtn = new QPushButton(detailInner);
    m_pauseBtn->setIcon(UiIcons::icon(UiIcons::Name::Pause, ghostInk, 14));
    m_pauseBtn->setIconSize(QSize(14, 14));
    connect(m_pauseBtn, &QPushButton::clicked, this, &MainWindow::onTogglePauseAll);

    m_stopBtn = new QPushButton(detailInner);
    m_stopBtn->setObjectName(QStringLiteral("DangerBtn"));
    m_stopBtn->setIcon(UiIcons::icon(UiIcons::Name::Stop, QColor(0xf2, 0x8b, 0x95), 14));
    m_stopBtn->setIconSize(QSize(14, 14));
    connect(m_stopBtn, &QPushButton::clicked, this, &MainWindow::onStopScreenClicked);

    playStrip->addWidget(m_pauseBtn);
    playStrip->addWidget(m_stopBtn);
    dLayout->addLayout(playStrip);

    detailScroll->setWidget(detailInner);
    auto *detailWrap = new QVBoxLayout(detailFrame);
    detailWrap->setContentsMargins(0, 0, 0, 0);
    detailWrap->addWidget(detailScroll);
    bodyLayout->addWidget(detailFrame);

    m_mainStack->addWidget(libraryPage);

    // --- Page 1: Discover (Curated Horizontal Shelves) ---
    m_discoverBrowser = new DiscoverBrowser(m_mainStack);
    connect(m_discoverBrowser, &DiscoverBrowser::statusMessage, this, [this](const QString &msg) {
        statusBar()->showMessage(msg, 7000);
    });
    connect(m_discoverBrowser, &DiscoverBrowser::seeMoreRequested, this, [this](const WorkshopQuery &q) {
        switchPage(3);
        m_workshopBrowser->applyExternalFilter(q);
    });
    connect(m_discoverBrowser, &DiscoverBrowser::applyInstalledRequested, this, [this](const QString &wsId) {
        for (const auto &it : m_allItems) {
            if (it.id == wsId) {
                onCardClicked(it);
                onApplyClicked();
                return;
            }
        }
    });
    m_mainStack->addWidget(m_discoverBrowser);

    // --- Page 2: Native Steam Workshop Gallery ---
    m_workshopBrowser = new WorkshopBrowser(m_mainStack);
    connect(m_workshopBrowser, &WorkshopBrowser::statusMessage, this, [this](const QString &msg) {
        statusBar()->showMessage(msg, 7000);
    });
    connect(m_workshopBrowser, &WorkshopBrowser::applyInstalledRequested, this, [this](const QString &wsId) {
        for (const auto &it : m_allItems) {
            if (it.id == wsId) {
                onCardClicked(it);
                onApplyClicked();
                return;
            }
        }
    });
    m_mainStack->addWidget(m_workshopBrowser);

    rootLayout->addWidget(m_mainStack, 1);

    // ================= BOTTOM PLAYLIST BAR =================
    m_playlistBar = new PlaylistBar(m_manager, this);
    connect(m_playlistBar, &PlaylistBar::addSelectedRequested, this, [this]() {
        if (m_selectedItem.isValid()) {
            m_playlistBar->addItem(m_selectedItem);
            statusBar()->showMessage(L("pl.added_status").arg(m_selectedItem.title), 4000);
        }
    });
    connect(m_playlistBar, &PlaylistBar::itemActivated, this, [this](const WallpaperItem &item) {
        onCardClicked(item);
        onApplyClicked();
    });
    rootLayout->addWidget(m_playlistBar);

    setCentralWidget(central);
    statusBar()->showMessage(QStringLiteral("Wayloom %1 — %2")
                                 .arg(QCoreApplication::applicationVersion(), L("status.ready")));
}

void MainWindow::openDiscoverTab() {
    switchPage(2);
}

void MainWindow::openWorkshopTab() {
    switchPage(3);
}

void MainWindow::openMonitorDialog() {
    const QString curName = m_screenCombo ? m_screenCombo->currentData().toString() : QString();
    MonitorDialog dlg(m_manager, curName, this);
    connect(&dlg, &MonitorDialog::screenChosen, this, [this](const QString &scrName) {
        if (!m_screenCombo || scrName.isEmpty()) return;
        const int idx = m_screenCombo->findData(scrName);
        if (idx >= 0) {
            m_screenCombo->setCurrentIndex(idx);
        }
        if (m_playlistBar) {
            m_playlistBar->setActiveScreenName(scrName);
        }
        syncInspectorToActiveWallpaper();
    });
    dlg.exec();
    // Refresh screen controls in case mute or profile changed inside dialog
    populateScreens();
    syncInspectorToActiveWallpaper();
}

bool MainWindow::selectWallpaperById(const QString &id) {
    for (const WallpaperItem &item : m_allItems) {
        if (item.id == id) {
            onCardClicked(item);
            return true;
        }
    }
    return false;
}

void MainWindow::scrollInspectorToBottom() {
    if (m_detailScroll && m_detailScroll->verticalScrollBar()) {
        m_detailScroll->verticalScrollBar()->setValue(m_detailScroll->verticalScrollBar()->maximum());
    }
}

void MainWindow::switchPage(int pageIndex) {
    m_currentTab = pageIndex;
    auto setActive = [](QPushButton *btn, bool active) {
        if (!btn) return;
        btn->setProperty("active", active);
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
    };
    setActive(m_installedTabBtn, pageIndex == 0);
    setActive(m_favoritesTabBtn, pageIndex == 1);
    setActive(m_discoverTabBtn, pageIndex == 2);
    setActive(m_workshopTabBtn, pageIndex == 3);

    if (pageIndex == 2) {
        m_mainStack->setCurrentIndex(1);
        QTimer::singleShot(0, m_discoverBrowser, &DiscoverBrowser::ensureLoaded);
    } else if (pageIndex == 3) {
        m_mainStack->setCurrentIndex(2);
        // Defer network fetch by 1 event-loop tick so the tab switch & loading bar paint immediately
        QTimer::singleShot(0, m_workshopBrowser, &WorkshopBrowser::ensureLoaded);
    } else {
        m_mainStack->setCurrentIndex(0);
        rebuildGrid();
    }
}

void MainWindow::retranslateUi() {
    setWindowTitle(QStringLiteral("Wayloom %1 — %2")
                       .arg(QCoreApplication::applicationVersion(), L("app.subtitle")));
    updateTabCounts();
    if (m_discoverTabBtn) m_discoverTabBtn->setText(L("nav.discover"));
    m_workshopTabBtn->setText(L("nav.workshop"));
    m_toggleFilterBtn->setText(L("btn.filters"));
    m_sortDirBtn->setToolTip(L("lbl.sort_dir"));
    m_screenLabel->setText(L("lbl.screen"));
    if (m_monitorsBtn) m_monitorsBtn->setText(L("btn.monitors"));
    m_addFolderBtn->setText(L("btn.add_folder"));
    m_refreshBtn->setText(L("btn.refresh"));
    m_settingsBtn->setText(L("btn.settings"));

    m_searchEdit->setPlaceholderText(L("lbl.search"));
    m_resetFiltersBtn->setText(L("btn.reset_filters"));
    m_sortCombo->setItemText(0, L("sort.title"));
    m_sortCombo->setItemText(1, L("sort.favorites"));
    m_sortCombo->setItemText(2, L("sort.size"));
    m_sortCombo->setItemText(3, L("sort.subscribed"));
    m_sortCombo->setItemText(4, L("sort.updated"));
    m_sortCombo->setItemText(5, L("sort.type"));

    m_ageSectionLbl->setText(LU("sec.age_rating"));
    m_rateEveryoneCheck->setText(L("age.everyone"));
    m_rateQuestionableCheck->setText(L("age.questionable"));
    m_rateMatureCheck->setText(L("age.mature"));
    if (m_ageOverrideLbl) m_ageOverrideLbl->setText(L("prop.age_override"));
    if (m_markEveryoneBtn) {
        m_markEveryoneBtn->setText(L("age.everyone"));
        m_markEveryoneBtn->setToolTip(L("age.everyone"));
    }
    if (m_markQuestionableBtn) {
        m_markQuestionableBtn->setText(QStringLiteral("13+"));
        m_markQuestionableBtn->setToolTip(L("age.questionable"));
    }
    if (m_markMatureBtn) {
        m_markMatureBtn->setText(QStringLiteral("18+"));
        m_markMatureBtn->setToolTip(L("age.mature"));
    }
    if (m_resetAgeBtn) {
        m_resetAgeBtn->setText(L("ctx.age_reset"));
        m_resetAgeBtn->setToolTip(L("ctx.age_reset"));
    }

    m_typeSectionLbl->setText(LU("sec.type"));
    m_typeSceneCheck->setText(L("type.scene"));
    m_typeVideoCheck->setText(L("type.video"));
    m_typeWebCheck->setText(L("type.web"));
    m_typeAppCheck->setText(L("type.app"));

    m_srcSectionLbl->setText(LU("sec.source"));
    m_srcWorkshopCheck->setText(L("src.workshop"));
    m_srcDefaultCheck->setText(L("src.default"));
    m_srcLocalCheck->setText(L("src.local"));

    m_tagsSectionLbl->setText(LU("sec.tags"));
    if (m_tagsAllBtn) m_tagsAllBtn->setText(L("btn.tags_all"));
    if (m_tagsClearBtn) m_tagsClearBtn->setText(L("btn.tags_clear"));
    m_propsSectionLbl->setText(LU("sec.properties"));
    m_customPropsSectionLbl->setText(LU("sec.custom_props"));

    m_scaleRowLbl->setText(L("prop.scaling"));
    m_backendRowLbl->setText(L("prop.backend"));
    m_fpsRowLbl->setText(L("prop.fps"));
    m_speedRowLbl->setText(L("prop.speed"));
    m_volRowLbl->setText(L("prop.volume"));

    m_scaleCombo->setItemText(0, L("scale.fill"));
    m_scaleCombo->setItemText(1, L("scale.fit"));
    m_scaleCombo->setItemText(2, L("scale.stretch"));

    m_backendCombo->setItemText(0, L("engine.auto"));
    m_backendCombo->setItemText(1, L("engine.native_mpv"));
    m_backendCombo->setItemText(2, L("engine.native_web"));
    m_backendCombo->setItemText(3, L("engine.proton"));
    m_backendCombo->setItemText(4, L("engine.native_scene"));
    if (m_copyJsonBtn) m_copyJsonBtn->setText(L("prop.copy_json"));

    m_applyBtn->setText(L("btn.apply"));
    m_favBtn->setText(L("btn.fav_add"));
    m_openDirBtn->setText(L("btn.open_dir"));
    if (m_hotkeyBtn) m_hotkeyBtn->setText(L("ctx.assign_hotkey"));
    m_flipCheck->setText(L("prop.flip"));
    if (m_interactiveCheck) m_interactiveCheck->setText(L("prop.interactive"));
    m_muteCheck->setText(L("prop.mute"));
    m_resetPropsBtn->setText(L("prop.reset_props"));
    m_pauseBtn->setText(m_allPaused ? L("btn.resume") : L("btn.pause"));
    m_pauseBtn->setIcon(UiIcons::icon(
        m_allPaused ? UiIcons::Name::Play : UiIcons::Name::Pause, QColor(0xc8, 0xd0, 0xdc), 14));
    m_stopBtn->setText(L("btn.stop_screen"));

    if (m_trayShowAct) m_trayShowAct->setText(L("tray.show"));
    if (m_trayInteractiveAct) m_trayInteractiveAct->setText(L("tray.interactive"));
    if (m_trayNextAct) m_trayNextAct->setText(L("tray.next"));
    if (m_trayPauseAct) m_trayPauseAct->setText(L("tray.pause"));
    if (m_trayStopAct) m_trayStopAct->setText(L("tray.stop"));
    if (m_trayQuitAct) m_trayQuitAct->setText(L("tray.quit"));

    if (m_selectedItem.isValid()) {
        updateInspector(m_selectedItem);
    }
    if (!m_allItems.isEmpty()) {
        rebuildTagFilters();
    }
    if (m_playlistBar) m_playlistBar->retranslateUi();
    if (m_discoverBrowser) m_discoverBrowser->retranslateUi();
    if (m_workshopBrowser) m_workshopBrowser->retranslateUi();
    refreshHotkeyBadges();
}

void MainWindow::setupWorkshopWatcher() {
    m_workshopWatcher = new QFileSystemWatcher(this);
    for (const QString &lib : WorkshopScanner::discoverSteamLibraries()) {
        const QString wsDir = lib + QStringLiteral("/steamapps/workshop/content/431960");
        if (QFileInfo::exists(wsDir)) {
            m_workshopWatcher->addPath(wsDir);
        }
    }
    connect(m_workshopWatcher, &QFileSystemWatcher::directoryChanged, this, [this]() {
        // Debounce slightly while Steam finishes writing project.json
        QTimer::singleShot(1500, this, [this]() {
            refreshLibrary();
            scheduleWorkshopRatingSync(false);
        });
    });
}

void MainWindow::setupTrayIcon() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }

    m_trayIcon = new QSystemTrayIcon(this);
    m_trayIcon->setIcon(QIcon(QStringLiteral(":/icons/wayloom.png")));
    m_trayIcon->setToolTip(QStringLiteral("Wayloom — Hybrid Wayland Wallpaper Player"));

    auto *menu = new QMenu(this);
    m_trayShowAct = menu->addAction(L("tray.show"));
    connect(m_trayShowAct, &QAction::triggered, this, [this]() {
        syncInspectorToActiveWallpaper();
        showNormal();
        raise();
        activateWindow();
    });

    m_trayInteractiveAct = menu->addAction(L("tray.interactive"));
    m_trayInteractiveAct->setCheckable(true);
    m_trayInteractiveAct->setChecked(m_interactiveCheck && m_interactiveCheck->isChecked());
    connect(m_trayInteractiveAct, &QAction::toggled, this, [this](bool interactive) {
        if (m_interactiveCheck) {
            const QSignalBlocker blk(m_interactiveCheck);
            m_interactiveCheck->setChecked(interactive);
        }
        if (auto *scr = selectedScreen()) m_manager->setInteractive(scr->name(), interactive);
    });

    m_trayNextAct = menu->addAction(L("tray.next"));
    connect(m_trayNextAct, &QAction::triggered, this, [this]() {
        const QString scr = m_screenCombo ? m_screenCombo->currentData().toString() : QString();
        m_manager->nextPlaylistItem(scr);
    });

    m_trayPauseAct = menu->addAction(L("tray.pause"));
    connect(m_trayPauseAct, &QAction::triggered, this, &MainWindow::onTogglePauseAll);

    m_trayStopAct = menu->addAction(L("tray.stop"));
    connect(m_trayStopAct, &QAction::triggered, this, [this]() {
        m_manager->clearAllSavedWallpapers();
        statusBar()->showMessage(L("msg.stopped_all"));
    });

    menu->addSeparator();
    m_trayQuitAct = menu->addAction(L("tray.quit"));
    connect(m_trayQuitAct, &QAction::triggered, qApp, [this]() {
        m_manager->flushPendingSave();
        m_manager->stopAll();
        qApp->quit();
    });

    m_trayIcon->setContextMenu(menu);
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            if (isVisible()) hide();
            else { syncInspectorToActiveWallpaper(); showNormal(); raise(); activateWindow(); }
        }
    });
    m_trayIcon->show();
}

void MainWindow::populateScreens() {
    const QString prev = m_screenCombo->currentData().toString();
    m_screenCombo->clear();

    for (QScreen *s : QGuiApplication::screens()) {
        const QSize phys = WallpaperManager::physicalResolutionForScreen(s);
        const QString label = QStringLiteral("%1 (%2x%3)")
                                  .arg(s->name())
                                  .arg(phys.width())
                                  .arg(phys.height());
        m_screenCombo->addItem(label, s->name());
    }

    if (!prev.isEmpty()) {
        int idx = m_screenCombo->findData(prev);
        if (idx >= 0) m_screenCombo->setCurrentIndex(idx);
    }
    if (m_playlistBar) {
        m_playlistBar->setActiveScreenName(m_screenCombo->currentData().toString());
    }
    if (m_manager) {
        m_manager->setPreferredScreenName(m_screenCombo->currentData().toString());
    }

    // Sync standard screen controls from saved config for active screen
    const QString scrName = m_screenCombo->currentData().toString();
    if (m_manager && m_manager->config().screens.contains(scrName)) {
        const ScreenWallpaperConfig &sc = m_manager->config().screens.value(scrName);
        QSignalBlocker b1(m_scaleCombo), b2(m_backendCombo), b3(m_fpsSpin),
                       b4(m_speedSlider), b5(m_flipCheck), b6(m_muteCheck), b7(m_volumeSlider),
                       b8(m_interactiveCheck);
        int sIdx = m_scaleCombo->findData(static_cast<int>(sc.scaleMode));
        if (sIdx >= 0) m_scaleCombo->setCurrentIndex(sIdx);
        int bIdx = m_backendCombo->findData(static_cast<int>(sc.backendMode));
        if (bIdx >= 0) m_backendCombo->setCurrentIndex(bIdx);
        m_fpsSpin->setValue(qBound(m_fpsSpin->minimum(), sc.fpsLimit, m_fpsSpin->maximum()));
        const int sp = qBound(25, qRound(sc.playbackSpeed * 100.0), 200);
        m_speedSlider->setValue(sp);
        m_speedValueLbl->setText(QString::number(sp) + QLatin1Char('%'));
        m_flipCheck->setChecked(sc.flipHorizontal);
        if (m_interactiveCheck) m_interactiveCheck->setChecked(sc.interactive);
        if (m_trayInteractiveAct) {
            const QSignalBlocker tb(m_trayInteractiveAct);
            m_trayInteractiveAct->setChecked(sc.interactive);
        }
        m_muteCheck->setChecked(sc.muted);
        const int vol = qBound(0, sc.volume, 100);
        m_volumeSlider->setValue(vol);
        if (m_volValueLbl) m_volValueLbl->setText(QString::number(vol));
    }
}

void MainWindow::loadFilterUiFromConfig() {
    m_loadingFilters = true;
    const QSignalBlocker b1(m_rateEveryoneCheck), b2(m_rateQuestionableCheck), b3(m_rateMatureCheck),
        b4(m_typeSceneCheck), b5(m_typeVideoCheck), b6(m_typeWebCheck), b7(m_typeAppCheck),
        b8(m_srcWorkshopCheck), b9(m_srcDefaultCheck), b10(m_srcLocalCheck), b11(m_sortCombo);
    const auto &f = m_manager->config().filters;
    m_rateEveryoneCheck->setChecked(f.showEveryone);
    m_rateQuestionableCheck->setChecked(f.showQuestionable);
    m_rateMatureCheck->setChecked(f.showMature);
    m_typeSceneCheck->setChecked(f.showScene);
    m_typeVideoCheck->setChecked(f.showVideo);
    m_typeWebCheck->setChecked(f.showWeb);
    m_typeAppCheck->setChecked(f.showApplication);
    m_srcWorkshopCheck->setChecked(f.showWorkshop);
    m_srcDefaultCheck->setChecked(f.showDefault);
    m_srcLocalCheck->setChecked(f.showLocal);
    int sortIdx = m_sortCombo->findData(f.sortBy);
    if (sortIdx >= 0) m_sortCombo->setCurrentIndex(sortIdx);
    m_sortAscending = f.sortAscending;
    m_sortDirBtn->setIcon(UiIcons::icon(
        m_sortAscending ? UiIcons::Name::SortAsc : UiIcons::Name::SortDesc, QColor(0xc8, 0xd0, 0xdc), 14));
    m_loadingFilters = false;
}

void MainWindow::saveFilterUiToConfig() {
    if (m_loadingFilters) return;
    auto &f = m_manager->config().filters;
    f.showEveryone = m_rateEveryoneCheck->isChecked();
    f.showQuestionable = m_rateQuestionableCheck->isChecked();
    f.showMature = m_rateMatureCheck->isChecked();
    f.showScene = m_typeSceneCheck->isChecked();
    f.showVideo = m_typeVideoCheck->isChecked();
    f.showWeb = m_typeWebCheck->isChecked();
    f.showApplication = m_typeAppCheck->isChecked();
    f.showWorkshop = m_srcWorkshopCheck->isChecked();
    f.showDefault = m_srcDefaultCheck->isChecked();
    f.showLocal = m_srcLocalCheck->isChecked();
    f.sortBy = m_sortCombo->currentData().toString();
    f.sortAscending = m_sortAscending;
    m_manager->saveConfig();
}

void MainWindow::onFilterChanged() {
    if (m_loadingFilters) return;
    m_currentPage = 0;
    saveFilterUiToConfig();
    if (m_playlistBar) m_playlistBar->refreshThumbnails();
    rebuildGrid();
}

void MainWindow::applyAgeRatingOverride(WallpaperItem &item) const {
    if (!m_manager || !item.isValid()) return;
    const QString key = itemKey(item);
    const auto &overrides = m_manager->config().ageRatingOverrides;
    auto it = overrides.constFind(key);
    if (it != overrides.constEnd() && it.value() != AgeRating::Unknown) {
        item.ageRating = it.value();
        item.ageRatingOverridden = true;
    } else {
        item.ageRating = item.detectedAgeRating;
        item.ageRatingOverridden = false;
    }
}

void MainWindow::applyAgeRatingOverrides(QVector<WallpaperItem> &items) const {
    for (WallpaperItem &it : items) {
        applyAgeRatingOverride(it);
    }
}

bool MainWindow::isItemAllowedByAgeFilter(const WallpaperItem &item) const {
    switch (item.ageRating) {
    case AgeRating::Everyone:     return m_rateEveryoneCheck && m_rateEveryoneCheck->isChecked();
    case AgeRating::Questionable: return m_rateQuestionableCheck && m_rateQuestionableCheck->isChecked();
    case AgeRating::Mature:       return m_rateMatureCheck && m_rateMatureCheck->isChecked();
    case AgeRating::Unknown:      return m_rateMatureCheck && m_rateMatureCheck->isChecked();
    }
    return false;
}

void MainWindow::onSetAgeRatingOverride(const WallpaperItem &item, int ratingOverride) {
    if (!m_manager || !item.isValid()) return;
    const WallpaperItem itemCopy = item;
    const QString key = itemKey(itemCopy);
    auto &overrides = m_manager->config().ageRatingOverrides;

    if (ratingOverride < 0) {
        overrides.remove(key);
    } else {
        const AgeRating chosen = static_cast<AgeRating>(ratingOverride);
        if (chosen == AgeRating::Unknown) {
            overrides.remove(key);
        } else {
            overrides.insert(key, chosen);
        }
    }
    m_manager->saveConfig();
    if (!m_manager->hotkeyForWallpaper(key).id.isEmpty()) {
        m_manager->syncHotkeys();
    }

    WallpaperItem updated = itemCopy;
    for (WallpaperItem &it : m_allItems) {
        if (itemKey(it) == key) {
            applyAgeRatingOverride(it);
            updated = it;
            break;
        }
    }
    applyAgeRatingOverride(updated);

    if (m_selectedItem.isValid() && itemKey(m_selectedItem) == key) {
        m_selectedItem = updated;
    }

    if (m_playlistBar) {
        m_playlistBar->setLibraryItems(m_allItems);
    }
    rebuildGrid();

    if (m_selectedItem.isValid() && itemKey(m_selectedItem) == key && isItemAllowedByAgeFilter(m_selectedItem)) {
        updateInspector(m_selectedItem);
    }

    auto ratingLabel = [](AgeRating r) -> QString {
        switch (r) {
        case AgeRating::Everyone:     return L("age.everyone");
        case AgeRating::Questionable: return L("age.questionable");
        case AgeRating::Mature:       return L("age.mature");
        case AgeRating::Unknown:      return L("age.unknown");
        }
        return L("age.unknown");
    };
    if (ratingOverride < 0) {
        statusBar()->showMessage(L("msg.age_override_reset").arg(updated.title, ratingLabel(updated.ageRating)), 5000);
    } else {
        statusBar()->showMessage(L("msg.age_override_set").arg(updated.title, ratingLabel(updated.ageRating)), 5000);
    }
}

void MainWindow::onResetFilters() {
    m_loadingFilters = true;
    m_currentPage = 0;
    {
        const QSignalBlocker bs(m_searchEdit), bc(m_sortCombo);
        m_searchEdit->clear();
        m_sortCombo->setCurrentIndex(0);
    }
    m_sortAscending = true;
    m_sortDirBtn->setIcon(UiIcons::icon(UiIcons::Name::SortAsc, QColor(0xc8, 0xd0, 0xdc), 14));
    m_rateEveryoneCheck->setChecked(true);
    m_rateQuestionableCheck->setChecked(true);
    m_rateMatureCheck->setChecked(false);
    m_typeSceneCheck->setChecked(true);
    m_typeVideoCheck->setChecked(true);
    m_typeWebCheck->setChecked(true);
    m_typeAppCheck->setChecked(true);
    m_srcWorkshopCheck->setChecked(true);
    m_srcDefaultCheck->setChecked(true);
    m_srcLocalCheck->setChecked(true);
    m_selectedTags.clear();
    for (QCheckBox *cb : m_tagChecks) {
        const QSignalBlocker bcb(cb);
        cb->setChecked(false);
    }
    m_loadingFilters = false;
    saveFilterUiToConfig();
    if (m_playlistBar) m_playlistBar->refreshThumbnails();
    rebuildGrid();
}

void MainWindow::rebuildTagFilters() {
    for (QCheckBox *cb : m_tagChecks) {
        m_tagsLayout->removeWidget(cb);
        cb->deleteLater();
    }
    m_tagChecks.clear();

    QMap<QString, int> tagCounts;
    for (const WallpaperItem &item : m_allItems) {
        if (item.tags.isEmpty()) {
            tagCounts[QStringLiteral("Unspecified")] += 1;
        } else {
            QSet<QString> seenOnItem;
            for (const QString &t : item.tags) {
                const QString norm = (t.compare(QStringLiteral("Unspecified"), Qt::CaseInsensitive) == 0)
                                         ? QStringLiteral("Unspecified")
                                         : t;
                if (!seenOnItem.contains(norm)) {
                    seenOnItem.insert(norm);
                    tagCounts[norm] += 1;
                }
            }
        }
    }

    QVector<QPair<QString, int>> sortedTags;
    for (auto it = tagCounts.begin(); it != tagCounts.end(); ++it) {
        sortedTags.append({it.key(), it.value()});
    }
    std::sort(sortedTags.begin(), sortedTags.end(), [](const auto &a, const auto &b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
    });

    for (const auto &pair : sortedTags) {
        const QString display = I18n::instance().translateTag(pair.first);
        auto *cb = new QCheckBox(QStringLiteral("%1 (%2)").arg(display).arg(pair.second), m_filterPanel);
        cb->setProperty("tagName", pair.first);
        cb->setChecked(m_selectedTags.contains(pair.first));
        const QString tagName = pair.first;
        connect(cb, &QCheckBox::toggled, this, [this, tagName](bool checked) {
            if (checked) m_selectedTags.insert(tagName);
            else m_selectedTags.remove(tagName);
            m_currentPage = 0;
            rebuildGrid();
        });
        m_tagsLayout->addWidget(cb);
        m_tagChecks.append(cb);
    }
}

void MainWindow::updateTabCounts() {
    int favCount = 0;
    for (const WallpaperItem &item : m_allItems) {
        if (m_manager->config().favorites.contains(itemKey(item))) ++favCount;
    }
    m_installedTabBtn->setText(QStringLiteral("%1 (%2)").arg(L("nav.installed")).arg(m_allItems.size()));
    m_favoritesTabBtn->setText(QStringLiteral("%1 (%2)").arg(L("nav.favorites")).arg(favCount));
}

void MainWindow::refreshLibrary() {
    WorkshopScanner scanner;
    m_allItems = scanner.scanAll(m_manager->config().customDirs);
    applyAgeRatingOverrides(m_allItems);
    rebuildTagFilters();
    updateTabCounts();
    if (m_playlistBar) m_playlistBar->setLibraryItems(m_allItems);
    QSet<QString> ids;
    for (const auto &it : m_allItems) ids.insert(it.id);
    if (m_discoverBrowser) m_discoverBrowser->setInstalledIds(ids);
    if (m_workshopBrowser) m_workshopBrowser->setInstalledIds(ids);
    rebuildGrid();
}

void MainWindow::scheduleWorkshopRatingSync(bool forceFullRefresh) {
    if (qEnvironmentVariableIntValue("WAYLOOM_DISABLE_NET_SYNC") > 0) {
        return;
    }
    QStringList allWorkshopIds;
    allWorkshopIds.reserve(m_allItems.size());
    for (const WallpaperItem &it : m_allItems) {
        if (it.source == WallpaperSource::SteamWorkshop && !it.id.isEmpty()) {
            bool digits = true;
            for (const QChar c : it.id) {
                if (!c.isDigit()) { digits = false; break; }
            }
            if (digits) {
                allWorkshopIds.append(it.id);
            }
        }
    }
    if (allWorkshopIds.isEmpty()) {
        return;
    }

    qint64 lastSyncUtc = 0;
    QSet<QString> checkedIds;
    WorkshopScanner::loadWorkshopRatingsCache(&lastSyncUtc, &checkedIds);
    const qint64 nowUtc = QDateTime::currentSecsSinceEpoch();
    const bool ttlExpired = (lastSyncUtc <= 0 || (nowUtc - lastSyncUtc) >= 86400);

    QStringList toFetch;
    if (forceFullRefresh || ttlExpired) {
        toFetch = allWorkshopIds;
    } else {
        for (const QString &id : allWorkshopIds) {
            if (!checkedIds.contains(id)) {
                toFetch.append(id);
            }
        }
    }
    if (toFetch.isEmpty()) {
        return;
    }

    if (!m_ratingSyncClient) {
        m_ratingSyncClient = new WorkshopApiClient(this);
        connect(m_ratingSyncClient, &WorkshopApiClient::publishedFileRatingsFetched,
                this, &MainWindow::onWorkshopRatingsSynced);
    }
    m_ratingSyncClient->fetchPublishedFileRatings(toFetch);
}

void MainWindow::onWorkshopRatingsSynced(const QHash<QString, AgeRating> &fetched,
                                         const QSet<QString> &checkedIds,
                                         bool complete) {
    qint64 prevSyncUtc = 0;
    QSet<QString> mergedChecked;
    QHash<QString, AgeRating> merged = WorkshopScanner::loadWorkshopRatingsCache(&prevSyncUtc, &mergedChecked);
    for (const QString &cid : checkedIds) {
        mergedChecked.insert(cid);
    }
    for (auto it = fetched.constBegin(); it != fetched.constEnd(); ++it) {
        if (it.value() != AgeRating::Unknown) {
            merged.insert(it.key(), it.value());
        }
    }
    const qint64 newSyncUtc = complete ? QDateTime::currentSecsSinceEpoch() : prevSyncUtc;
    WorkshopScanner::saveWorkshopRatingsCache(merged, mergedChecked, newSyncUtc);

    bool anyChanged = false;
    bool selectedChanged = false;
    const QString selKey = m_selectedItem.isValid() ? itemKey(m_selectedItem) : QString();

    for (WallpaperItem &it : m_allItems) {
        if (it.source != WallpaperSource::SteamWorkshop) {
            continue;
        }
        const auto srIt = fetched.constFind(it.id);
        if (srIt == fetched.constEnd() || srIt.value() == AgeRating::Unknown) {
            continue;
        }
        if (it.detectedAgeRating != srIt.value()) {
            it.detectedAgeRating = srIt.value();
            applyAgeRatingOverride(it);
            anyChanged = true;
            if (!selKey.isEmpty() && itemKey(it) == selKey) {
                m_selectedItem = it;
                selectedChanged = true;
            }
        }
    }

    if (!anyChanged) {
        return;
    }

    if (m_playlistBar) {
        m_playlistBar->setLibraryItems(m_allItems);
    }
    rebuildGrid();
    if (selectedChanged && m_selectedItem.isValid() && isItemAllowedByAgeFilter(m_selectedItem)) {
        updateInspector(m_selectedItem);
    } else if (!m_selectedItem.isValid()) {
        clearInspector();
    }
    if (m_manager) {
        m_manager->syncHotkeys();
    }
}

void MainWindow::rebuildGrid() {
    for (WallpaperCard *c : m_cards) {
        m_gridLayout->removeWidget(c);
        c->hide();
        c->setParent(nullptr);
        c->deleteLater();
    }
    m_cards.clear();
    m_gridLayout->removeWidget(m_emptyLabel);

    const QString query = m_searchEdit->text().trimmed();
    const bool favOnly = (m_currentTab == 1);

    QVector<WallpaperItem> filtered;
    for (const WallpaperItem &item : m_allItems) {
        if (favOnly && !m_manager->config().favorites.contains(itemKey(item))) continue;

        if (!isItemAllowedByAgeFilter(item)) continue;

        if (item.type == WallpaperType::Scene && !m_typeSceneCheck->isChecked()) continue;
        if (item.type == WallpaperType::Video && !m_typeVideoCheck->isChecked()) continue;
        if (item.type == WallpaperType::Web && !m_typeWebCheck->isChecked()) continue;
        if (item.type == WallpaperType::Application && !m_typeAppCheck->isChecked()) continue;

        if (item.source == WallpaperSource::SteamWorkshop && !m_srcWorkshopCheck->isChecked()) continue;
        if (item.source == WallpaperSource::DefaultPreset && !m_srcDefaultCheck->isChecked()) continue;
        if (item.source == WallpaperSource::LocalCustom && !m_srcLocalCheck->isChecked()) continue;

        if (!m_selectedTags.isEmpty()) {
            bool tagMatch = false;
            if (item.tags.isEmpty() && m_selectedTags.contains(QStringLiteral("Unspecified"))) {
                tagMatch = true;
            } else {
                for (const QString &t : item.tags) {
                    const QString norm = (t.compare(QStringLiteral("Unspecified"), Qt::CaseInsensitive) == 0)
                                             ? QStringLiteral("Unspecified")
                                             : t;
                    if (m_selectedTags.contains(norm)) { tagMatch = true; break; }
                }
            }
            if (!tagMatch) continue;
        }

        if (!query.isEmpty()) {
            bool match = item.title.contains(query, Qt::CaseInsensitive) ||
                         item.id.contains(query, Qt::CaseInsensitive);
            if (!match) {
                for (const QString &t : item.tags) {
                    if (t.contains(query, Qt::CaseInsensitive)) { match = true; break; }
                }
            }
            if (!match) continue;
        }

        filtered.append(item);
    }

    const QString sortKey = m_sortCombo->currentData().toString();
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    std::sort(filtered.begin(), filtered.end(), [&](const WallpaperItem &a, const WallpaperItem &b) {
        int cmp = 0;
        if (sortKey == QLatin1String("favorites")) {
            const bool fa = m_manager->config().favorites.contains(itemKey(a));
            const bool fb = m_manager->config().favorites.contains(itemKey(b));
            if (fa != fb) cmp = fa ? -1 : 1;
            else cmp = collator.compare(a.title, b.title);
        } else if (sortKey == QLatin1String("size")) {
            if (a.sizeBytes != b.sizeBytes) cmp = (a.sizeBytes > b.sizeBytes) ? -1 : 1;
            else cmp = collator.compare(a.title, b.title);
        } else if (sortKey == QLatin1String("subscribed")) {
            if (a.subscribedTime != b.subscribedTime) cmp = (a.subscribedTime > b.subscribedTime) ? -1 : 1;
            else cmp = collator.compare(a.title, b.title);
        } else if (sortKey == QLatin1String("updated")) {
            if (a.lastModified != b.lastModified) cmp = (a.lastModified > b.lastModified) ? -1 : 1;
            else cmp = collator.compare(a.title, b.title);
        } else if (sortKey == QLatin1String("type")) {
            if (a.type != b.type) cmp = (static_cast<int>(a.type) < static_cast<int>(b.type)) ? -1 : 1;
            else cmp = collator.compare(a.title, b.title);
        } else {
            cmp = collator.compare(a.title, b.title);
        }
        return m_sortAscending ? (cmp < 0) : (cmp > 0);
    });

    if (filtered.isEmpty()) {
        if (m_selectedItem.isValid() && !isItemAllowedByAgeFilter(m_selectedItem)) {
            clearInspector();
        }
        m_paginationBar->hide();
        QString emptyMsg;
        if (m_allItems.isEmpty()) {
            emptyMsg = L("empty.no_wallpapers");
        } else if (favOnly && m_manager->config().favorites.isEmpty()) {
            emptyMsg = L("empty.no_favorites");
        } else if (favOnly) {
            emptyMsg = L("empty.no_favorites_filtered");
        } else {
            emptyMsg = L("empty.filtered").arg(m_allItems.size());
        }
        m_emptyLabel->setText(emptyMsg);
        m_emptyLabel->show();
        m_gridLayout->setAlignment(Qt::AlignCenter);
        m_gridLayout->addWidget(m_emptyLabel, 0, 0, Qt::AlignCenter);
        return;
    }

    m_gridLayout->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_emptyLabel->hide();
    constexpr int kPageSize = 48;
    const int totalPages = qMax(1, (filtered.size() + kPageSize - 1) / kPageSize);
    m_currentPage = qBound(0, m_currentPage, totalPages - 1);
    const int startIdx = m_currentPage * kPageSize;
    const int endIdx = qMin(filtered.size(), startIdx + kPageSize);

    const int vpW = m_gridScroll->viewport()->width();
    const int filterW = m_filterPanel->maximumWidth();
    const int availW = qMax(360, (vpW > 200 ? vpW : width() - filterW - 342) - 36);
    m_lastViewportW = availW;
    constexpr int kSpacing = 10;
    const int sizeMode = m_manager ? qBound(0, m_manager->config().cardSizeMode, 2) : 1;
    const int targetW = (sizeMode == 0) ? 140 : (sizeMode == 2 ? 248 : 186);
    const int minTile = (sizeMode == 0) ? 116 : (sizeMode == 2 ? 204 : 148);
    const int maxTile = (sizeMode == 0) ? 168 : (sizeMode == 2 ? 310 : 236);
    const int cols = qMax(2, (availW + kSpacing) / targetW);
    const int tileSize = qBound(minTile, (availW - (cols - 1) * kSpacing) / cols, maxTile);

    for (int i = startIdx; i < endIdx; ++i) {
        const int localIdx = i - startIdx;
        const bool isFav = m_manager->config().favorites.contains(itemKey(filtered[i]));
        auto *card = new WallpaperCard(filtered[i], isFav, tileSize, m_gridContainer);
        const HotkeyBinding hk = m_manager->hotkeyForWallpaper(itemKey(filtered[i]));
        if (!hk.keySequence.isEmpty()) {
            card->setHotkeyText(HotkeyManager::formatForDisplay(hk.keySequence));
        }
        if (m_selectedItem.isValid() && itemKey(filtered[i]) == itemKey(m_selectedItem)) {
            card->setSelected(true);
        }
        connect(card, &WallpaperCard::clicked, this, &MainWindow::onCardClicked);
        connect(card, &WallpaperCard::doubleClicked, this, [this](const WallpaperItem &item) {
            onCardClicked(item);
            onApplyClicked();
        });
        connect(card, &WallpaperCard::addToPlaylistRequested, this, [this](const WallpaperItem &item) {
            m_playlistBar->addItem(item);
        });
        connect(card, &WallpaperCard::toggleFavoriteRequested, this, [this](const WallpaperItem &item) {
            onCardClicked(item);
            onToggleFavorite();
        });
        connect(card, &WallpaperCard::assignHotkeyRequested, this, &MainWindow::onAssignWallpaperHotkey);
        connect(card, &WallpaperCard::clearHotkeyRequested, this, &MainWindow::onClearWallpaperHotkey);
        connect(card, &WallpaperCard::openInWorkshopRequested, this, [this](const WallpaperItem &item) {
            bool allDigits = !item.id.isEmpty();
            for (const QChar c : item.id) {
                if (!c.isDigit()) { allDigits = false; break; }
            }
            if (allDigits) {
                openHostUrl(QUrl(QStringLiteral("steam://url/CommunityFilePage/") + item.id));
            }
        });
        connect(card, &WallpaperCard::findRelatedRequested, this, [this](const WallpaperItem &item) {
            WorkshopQuery q;
            q.sort = QStringLiteral("trend");
            if (!item.tags.isEmpty()) {
                q.categoryTag = item.tags.first();
            } else {
                q.searchText = item.title;
            }
            switchPage(3);
            m_workshopBrowser->applyExternalFilter(q);
        });
        connect(card, &WallpaperCard::playInWindowRequested, this, [this](const WallpaperItem &item) {
            m_manager->openWallpaperInWindow(item, currentScreenConfig());
        });
        connect(card, &WallpaperCard::openFolderRequested, this, [this](const WallpaperItem &item) {
            if (!item.dirPath.isEmpty()) openHostUrl(QUrl::fromLocalFile(item.dirPath));
        });
        connect(card, &WallpaperCard::cardSizeChanged, this, [this](int mode) {
            m_manager->config().cardSizeMode = qBound(0, mode, 2);
            m_manager->saveConfig();
            rebuildGrid();
        });
        connect(card, &WallpaperCard::ageRatingOverrideRequested, this, &MainWindow::onSetAgeRatingOverride);
        m_gridLayout->addWidget(card, localIdx / cols, localIdx % cols);
        m_cards.append(card);
    }

    // Never keep a hidden 18+/unrated item visible in the right inspector when 18+ is turned off
    if (m_selectedItem.isValid() && !isItemAllowedByAgeFilter(m_selectedItem)) {
        m_selectedItem = WallpaperItem{};
    }

    // Auto-select first item so detail panel is populated immediately
    if (!m_selectedItem.isValid() && !filtered.isEmpty()) {
        onCardClicked(filtered.first());
    } else if (!m_selectedItem.isValid()) {
        clearInspector();
    }

    // Rebuild pagination buttons
    while (QLayoutItem *child = m_paginationLayout->takeAt(0)) {
        if (child->widget()) child->widget()->deleteLater();
        delete child;
    }
    if (totalPages > 1) {
        m_paginationBar->show();
        auto addPageBtn = [&](const QString &text, int targetPage, bool active, bool enabled) {
            auto *b = new QPushButton(text, m_paginationBar);
            b->setFixedHeight(26);
            b->setMinimumWidth(28);
            b->setEnabled(enabled);
            if (active) b->setObjectName(QStringLiteral("PrimaryBtn"));
            else b->setObjectName(QStringLiteral("GhostBtn"));
            connect(b, &QPushButton::clicked, this, [this, targetPage]() {
                m_currentPage = targetPage;
                m_gridScroll->verticalScrollBar()->setValue(0);
                rebuildGrid();
            });
            m_paginationLayout->addWidget(b);
        };
        addPageBtn(QStringLiteral("«"), qMax(0, m_currentPage - 1), false, m_currentPage > 0);
        const int winStart = qMax(0, m_currentPage - 3);
        const int winEnd = qMin(totalPages - 1, m_currentPage + 3);
        for (int p = winStart; p <= winEnd; ++p) {
            addPageBtn(QString::number(p + 1), p, p == m_currentPage, true);
        }
        addPageBtn(QStringLiteral("»"), qMin(totalPages - 1, m_currentPage + 1), false, m_currentPage < totalPages - 1);
    } else {
        m_paginationBar->hide();
    }

    statusBar()->showMessage(QStringLiteral("%1 / %2 (%3 %4/%5)")
                                 .arg(filtered.size()).arg(m_allItems.size())
                                 .arg(L("lbl.page"))
                                 .arg(m_currentPage + 1).arg(totalPages));
}

void MainWindow::rebuildCustomPropertiesUi(const WallpaperItem &item) {
    while (m_customPropsLayout->rowCount() > 0) {
        m_customPropsLayout->removeRow(0);
    }

    if (item.properties.isEmpty()) {
        m_customPropsSectionLbl->hide();
        m_customPropsWidget->hide();
        m_resetPropsBtn->hide();
        m_copyJsonBtn->hide();
        return;
    }

    const QString key = itemKey(item);
    QJsonObject savedOverrides = m_manager->config().wallpaperProperties.value(key);

    // Sort properties by Wallpaper Engine's "order" (then "index", then key)
    struct PropEntry {
        QString key;
        QJsonObject def;
        int order = 999999;
        int index = 999999;
    };
    QVector<PropEntry> ordered;
    ordered.reserve(item.properties.size());
    for (auto it = item.properties.begin(); it != item.properties.end(); ++it) {
        if (!it.value().isObject()) continue;
        const QJsonObject def = it.value().toObject();
        PropEntry e;
        e.key = it.key();
        e.def = def;
        e.order = def.contains(QStringLiteral("order")) ? def.value(QStringLiteral("order")).toInt(999999) : 999999;
        e.index = def.contains(QStringLiteral("index")) ? def.value(QStringLiteral("index")).toInt(999999) : 999999;
        ordered.append(e);
    }
    std::sort(ordered.begin(), ordered.end(), [](const PropEntry &a, const PropEntry &b) {
        if (a.order != b.order) return a.order < b.order;
        if (a.index != b.index) return a.index < b.index;
        return a.key.compare(b.key, Qt::CaseInsensitive) < 0;
    });

    // Shared effective value map & conditional row trackers for dynamic visibility
    struct CondRow {
        QString condition;
        QWidget *labelWidget = nullptr;
        QWidget *fieldWidget = nullptr;
    };
    auto effectiveVals = std::make_shared<QJsonObject>();
    auto condRows = std::make_shared<QVector<CondRow>>();

    for (const PropEntry &pe : ordered) {
        const QJsonValue v = savedOverrides.contains(pe.key)
                                 ? savedOverrides.value(pe.key).toObject().value(QStringLiteral("value"))
                                 : pe.def.value(QStringLiteral("value"));
        effectiveVals->insert(pe.key, v);
    }

    auto refreshConditions = [effectiveVals, condRows]() {
        for (const CondRow &cr : *condRows) {
            const bool vis = evaluateWeCondition(cr.condition, *effectiveVals);
            if (cr.labelWidget) cr.labelWidget->setVisible(vis);
            if (cr.fieldWidget) cr.fieldWidget->setVisible(vis);
        }
    };

    int addedCount = 0;
    for (const PropEntry &pe : ordered) {
        const QString propKey = pe.key;
        const QJsonObject def = pe.def;
        const QString type = def.value(QStringLiteral("type")).toString().toLower();
        const QString rawText = def.value(QStringLiteral("text")).toString();
        const QString condition = def.value(QStringLiteral("condition")).toString().trimmed();

        QString plainLabel = rawText;
        plainLabel.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
        plainLabel.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
        plainLabel.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
        plainLabel.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
        plainLabel = plainLabel.trimmed();

        const bool isHeading = rawText.contains(QStringLiteral("<h1"), Qt::CaseInsensitive) ||
                               rawText.contains(QStringLiteral("<h2"), Qt::CaseInsensitive) ||
                               rawText.contains(QStringLiteral("<h3"), Qt::CaseInsensitive) ||
                               rawText.contains(QStringLiteral("<h4"), Qt::CaseInsensitive) ||
                               rawText.contains(QStringLiteral("<b>"), Qt::CaseInsensitive);

        if (type == QLatin1String("text")) {
            QWidget *rowW = nullptr;
            if (rawText.contains(QStringLiteral("<hr"), Qt::CaseInsensitive) && plainLabel.isEmpty()) {
                auto *line = new QFrame(m_customPropsWidget);
                line->setFrameShape(QFrame::HLine);
                line->setFrameShadow(QFrame::Plain);
                line->setFixedHeight(1);
                line->setStyleSheet(QStringLiteral("background:#263345; border:none; margin:4px 0;"));
                m_customPropsLayout->addRow(line);
                rowW = line;
            } else if (!plainLabel.isEmpty()) {
                auto *txtLbl = new QLabel(m_customPropsWidget);
                txtLbl->setTextFormat(Qt::RichText);
                txtLbl->setOpenExternalLinks(false);
                txtLbl->setWordWrap(true);
                txtLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
                txtLbl->setText(sanitizeWeRichText(rawText));
                txtLbl->setStyleSheet(QStringLiteral(
                    "color:#b4c6dc; font-size:11px; line-height:1.35; padding:2px 2px 4px 2px; background:transparent;"));
                m_customPropsLayout->addRow(txtLbl);
                rowW = txtLbl;
            }
            if (rowW && !condition.isEmpty()) {
                condRows->append({condition, nullptr, rowW});
            }
            if (rowW) ++addedCount;
            continue;
        }

        QString label = plainLabel.isEmpty() ? propKey : plainLabel;
        if (label == QLatin1String("ui_browse_properties_scheme_color") || propKey == QLatin1String("schemecolor")) {
            label = L("prop.scheme_color");
        } else if (label.compare(QStringLiteral("Music Volume"), Qt::CaseInsensitive) == 0 ||
                   label == QLatin1String("ui_browse_properties_volume")) {
            label = L("prop.music_volume");
        } else if (label.startsWith(QLatin1String("ui_browse_properties_"))) {
            label = label.mid(21).replace(QLatin1Char('_'), QLatin1Char(' '));
        }
        if (label.length() > 26) label = label.left(25) + QStringLiteral("…");

        const QJsonValue currentVal = effectiveVals->value(propKey);

        auto emitPropertyUpdate = [this, key, propKey, effectiveVals, refreshConditions](const QJsonValue &newVal) {
            effectiveVals->insert(propKey, newVal);
            refreshConditions();

            QJsonObject overrides = m_manager->config().wallpaperProperties.value(key);
            QJsonObject entry;
            entry.insert(QStringLiteral("value"), newVal);
            overrides.insert(propKey, entry);
            const QString scrName = selectedScreen() ? selectedScreen()->name() : QString();
            m_manager->applyCustomProperties(scrName, key, overrides);
        };

        auto trackRow = [&](QWidget *lblW, QWidget *fieldW) {
            if (!condition.isEmpty()) {
                condRows->append({condition, lblW, fieldW});
            }
        };

        if (type == QLatin1String("bool")) {
            auto *cb = new QCheckBox(label, m_customPropsWidget);
            if (isHeading) {
                cb->setStyleSheet(QStringLiteral("font-weight:700; font-size:13px; color:#eef5ff; padding-top:4px;"));
            }
            cb->setChecked(currentVal.toBool());
            connect(cb, &QCheckBox::toggled, this, [emitPropertyUpdate](bool checked) {
                emitPropertyUpdate(checked);
            });
            m_customPropsLayout->addRow(cb);
            trackRow(nullptr, cb);
            ++addedCount;
        } else if (type == QLatin1String("slider")) {
            const double minV = def.value(QStringLiteral("min")).toDouble(0.0);
            const double maxV = def.value(QStringLiteral("max")).toDouble(100.0);
            const double stepV = def.value(QStringLiteral("step")).toDouble(0.0);
            const int precision = qBound(1, def.value(QStringLiteral("precision")).toInt(2), 3);

            // Respect Wallpaper Engine's "fraction" field! (e.g. songnumber has fraction:false -> integer 1..6)
            bool isFloat = false;
            if (def.contains(QStringLiteral("fraction"))) {
                isFloat = def.value(QStringLiteral("fraction")).toBool(false);
            } else if (stepV > 0.0) {
                isFloat = (qAbs(stepV - qRound(stepV)) > 1e-6);
            } else {
                isFloat = (qAbs(minV - qRound(minV)) > 1e-6) ||
                          (qAbs(maxV - qRound(maxV)) > 1e-6) ||
                          ((maxV - minV) <= 1.0);
            }

            const int scale = isFloat ? static_cast<int>(std::pow(10, precision)) : 1;
            double val = currentVal.toDouble(minV);
            if (!isFloat) {
                val = static_cast<double>(qRound(val));
            }
            val = qBound(minV, val, maxV);

            // Sanitize any stale float value previously saved for an integer slider
            if (!isFloat && savedOverrides.contains(propKey)) {
                const double rawSaved = savedOverrides.value(propKey).toObject().value(QStringLiteral("value")).toDouble(val);
                if (qAbs(rawSaved - qRound(rawSaved)) > 1e-6) {
                    QJsonObject fixedEntry;
                    fixedEntry.insert(QStringLiteral("value"), qRound(val));
                    savedOverrides.insert(propKey, fixedEntry);
                    m_manager->config().wallpaperProperties.insert(key, savedOverrides);
                    m_manager->saveConfig();
                }
            }

            auto *rowContainer = new QWidget(m_customPropsWidget);
            auto *row = new QHBoxLayout(rowContainer);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(6);
            auto *slider = new QSlider(Qt::Horizontal, rowContainer);
            slider->setRange(qRound(minV * scale), qRound(maxV * scale));
            if (!isFloat && stepV >= 1.0) {
                slider->setSingleStep(qRound(stepV));
                slider->setPageStep(qRound(stepV));
            } else {
                slider->setSingleStep(1);
                slider->setPageStep(isFloat ? qMax(1, scale / 10) : 1);
            }
            slider->setValue(qRound(val * scale));
            auto *valLbl = new QLabel(
                isFloat ? QString::number(val, 'f', precision) : QString::number(qRound(val)),
                rowContainer);
            valLbl->setFixedWidth(36);
            valLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            connect(slider, &QSlider::valueChanged, this, [emitPropertyUpdate, valLbl, isFloat, scale, precision](int v) {
                if (isFloat) {
                    const double dv = static_cast<double>(v) / scale;
                    valLbl->setText(QString::number(dv, 'f', precision));
                    emitPropertyUpdate(QJsonValue(dv));
                } else {
                    valLbl->setText(QString::number(v));
                    emitPropertyUpdate(QJsonValue(v));
                }
            });
            row->addWidget(slider, 1);
            row->addWidget(valLbl);
            auto *lblW = new QLabel(label + QLatin1Char(':'), m_customPropsWidget);
            m_customPropsLayout->addRow(lblW, rowContainer);
            trackRow(lblW, rowContainer);
            ++addedCount;
        } else if (type == QLatin1String("color")) {
            const QColor col = parseWeColor(currentVal.toString());
            auto *btn = new QPushButton(m_customPropsWidget);
            btn->setFixedHeight(24);
            btn->setStyleSheet(QStringLiteral("background:%1; border:1px solid #4b5d73;").arg(col.name()));
            connect(btn, &QPushButton::clicked, this, [this, btn, emitPropertyUpdate]() {
                const QColor picked = QColorDialog::getColor(Qt::cyan, this, L("prop.pick_color"));
                if (picked.isValid()) {
                    btn->setStyleSheet(QStringLiteral("background:%1; border:1px solid #4b5d73;").arg(picked.name()));
                    emitPropertyUpdate(formatWeColor(picked));
                }
            });
            auto *lblW = new QLabel(label + QLatin1Char(':'), m_customPropsWidget);
            m_customPropsLayout->addRow(lblW, btn);
            trackRow(lblW, btn);
            ++addedCount;
        } else if (type == QLatin1String("combo")) {
            auto *combo = new QComboBox(m_customPropsWidget);
            combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            combo->setMinimumContentsLength(10);
            const QJsonArray opts = def.value(QStringLiteral("options")).toArray();
            for (const QJsonValue &ov : opts) {
                const QJsonObject oo = ov.toObject();
                combo->addItem(oo.value(QStringLiteral("label")).toString(),
                               oo.value(QStringLiteral("value")).toVariant());
            }
            int idx = combo->findData(currentVal.toVariant());
            if (idx >= 0) combo->setCurrentIndex(idx);
            connect(combo, &QComboBox::currentIndexChanged, this, [combo, emitPropertyUpdate]() {
                emitPropertyUpdate(QJsonValue::fromVariant(combo->currentData()));
            });
            auto *lblW = new QLabel(label + QLatin1Char(':'), m_customPropsWidget);
            m_customPropsLayout->addRow(lblW, combo);
            trackRow(lblW, combo);
            ++addedCount;
        } else if (type == QLatin1String("textinput")) {
            auto *edit = new QLineEdit(currentVal.toString(), m_customPropsWidget);
            connect(edit, &QLineEdit::editingFinished, this, [edit, emitPropertyUpdate]() {
                emitPropertyUpdate(edit->text());
            });
            auto *lblW = new QLabel(label + QLatin1Char(':'), m_customPropsWidget);
            m_customPropsLayout->addRow(lblW, edit);
            trackRow(lblW, edit);
            ++addedCount;
        }
    }

    refreshConditions();

    const bool hasAny = addedCount > 0;
    m_customPropsSectionLbl->setVisible(hasAny);
    m_customPropsWidget->setVisible(hasAny);
    m_resetPropsBtn->setVisible(hasAny);
    m_copyJsonBtn->setVisible(hasAny);
}

void MainWindow::syncInspectorToActiveWallpaper() {
    if (!m_manager) {
        return;
    }
    const QString scrName = selectedScreen() ? selectedScreen()->name() : QString();
    WallpaperItem active = m_manager->activeWallpaper(scrName);
    if (!active.isValid()) {
        return;
    }
    const QString targetKey = itemKey(active);
    for (const auto &it : m_allItems) {
        if (itemKey(it) == targetKey) {
            active = it;
            break;
        }
    }
    applyAgeRatingOverride(active);
    if (!isItemAllowedByAgeFilter(active)) {
        return;
    }
    onCardClicked(active);
}

void MainWindow::clearInspector() {
    m_selectedItem = WallpaperItem{};
    m_previewLabel->setPixmap(QPixmap());
    m_previewLabel->setText(QString());
    m_titleLabel->setText(QStringLiteral("Wayloom"));
    m_metaLabel->clear();
    m_tagsBadgeLabel->hide();
    if (m_ageOverrideBar) m_ageOverrideBar->hide();
    m_applyBtn->setEnabled(false);
    m_favBtn->setEnabled(false);
    m_openDirBtn->setEnabled(false);
    if (m_hotkeyBtn) {
        m_hotkeyBtn->setEnabled(false);
        m_hotkeyBtn->setText(L("ctx.assign_hotkey"));
    }
    m_customPropsSectionLbl->hide();
    m_customPropsWidget->hide();
    m_resetPropsBtn->hide();
    m_copyJsonBtn->hide();
}

void MainWindow::onCardClicked(const WallpaperItem &item) {
    const WallpaperItem itemCopy = item;
    m_selectedItem = itemCopy;
    const QString selKey = itemKey(itemCopy);
    for (WallpaperCard *c : m_cards) {
        c->setSelected(itemKey(c->item()) == selKey);
    }
    updateInspector(itemCopy);
}

void MainWindow::updateInspector(const WallpaperItem &item) {
    m_titleLabel->setText(item.title);
    const BackendMode resolved = m_manager->resolveBackendMode(item, BackendMode::Auto);
    QString routeHint;
    switch (resolved) {
    case BackendMode::NativeMpv: routeHint = L("engine.native_mpv"); break;
    case BackendMode::NativeWeb: routeHint = L("engine.native_web"); break;
    case BackendMode::ProtonBridge: routeHint = L("engine.proton"); break;
    case BackendMode::NativeScene: routeHint = L("engine.native_scene"); break;
    default: routeHint = L("engine.auto"); break;
    }

    QString typeStr;
    switch (item.type) {
    case WallpaperType::Video: typeStr = L("type.video"); break;
    case WallpaperType::Web: typeStr = L("type.web"); break;
    case WallpaperType::Scene: typeStr = L("type.scene"); break;
    case WallpaperType::Application: typeStr = L("type.app"); break;
    default: typeStr = wallpaperTypeToTr(item.type); break;
    }

    QString ratingStr;
    switch (item.ageRating) {
    case AgeRating::Everyone: ratingStr = L("age.everyone"); break;
    case AgeRating::Questionable: ratingStr = L("age.questionable"); break;
    case AgeRating::Mature: ratingStr = L("age.mature"); break;
    case AgeRating::Unknown: ratingStr = L("age.unknown"); break;
    }
    if (item.ageRatingOverridden) {
        ratingStr += QStringLiteral(" (%1)").arg(L("age.manual_tag"));
    }

    m_metaLabel->setText(QStringLiteral("%1  •  %2  •  %3\n%4 %5  •  ID: %6")
                             .arg(typeStr,
                                  formatFileSize(item.sizeBytes),
                                  ratingStr,
                                  L("prop.backend"),
                                  routeHint,
                                  item.id));

    if (m_ageOverrideBar) {
        const bool showBar = (item.detectedAgeRating == AgeRating::Unknown || item.ageRatingOverridden);
        m_ageOverrideBar->setVisible(showBar);
        if (showBar) {
            if (m_ageOverrideLbl) {
                m_ageOverrideLbl->setStyleSheet(
                    item.ageRatingOverridden
                        ? QStringLiteral("color:#93c5fd; font-size:11px; font-weight:600;")
                        : QStringLiteral("color:#f59e0b; font-size:11px; font-weight:600;"));
            }
            const QSignalBlocker bE(m_markEveryoneBtn), bQ(m_markQuestionableBtn), bM(m_markMatureBtn);
            m_markEveryoneBtn->setChecked(item.ageRating == AgeRating::Everyone);
            m_markQuestionableBtn->setChecked(item.ageRating == AgeRating::Questionable);
            m_markMatureBtn->setChecked(item.ageRating == AgeRating::Mature);
            m_resetAgeBtn->setVisible(item.ageRatingOverridden);
        }
    }

    if (!item.tags.isEmpty()) {
        QStringList locTags;
        for (const QString &t : item.tags) {
            locTags.append(I18n::instance().translateTag(t));
        }
        m_tagsBadgeLabel->setText(locTags.join(QStringLiteral("  •  ")));
        m_tagsBadgeLabel->show();
    } else {
        m_tagsBadgeLabel->hide();
    }

    if (!item.previewPath.isEmpty() && QFileInfo::exists(item.previewPath)) {
        QPixmap raw(item.previewPath);
        if (!raw.isNull()) {
            const QPixmap scaled = raw.scaled(m_previewLabel->size(),
                                              Qt::KeepAspectRatioByExpanding,
                                              Qt::SmoothTransformation);
            const int x = qMax(0, (scaled.width() - m_previewLabel->width()) / 2);
            const int y = qMax(0, (scaled.height() - m_previewLabel->height()) / 2);
            m_previewLabel->setPixmap(scaled.copy(x, y,
                                                  qMin(m_previewLabel->width(), scaled.width()),
                                                  qMin(m_previewLabel->height(), scaled.height())));
        }
    } else {
        m_previewLabel->setPixmap(QPixmap());
        m_previewLabel->setText(wallpaperTypeToTr(item.type));
    }

    const bool isFav = m_manager->config().favorites.contains(itemKey(item));
    m_favBtn->setText(isFav ? L("btn.fav_rem") : L("btn.fav_add"));
    m_favBtn->setIcon(UiIcons::icon(
        isFav ? UiIcons::Name::StarFilled : UiIcons::Name::StarOutline,
        isFav ? QColor(0xfb, 0xbf, 0x24) : QColor(0xc8, 0xd0, 0xdc), 14));
    m_favBtn->setEnabled(item.isValid());
    m_openDirBtn->setEnabled(!item.dirPath.isEmpty());
    m_applyBtn->setEnabled(item.isValid());
    if (m_hotkeyBtn) {
        m_hotkeyBtn->setEnabled(item.isValid());
        const HotkeyBinding hk = m_manager->hotkeyForWallpaper(itemKey(item));
        const bool hasHk = !hk.keySequence.isEmpty();
        m_hotkeyBtn->setText(hasHk ? L("ctx.edit_hotkey").arg(HotkeyManager::formatForDisplay(hk.keySequence)) : L("ctx.assign_hotkey"));
        m_hotkeyBtn->setIcon(UiIcons::icon(
            UiIcons::Name::Keyboard,
            hasHk ? QColor(0x60, 0xa5, 0xfa) : QColor(0xc8, 0xd0, 0xdc), 14));
    }

    rebuildCustomPropertiesUi(item);
}

QScreen *MainWindow::selectedScreen() const {
    const QString name = m_screenCombo->currentData().toString();
    for (QScreen *s : QGuiApplication::screens()) {
        if (s->name() == name) return s;
    }
    return QGuiApplication::primaryScreen();
}

ScreenWallpaperConfig MainWindow::currentScreenConfig() const {
    ScreenWallpaperConfig cfg;
    cfg.backendMode = static_cast<BackendMode>(m_backendCombo->currentData().toInt());
    cfg.scaleMode = static_cast<ScaleMode>(m_scaleCombo->currentData().toInt());
    cfg.fpsLimit = m_fpsSpin->value();
    cfg.muted = m_muteCheck->isChecked();
    cfg.volume = m_volumeSlider->value();
    cfg.playbackSpeed = m_speedSlider->value() / 100.0;
    cfg.flipHorizontal = m_flipCheck->isChecked();
    cfg.interactive = m_interactiveCheck && m_interactiveCheck->isChecked();
    return cfg;
}

void MainWindow::onApplyClicked() {
    if (!m_selectedItem.isValid()) return;
    m_manager->applyWallpaper(selectedScreen(), m_selectedItem, currentScreenConfig());
}

void MainWindow::onToggleFavorite() {
    if (!m_selectedItem.isValid()) return;
    const QString key = itemKey(m_selectedItem);
    auto &favs = m_manager->config().favorites;
    if (favs.contains(key)) favs.remove(key);
    else favs.insert(key);
    m_manager->saveConfig();
    updateTabCounts();
    updateInspector(m_selectedItem);
    if (m_currentTab == 1) {
        rebuildGrid();
    } else {
        for (WallpaperCard *c : m_cards) {
            if (itemKey(c->item()) == key) c->setFavorite(favs.contains(key));
        }
    }
}

void MainWindow::onOpenFolder() {
    if (!m_selectedItem.dirPath.isEmpty()) {
        openHostUrl(QUrl::fromLocalFile(m_selectedItem.dirPath));
    }
}

void MainWindow::onStopScreenClicked() {
    if (QScreen *scr = selectedScreen()) {
        m_manager->clearScreenWallpaper(scr->name());
        statusBar()->showMessage(L("msg.stopped_screen").arg(scr->name()));
    }
}

void MainWindow::onAddCustomFolder() {
    const QString dir = QFileDialog::getExistingDirectory(this, L("set.choose_folder"));
    if (dir.isEmpty()) return;
    if (!m_manager->config().customDirs.contains(dir)) {
        m_manager->config().customDirs.append(dir);
        m_manager->saveConfig();
    }
    refreshLibrary();
}

void MainWindow::onTogglePauseAll() {
    m_allPaused = !m_allPaused;
    m_manager->setPausedAll(m_allPaused);
    m_pauseBtn->setText(m_allPaused ? L("btn.resume") : L("btn.pause"));
    m_pauseBtn->setIcon(UiIcons::icon(
        m_allPaused ? UiIcons::Name::Play : UiIcons::Name::Pause, QColor(0xc8, 0xd0, 0xdc), 14));
}

void MainWindow::onOpenSettings() {
    SettingsDialog dlg(m_manager, this);
    connect(&dlg, &SettingsDialog::customFoldersChanged, this, &MainWindow::refreshLibrary);
    connect(&dlg, &SettingsDialog::languageChanged, this, &MainWindow::retranslateUi);
    dlg.exec();
    // Sync FPS spinbox in case Auto-Tune or Quality Preset changed it
    const QString scrName = m_screenCombo->currentData().toString();
    if (m_manager->config().screens.contains(scrName)) {
        const QSignalBlocker blk(m_fpsSpin);
        m_fpsSpin->setValue(qBound(m_fpsSpin->minimum(), m_manager->config().screens.value(scrName).fpsLimit, m_fpsSpin->maximum()));
    }
    m_manager->reapplyPowerPolicy();
}

void MainWindow::onResetCustomProperties() {
    if (!m_selectedItem.isValid()) return;
    const QString key = itemKey(m_selectedItem);
    QJsonObject defaults;
    for (auto it = m_selectedItem.properties.begin(); it != m_selectedItem.properties.end(); ++it) {
        if (!it.value().isObject()) continue;
        const QJsonObject def = it.value().toObject();
        const QString type = def.value(QStringLiteral("type")).toString().toLower();
        if (type == QLatin1String("text")) continue;
        QJsonObject entry;
        entry.insert(QStringLiteral("value"), def.value(QStringLiteral("value")));
        defaults.insert(it.key(), entry);
    }
    const QString scrName = selectedScreen() ? selectedScreen()->name() : QString();
    if (!defaults.isEmpty()) {
        m_manager->applyCustomProperties(scrName, key, defaults);
    }
    m_manager->config().wallpaperProperties.remove(key);
    m_manager->saveConfig();
    rebuildCustomPropertiesUi(m_selectedItem);
    statusBar()->showMessage(L("msg.props_reset"), 4000);
}

void MainWindow::onAssignWallpaperHotkey(const WallpaperItem &item) {
    if (!m_manager || !item.isValid()) return;
    const WallpaperItem itemCopy = item;
    const QString key = itemKey(itemCopy);
    HotkeyBinding b = m_manager->hotkeyForWallpaper(key);
    if (b.id.isEmpty()) {
        b.id = HotkeyManager::makeWallpaperId(key);
        b.kind = QStringLiteral("wallpaper");
        b.target = key;
    }
    b.label = itemCopy.title;
    if (HotkeyCaptureDialog::editAndApply(m_manager, b, true, this)) {
        const HotkeyBinding updated = m_manager->hotkeyForWallpaper(key);
        if (!updated.keySequence.isEmpty()) {
            statusBar()->showMessage(
                L("hk.saved_status").arg(itemCopy.title, HotkeyManager::formatForDisplay(updated.keySequence)), 5000);
        } else {
            statusBar()->showMessage(L("hk.removed_status").arg(itemCopy.title), 4000);
        }
    }
}

void MainWindow::onClearWallpaperHotkey(const WallpaperItem &item) {
    if (!m_manager || !item.isValid()) return;
    const WallpaperItem itemCopy = item;
    const QString key = itemKey(itemCopy);
    const HotkeyBinding b = m_manager->hotkeyForWallpaper(key);
    if (!b.id.isEmpty()) {
        m_manager->removeHotkeyById(b.id);
        statusBar()->showMessage(L("hk.removed_status").arg(itemCopy.title), 4000);
    }
}

void MainWindow::refreshHotkeyBadges() {
    if (!m_manager) return;
    for (WallpaperCard *c : m_cards) {
        if (!c) continue;
        const HotkeyBinding hk = m_manager->hotkeyForWallpaper(itemKey(c->item()));
        c->setHotkeyText(HotkeyManager::formatForDisplay(hk.keySequence));
    }
    if (m_selectedItem.isValid() && m_hotkeyBtn) {
        const HotkeyBinding hk = m_manager->hotkeyForWallpaper(itemKey(m_selectedItem));
        const bool hasHk = !hk.keySequence.isEmpty();
        m_hotkeyBtn->setText(hasHk ? L("ctx.edit_hotkey").arg(HotkeyManager::formatForDisplay(hk.keySequence)) : L("ctx.assign_hotkey"));
        m_hotkeyBtn->setIcon(UiIcons::icon(
            UiIcons::Name::Keyboard,
            hasHk ? QColor(0x60, 0xa5, 0xfa) : QColor(0xc8, 0xd0, 0xdc), 14));
    }
}

void MainWindow::onCopyPropertiesJson() {
    if (!m_selectedItem.isValid()) return;
    const QString key = itemKey(m_selectedItem);
    const QJsonObject obj = m_manager->config().wallpaperProperties.value(key, m_selectedItem.properties);
    QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented)));
    statusBar()->showMessage(L("msg.props_copied"), 4000);
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (m_trayIcon && m_trayIcon->isVisible() && m_manager->config().minimizeToTray) {
        hide();
        m_trayIcon->showMessage(
            QStringLiteral("Wayloom"),
            L("tray.minimized_msg"),
            QSystemTrayIcon::Information, 2500);
        event->ignore();
        return;
    }
    m_manager->flushPendingSave();
    m_manager->stopAll();
    QMainWindow::closeEvent(event);
    qApp->quit();
}

void MainWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    if (!m_allItems.isEmpty() && (m_currentTab == 0 || m_currentTab == 1) && m_resizeTimer) {
        const int vpW = m_gridScroll->viewport()->width();
        if (qAbs(vpW - m_lastViewportW) > 12) {
            m_resizeTimer->start();
        }
    }
}

void MainWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    syncInspectorToActiveWallpaper();
}

} // namespace wayloom
