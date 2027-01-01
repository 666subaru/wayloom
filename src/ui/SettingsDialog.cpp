#include "SettingsDialog.h"

#include "backends/ProtonBridgeBackend.h"
#include "core/HotkeyManager.h"
#include "core/I18n.h"
#include "ui/HotkeyDialog.h"
#include "ui/UiIcons.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabWidget>
#include <QVBoxLayout>

namespace wayloom {

namespace {
QString stripAnsiCodes(const QString &input) {
    static const QRegularExpression ansiRe(
        QStringLiteral(R"(\x1b(?:\[[0-9;?]*[ -/]*[@-~]|\][^\x07\x1b]*(?:\x07|\x1b\\)|[@-Z\\-_]))"));
    QString out = input;
    out.remove(ansiRe);
    out.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    out.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return out;
}

QString localizedQualityName(const QString &preset) {
    if (preset == QLatin1String("low")) return L("qual.name_low");
    if (preset == QLatin1String("medium")) return L("qual.name_medium");
    if (preset == QLatin1String("ultra")) return L("qual.name_ultra");
    return L("qual.name_high");
}
} // namespace

SettingsDialog::SettingsDialog(WallpaperManager *manager, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager) {
    setWindowTitle(L("set.title"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/wayloom.png")));
    resize(720, 540);
    setStyleSheet(QStringLiteral(R"qss(
        QDialog, QWidget { background:#181a1f; color:#e5e9f0; font-size:12px; }
        QTabWidget::pane { border:1px solid #282c34; border-radius:6px; background:#1b1e24; top:-1px; }
        QTabBar::tab {
            background:transparent; color:#8f96a3; padding:9px 18px;
            border:none; border-bottom:2px solid transparent; margin-right:4px; font-weight:600;
        }
        QTabBar::tab:hover { color:#e5e9f0; }
        QTabBar::tab:selected { color:#ffffff; border-bottom:2px solid #3b82f6; }
        QComboBox, QListWidget, QPlainTextEdit {
            background:#121316; border:1px solid #2b2f38; border-radius:5px; padding:6px 8px; color:#eceff4;
        }
        QComboBox:focus, QListWidget:focus, QPlainTextEdit:focus { border-color:#5b9bf8; }
        QComboBox::drop-down { border:none; width:22px; }
        QPushButton {
            background:#242832; border:1px solid transparent; border-radius:5px;
            padding:6px 14px; color:#dce1ea; font-weight:600;
        }
        QPushButton:hover { background:#2d323e; color:#ffffff; }
        QPushButton:pressed { background:#1d2028; }
        QPushButton#OkBtn { background:#3b82f6; color:#ffffff; }
        QPushButton#OkBtn:hover { background:#4f8ff7; }
        QPushButton#OkBtn:pressed { background:#2563eb; }
        QPushButton#AutoBtn {
            background:#202736; border:1px solid #2f3f5c; color:#cfe1ff; padding:9px 16px;
        }
        QPushButton#AutoBtn:hover { background:#273247; border-color:#5b9bf8; color:#ffffff; }
        QCheckBox { spacing:8px; color:#d8dde6; }
        QCheckBox::indicator {
            width:15px; height:15px; border:1px solid #3c424f; border-radius:4px; background:#121316;
        }
        QCheckBox::indicator:hover { border-color:#5b9bf8; }
        QCheckBox::indicator:checked {
            background:#3b82f6; border-color:#3b82f6;
            image: url(:/icons/check.png);
        }
    )qss"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(12);

    auto *tabs = new QTabWidget(this);

    // ================= TAB 1: PERFORMANCE & GPU =================
    auto *perfTab = new QWidget(tabs);
    auto *perfLayout = new QVBoxLayout(perfTab);
    perfLayout->setContentsMargins(16, 16, 16, 16);
    perfLayout->setSpacing(14);

    auto *autoBtn = new QPushButton(L("set.auto_tune"), perfTab);
    autoBtn->setObjectName(QStringLiteral("AutoBtn"));
    autoBtn->setIcon(UiIcons::icon(UiIcons::Name::AutoTune, QColor(0x93, 0xc5, 0xfd), 16));
    autoBtn->setIconSize(QSize(16, 16));
    connect(autoBtn, &QPushButton::clicked, this, &SettingsDialog::onAutoTuneClicked);
    perfLayout->addWidget(autoBtn);

    auto *perfForm = new QFormLayout();
    perfForm->setSpacing(10);
    perfForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    const auto &hw = m_manager->hardware();

    m_qualityCombo = new QComboBox(perfTab);
    m_qualityCombo->addItem(L("qual.auto"), QStringLiteral("auto"));
    m_qualityCombo->addItem(L("qual.low"), QStringLiteral("low"));
    m_qualityCombo->addItem(L("qual.medium"), QStringLiteral("medium"));
    m_qualityCombo->addItem(L("qual.high"), QStringLiteral("high"));
    m_qualityCombo->addItem(L("qual.ultra").arg(hw.primaryRefreshHz), QStringLiteral("ultra"));
    int qIdx = m_qualityCombo->findData(m_manager->config().qualityPreset);
    if (qIdx >= 0) m_qualityCombo->setCurrentIndex(qIdx);

    m_sceneQualityCombo = new QComboBox(perfTab);
    m_sceneQualityCombo->addItem(L("squal.auto"), QStringLiteral("auto"));
    m_sceneQualityCombo->addItem(L("squal.low"), QStringLiteral("low"));
    m_sceneQualityCombo->addItem(L("squal.medium"), QStringLiteral("medium"));
    m_sceneQualityCombo->addItem(L("squal.high"), QStringLiteral("high"));
    m_sceneQualityCombo->addItem(L("squal.ultra"), QStringLiteral("ultra"));
    int sqIdx = m_sceneQualityCombo->findData(m_manager->config().sceneQuality);
    if (sqIdx >= 0) m_sceneQualityCombo->setCurrentIndex(sqIdx);

    m_gpuCombo = new QComboBox(perfTab);
    m_gpuCombo->addItem(L("set.gpu_auto"), QString());
    for (const auto &g : hw.gpus) {
        const QString cleanName = g.displayName.isEmpty() ? g.name : g.displayName;
        const QString roleTag = g.discrete ? L("set.gpu_dgpu") : L("set.gpu_igpu");
        const QString lbl = QStringLiteral("%1 (%2)").arg(cleanName, roleTag);
        m_gpuCombo->addItem(lbl, g.pciId);
        m_gpuCombo->setItemData(m_gpuCombo->count() - 1,
                                QStringLiteral("%1 [PCI %2]").arg(g.name, g.pciId),
                                Qt::ToolTipRole);
    }
    int gIdx = m_gpuCombo->findData(m_manager->config().preferredGpuPciId);
    if (gIdx >= 0) m_gpuCombo->setCurrentIndex(gIdx);

    m_batteryActionCombo = new QComboBox(perfTab);
    m_batteryActionCombo->addItem(L("set.action_keep"), QStringLiteral("keep"));
    m_batteryActionCombo->addItem(L("set.action_fps30"), QStringLiteral("fps30"));
    m_batteryActionCombo->addItem(L("set.action_pause"), QStringLiteral("pause"));
    int bIdx = m_batteryActionCombo->findData(m_manager->config().onBatteryAction);
    if (bIdx >= 0) m_batteryActionCombo->setCurrentIndex(bIdx);

    m_fullscreenActionCombo = new QComboBox(perfTab);
    m_fullscreenActionCombo->addItem(L("set.action_keep"), QStringLiteral("keep"));
    m_fullscreenActionCombo->addItem(L("set.action_pause"), QStringLiteral("pause"));
    int fsIdx = m_fullscreenActionCombo->findData(m_manager->config().onFullscreenAction);
    if (fsIdx >= 0) m_fullscreenActionCombo->setCurrentIndex(fsIdx);

    perfForm->addRow(L("set.quality"), m_qualityCombo);
    perfForm->addRow(L("set.scene_quality"), m_sceneQualityCombo);
    perfForm->addRow(L("set.gpu_select"), m_gpuCombo);
    perfForm->addRow(L("set.pause_battery"), m_batteryActionCombo);
    perfForm->addRow(L("set.pause_fullscreen"), m_fullscreenActionCombo);
    perfLayout->addLayout(perfForm);

    m_muteOtherAudioCheck = new QCheckBox(L("set.mute_other_audio"), perfTab);
    m_muteOtherAudioCheck->setChecked(m_manager->config().muteOnOtherAudio);
    perfLayout->addWidget(m_muteOtherAudioCheck);

    QStringList gpuLines;
    for (const auto &g : hw.gpus) {
        const QString cleanName = g.displayName.isEmpty() ? g.name : g.displayName;
        gpuLines.append(cleanName);
    }
    const QString powerStr = hw.hasBattery
                                 ? (hw.onBattery ? L("set.hw_power_battery") : L("set.hw_power_ac_laptop"))
                                 : L("set.hw_power_desktop");
    QString profileDetail = QStringLiteral("%1 (%2 FPS)")
                                .arg(localizedQualityName(hw.recommendedQuality))
                                .arg(hw.recommendedFps);
    if (hw.hasBattery && hw.primaryRefreshHz > hw.recommendedFps) {
        profileDetail = QStringLiteral("%1 (%2)")
                            .arg(localizedQualityName(hw.recommendedQuality),
                                 L("set.hw_laptop_note").arg(hw.primaryRefreshHz));
    }

    m_hwSummaryLabel = new QLabel(perfTab);
    m_hwSummaryLabel->setWordWrap(true);
    m_hwSummaryLabel->setStyleSheet(QStringLiteral(
        "background:#121316; border:1px solid #262a32; border-radius:6px; padding:12px; color:#cbd2dc;"));
    m_hwSummaryLabel->setText(QStringLiteral(
        "<div style='line-height:1.65;'>"
        "<b style='color:#eceff4;'>%1</b> %2<br>"
        "<b style='color:#eceff4;'>%3</b> %4 Hz<br>"
        "<b style='color:#eceff4;'>%5</b> %6<br>"
        "<b style='color:#eceff4;'>%7</b> %8"
        "</div>"
    ).arg(
        L("set.hw_gpu"),
        gpuLines.isEmpty() ? QStringLiteral("OpenGL / Vulkan GPU") : gpuLines.join(QStringLiteral("  •  ")),
        L("set.hw_refresh"),
        QString::number(hw.primaryRefreshHz),
        L("set.hw_power"),
        powerStr,
        L("set.hw_profile"),
        profileDetail
    ));
    perfLayout->addWidget(m_hwSummaryLabel);
    perfLayout->addStretch(1);

    tabs->addTab(perfTab, L("set.tab_perf").replace(QStringLiteral("&"), QStringLiteral("&&")));

    // ================= TAB 2: GENERAL & LANGUAGE =================
    auto *generalTab = new QWidget(tabs);
    auto *genLayout = new QVBoxLayout(generalTab);
    genLayout->setContentsMargins(16, 16, 16, 16);
    genLayout->setSpacing(12);

    auto *langForm = new QFormLayout();
    langForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_languageCombo = new QComboBox(generalTab);
    for (const auto &lang : I18n::supportedLanguages()) {
        m_languageCombo->addItem(lang.nativeName, lang.code);
    }
    int langIdx = m_languageCombo->findData(m_manager->config().language);
    if (langIdx >= 0) m_languageCombo->setCurrentIndex(langIdx);
    langForm->addRow(L("set.language"), m_languageCombo);
    genLayout->addLayout(langForm);

    m_autostartCheck = new QCheckBox(L("set.autostart"), generalTab);
    m_autostartCheck->setChecked(m_manager->config().autostart);
    genLayout->addWidget(m_autostartCheck);

    m_trayCheck = new QCheckBox(L("set.tray"), generalTab);
    m_trayCheck->setChecked(m_manager->config().minimizeToTray);
    genLayout->addWidget(m_trayCheck);

    genLayout->addWidget(new QLabel(L("set.extra_folders"), generalTab));
    m_folderList = new QListWidget(generalTab);
    for (const QString &dir : m_manager->config().customDirs) {
        m_folderList->addItem(dir);
    }
    genLayout->addWidget(m_folderList, 1);

    auto *folderBtns = new QHBoxLayout();
    auto *addBtn = new QPushButton(L("set.add_folder"), generalTab);
    addBtn->setIcon(UiIcons::icon(UiIcons::Name::FolderPlus, QColor(0xd5, 0xdb, 0xe5), 15));
    auto *remBtn = new QPushButton(L("set.remove_folder"), generalTab);
    remBtn->setIcon(UiIcons::icon(UiIcons::Name::Trash, QColor(0xd5, 0xdb, 0xe5), 15));
    connect(addBtn, &QPushButton::clicked, this, &SettingsDialog::onAddFolder);
    connect(remBtn, &QPushButton::clicked, this, &SettingsDialog::onRemoveFolder);
    folderBtns->addWidget(addBtn);
    folderBtns->addWidget(remBtn);
    folderBtns->addStretch(1);
    genLayout->addLayout(folderBtns);

    tabs->addTab(generalTab, L("set.tab_general"));

    // ================= TAB 3: PROTON & ENGINE =================
    auto *engineTab = new QWidget(tabs);
    auto *engLayout = new QVBoxLayout(engineTab);
    engLayout->setContentsMargins(16, 16, 16, 16);
    engLayout->setSpacing(12);

    auto *form = new QFormLayout();
    form->setSpacing(10);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    m_protonCombo = new QComboBox(engineTab);
    if (m_manager->environment().protonRuntimes.isEmpty()) {
        m_protonCombo->addItem(L("set.proton_none"), QString());
    } else {
        const ProtonRuntime &bestRt = m_manager->environment().protonRuntimes.first();
        m_protonCombo->addItem(L("set.proton_auto").arg(bestRt.name), QString());
        for (const ProtonRuntime &rt : m_manager->environment().protonRuntimes) {
            QStringList tags;
            if (rt.isVideoTextureSafe() && rt.hasFullMediaCodecs) {
                tags << L("set.proton_rec_tag");
            } else if (rt.majorVersion >= 11) {
                tags << QStringLiteral("Wine 11");
            }
            if (rt.requiresSlr) {
                tags << QStringLiteral("SLR");
            }
            const QString label = tags.isEmpty()
                ? rt.name
                : QStringLiteral("%1 (%2)").arg(rt.name, tags.join(QStringLiteral(" • ")));
            m_protonCombo->addItem(label, rt.protonScript);
        }

        const QString savedPref = m_manager->config().preferredProton;
        if (savedPref.isEmpty()) {
            m_protonCombo->setCurrentIndex(0);
        } else {
            int idx = m_protonCombo->findData(savedPref);
            if (idx < 0) {
                const QString canon = QFileInfo(savedPref).canonicalFilePath();
                if (!canon.isEmpty()) {
                    idx = m_protonCombo->findData(canon);
                }
            }
            if (idx < 0) {
                // Match by runtime directory/name fallback
                for (int i = 1; i < m_protonCombo->count(); ++i) {
                    const QString itemScript = m_protonCombo->itemData(i).toString();
                    if (QFileInfo(itemScript).dir().dirName() == QFileInfo(savedPref).dir().dirName()) {
                        idx = i;
                        break;
                    }
                }
            }
            m_protonCombo->setCurrentIndex(idx >= 0 ? idx : 0);
        }
    }

    m_headlessGamescopeCheck = new QCheckBox(L("set.headless"), engineTab);
    m_headlessGamescopeCheck->setChecked(m_manager->config().useHeadlessGamescope);

    form->addRow(L("set.proton"), m_protonCombo);
    form->addRow(m_headlessGamescopeCheck);
    engLayout->addLayout(form);

    const auto &env = m_manager->environment();
    auto mark = [](bool ok) {
        return ok ? QStringLiteral("<span style='color:#4ade80;'>%1</span>").arg(L("set.status_ready"))
                  : QStringLiteral("<span style='color:#f87171;'>%1</span>").arg(L("set.status_missing"));
    };
    auto markOptional = [](bool ok) {
        return ok ? QStringLiteral("<span style='color:#4ade80;'>%1</span>").arg(L("set.status_ready"))
                  : QStringLiteral("<span style='color:#8f96a3;'>%1</span>").arg(L("set.status_optional"));
    };

    const QString activeProton = m_manager->activeProtonName();
    const QString activeProtonHtml = activeProton.isEmpty()
        ? QStringLiteral("<span style='color:#8f96a3;'>%1</span>").arg(L("set.proton_inactive"))
        : QStringLiteral("<span style='color:#60a5fa;'>%1</span>").arg(activeProton.toHtmlEscaped());

    auto *diagLabel = new QLabel(engineTab);
    diagLabel->setWordWrap(true);
    diagLabel->setStyleSheet(QStringLiteral(
        "background:#121316; border:1px solid #262a32; border-radius:6px; padding:12px; color:#cbd2dc;"));
    diagLabel->setText(QStringLiteral(
        "<div style='line-height:1.65;'>"
        "<b style='color:#eceff4;'>%1</b> %2 (LayerShellQt / wlr-layer-shell)<br>"
        "<b style='color:#eceff4;'>%3</b> %4 (libmpv OpenGL GPU)<br>"
        "<b style='color:#eceff4;'>%5</b> %6 (Qt6 Chromium GPU)<br>"
        "<b style='color:#eceff4;'>%7</b> %8<br>"
        "<b style='color:#eceff4;'>%9</b> %10 (%11)<br>"
        "<b style='color:#eceff4;'>%12</b> %13<br>"
        "<b style='color:#eceff4;'>%14</b> %15<br>"
        "<b style='color:#eceff4;'>%16</b> %17<br>"
        "<b style='color:#eceff4;'>%18</b> %19"
        "</div>"
    ).arg(
        L("set.diag_wayland"), QGuiApplication::platformName(),
        L("set.diag_video"), mark(true),
        L("set.diag_web"), mark(true),
        L("set.diag_we"), mark(!env.wallpaperEngineExe.isEmpty()),
        L("set.diag_proton"), mark(!env.protonRuntimes.isEmpty()),
        L("set.diag_count").arg(env.protonRuntimes.size()),
        L("set.proton_active"), activeProtonHtml,
        L("set.diag_umu"), mark(!env.umuRunPath.isEmpty()),
        L("set.diag_gamescope"), mark(!env.gamescopePath.isEmpty()),
        L("set.diag_lwe"), markOptional(!env.linuxWallpaperEnginePath.isEmpty())
    ));
    engLayout->addWidget(diagLabel);
    engLayout->addStretch(1);

    tabs->addTab(engineTab, L("set.tab_engine").replace(QStringLiteral("&"), QStringLiteral("&&")));

    // ================= TAB 4: LOGS =================
    auto *logTab = new QWidget(tabs);
    auto *logLayout = new QVBoxLayout(logTab);
    logLayout->setContentsMargins(14, 14, 14, 14);
    logLayout->setSpacing(10);

    auto *logHeader = new QHBoxLayout();
    m_logSourceCombo = new QComboBox(logTab);
    m_logSourceCombo->addItem(L("set.log_proton"), ProtonBridgeBackend::logFilePath());
    m_logSourceCombo->addItem(L("set.log_app"), ProtonBridgeBackend::appLogFilePath());
    connect(m_logSourceCombo, &QComboBox::currentIndexChanged, this, &SettingsDialog::refreshLogs);
    logHeader->addWidget(m_logSourceCombo);

    auto *refreshLogBtn = new QPushButton(L("btn.refresh"), logTab);
    refreshLogBtn->setIcon(UiIcons::icon(UiIcons::Name::Refresh, QColor(0xd5, 0xdb, 0xe5), 15));
    auto *copyLogBtn = new QPushButton(L("btn.copy"), logTab);
    copyLogBtn->setIcon(UiIcons::icon(UiIcons::Name::Copy, QColor(0xd5, 0xdb, 0xe5), 15));
    connect(refreshLogBtn, &QPushButton::clicked, this, &SettingsDialog::refreshLogs);
    connect(copyLogBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_logView->toPlainText());
    });
    logHeader->addStretch(1);
    logHeader->addWidget(refreshLogBtn);
    logHeader->addWidget(copyLogBtn);

    m_logView = new QPlainTextEdit(logTab);
    m_logView->setReadOnly(true);
    m_logView->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSize(9);
    m_logView->setFont(mono);

    logLayout->addLayout(logHeader);
    logLayout->addWidget(m_logView, 1);
    tabs->addTab(logTab, L("set.tab_logs"));

    // ================= TAB 5: HOTKEYS =================
    auto *hkTab = new QWidget(tabs);
    auto *hkLayout = new QVBoxLayout(hkTab);
    hkLayout->setContentsMargins(16, 16, 16, 16);
    hkLayout->setSpacing(10);

    auto *hkBackendLbl = new QLabel(hkTab);
    hkBackendLbl->setWordWrap(true);
    hkBackendLbl->setStyleSheet(QStringLiteral(
        "background:#14161b; border:1px solid #262b35; border-radius:6px; "
        "padding:8px 12px; color:#cbd5e1; font-size:11px;"));
    if (m_manager->hotkeyManager()) {
        hkBackendLbl->setText(L("hk.backend_label").arg(m_manager->hotkeyManager()->backendDisplayName()));
    }
    hkLayout->addWidget(hkBackendLbl);

    auto *hkHint = new QLabel(L("hk.settings_hint"), hkTab);
    hkHint->setWordWrap(true);
    hkHint->setStyleSheet(QStringLiteral("color:#9aa2b0; font-size:11px;"));
    hkLayout->addWidget(hkHint);

    m_hotkeysList = new QListWidget(hkTab);
    m_hotkeysList->setAlternatingRowColors(false);
    connect(m_hotkeysList, &QListWidget::currentRowChanged, this, [this](int row) {
        const bool hasSel = (row >= 0 && m_hotkeysList->item(row) &&
                             !m_hotkeysList->item(row)->data(Qt::UserRole).toString().isEmpty());
        if (m_editHotkeyBtn) m_editHotkeyBtn->setEnabled(hasSel);
        if (m_removeHotkeyBtn) m_removeHotkeyBtn->setEnabled(hasSel);
    });
    connect(m_hotkeysList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (!item) return;
        const QString id = item->data(Qt::UserRole).toString();
        if (id.isEmpty()) return;
        const HotkeyBinding b = m_manager->hotkeyById(id);
        if (!b.id.isEmpty() && HotkeyCaptureDialog::editAndApply(m_manager, b, true, this)) {
            refreshHotkeysList();
        }
    });
    hkLayout->addWidget(m_hotkeysList, 1);

    auto *hkBtns = new QHBoxLayout();
    hkBtns->setSpacing(8);

    m_editHotkeyBtn = new QPushButton(L("hk.change"), hkTab);
    m_editHotkeyBtn->setIcon(UiIcons::icon(UiIcons::Name::Keyboard, QColor(0xd5, 0xdb, 0xe5), 14));
    m_editHotkeyBtn->setEnabled(false);
    connect(m_editHotkeyBtn, &QPushButton::clicked, this, [this]() {
        auto *cur = m_hotkeysList ? m_hotkeysList->currentItem() : nullptr;
        if (!cur) return;
        const QString id = cur->data(Qt::UserRole).toString();
        const HotkeyBinding b = m_manager->hotkeyById(id);
        if (!b.id.isEmpty() && HotkeyCaptureDialog::editAndApply(m_manager, b, true, this)) {
            refreshHotkeysList();
        }
    });

    m_removeHotkeyBtn = new QPushButton(L("hk.clear"), hkTab);
    m_removeHotkeyBtn->setIcon(UiIcons::icon(UiIcons::Name::Trash, QColor(0xfc, 0xa5, 0xa5), 14));
    m_removeHotkeyBtn->setEnabled(false);
    connect(m_removeHotkeyBtn, &QPushButton::clicked, this, [this]() {
        auto *cur = m_hotkeysList ? m_hotkeysList->currentItem() : nullptr;
        if (!cur) return;
        const QString id = cur->data(Qt::UserRole).toString();
        if (!id.isEmpty()) {
            m_manager->removeHotkeyById(id);
            refreshHotkeysList();
        }
    });

    auto *plHkBtn = new QPushButton(L("hk.pl_dialog_title"), hkTab);
    plHkBtn->setIcon(UiIcons::icon(UiIcons::Name::Play, QColor(0x93, 0xc5, 0xfd), 14));
    connect(plHkBtn, &QPushButton::clicked, this, [this]() {
        PlaylistHotkeysDialog dlg(m_manager, QString(), this);
        dlg.exec();
        refreshHotkeysList();
    });

    hkBtns->addWidget(m_editHotkeyBtn);
    hkBtns->addWidget(m_removeHotkeyBtn);
    hkBtns->addStretch(1);
    if (m_manager->hotkeyManager() && m_manager->hotkeyManager()->canConfigurePortal()) {
        auto *portalBtn = new QPushButton(L("hk.portal_configure"), hkTab);
        connect(portalBtn, &QPushButton::clicked, this, [this]() {
            m_manager->hotkeyManager()->openPortalConfiguration();
        });
        hkBtns->addWidget(portalBtn);
    }
    hkBtns->addWidget(plHkBtn);
    hkLayout->addLayout(hkBtns);

    tabs->addTab(hkTab, L("set.tab_hotkeys"));

    root->addWidget(tabs, 1);

    // Bottom OK / Cancel
    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto *cancelBtn = new QPushButton(L("btn.cancel"), this);
    auto *okBtn = new QPushButton(L("btn.ok"), this);
    okBtn->setObjectName(QStringLiteral("OkBtn"));
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        const QString prevLang = m_manager->config().language;
        const QString prevQuality = m_manager->config().qualityPreset;
        const QString prevSceneQuality = m_manager->config().sceneQuality;
        const QString prevProton = m_manager->config().preferredProton;
        const QString prevGpu = m_manager->config().preferredGpuPciId;
        const bool prevHeadless = m_manager->config().useHeadlessGamescope;

        m_manager->config().qualityPreset = m_qualityCombo->currentData().toString();
        m_manager->config().sceneQuality = m_sceneQualityCombo->currentData().toString();
        m_manager->config().preferredGpuPciId = m_gpuCombo->currentData().toString();
        m_manager->config().onBatteryAction = m_batteryActionCombo->currentData().toString();
        m_manager->config().onFullscreenAction = m_fullscreenActionCombo->currentData().toString();
        m_manager->config().muteOnOtherAudio = m_muteOtherAudioCheck->isChecked();
        m_manager->config().language = m_languageCombo->currentData().toString();
        m_manager->config().autostart = m_autostartCheck->isChecked();
        m_manager->config().minimizeToTray = m_trayCheck->isChecked();
        m_manager->config().preferredProton = m_protonCombo->currentData().toString();
        m_manager->config().useHeadlessGamescope = m_headlessGamescopeCheck->isChecked();
        m_manager->saveConfig();
        m_manager->reapplyPowerPolicy();
        ConfigManager::syncAutostartDesktopFile(m_manager->config().autostart);

        if (m_manager->config().qualityPreset != prevQuality) {
            m_manager->applyQualityPreset(m_manager->config().qualityPreset);
        }
        if (m_manager->config().sceneQuality != prevSceneQuality) {
            m_manager->applySceneQuality(m_manager->config().sceneQuality);
        }

        // Immediately sync active Proton sessions if runtime, GPU, or isolation mode changed
        const bool protonSettingChanged =
            (m_manager->config().preferredProton != prevProton) ||
            (m_manager->config().preferredGpuPciId != prevGpu) ||
            (m_manager->config().useHeadlessGamescope != prevHeadless);

        // Also reconcile if Auto/preferredProton differs from what is currently running
        bool runningDiffersFromSelection = false;
        const QString activeRt = m_manager->activeProtonName();
        if (!activeRt.isEmpty() && !m_manager->environment().protonRuntimes.isEmpty()) {
            const QString selectedScript = m_manager->config().preferredProton;
            QString expectedName = m_manager->environment().protonRuntimes.first().name;
            if (!selectedScript.isEmpty()) {
                for (const auto &rt : m_manager->environment().protonRuntimes) {
                    if (rt.protonScript == selectedScript) {
                        expectedName = rt.name;
                        break;
                    }
                }
            }
            runningDiffersFromSelection = (activeRt != expectedName);
        }

        if (protonSettingChanged || runningDiffersFromSelection) {
            m_manager->restartActiveProtonSessions();
        }

        if (m_manager->config().language != prevLang) {
            I18n::instance().setLanguage(m_manager->config().language);
            Q_EMIT languageChanged();
        }
        accept();
    });
    btnRow->addWidget(okBtn);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    refreshLogs();
    refreshHotkeysList();
}

void SettingsDialog::onAutoTuneClicked() {
    m_manager->applyAutoHardwarePreset();
    int qIdx = m_qualityCombo->findData(m_manager->config().qualityPreset);
    if (qIdx >= 0) m_qualityCombo->setCurrentIndex(qIdx);
    int sqIdx = m_sceneQualityCombo->findData(m_manager->config().sceneQuality);
    if (sqIdx >= 0) m_sceneQualityCombo->setCurrentIndex(sqIdx);
    int bIdx = m_batteryActionCombo->findData(m_manager->config().onBatteryAction);
    if (bIdx >= 0) m_batteryActionCombo->setCurrentIndex(bIdx);
    m_gpuCombo->setCurrentIndex(0);
}

void SettingsDialog::onAddFolder() {
    const QString dir = QFileDialog::getExistingDirectory(this, L("set.choose_folder"));
    if (dir.isEmpty()) return;
    if (!m_manager->config().customDirs.contains(dir)) {
        m_manager->config().customDirs.append(dir);
        m_manager->saveConfig();
        m_folderList->addItem(dir);
        Q_EMIT customFoldersChanged();
    }
}

void SettingsDialog::onRemoveFolder() {
    QListWidgetItem *cur = m_folderList->currentItem();
    if (!cur) return;
    m_manager->config().customDirs.removeAll(cur->text());
    m_manager->saveConfig();
    delete cur;
    Q_EMIT customFoldersChanged();
}

void SettingsDialog::refreshLogs() {
    const QString path = m_logSourceCombo ? m_logSourceCombo->currentData().toString()
                                          : ProtonBridgeBackend::logFilePath();
    QFile f(path);
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        m_logView->setPlainText(stripAnsiCodes(QString::fromUtf8(f.readAll())));
    } else {
        m_logView->setPlainText(L("set.log_missing").arg(path));
    }
}

void SettingsDialog::refreshHotkeysList() {
    if (!m_hotkeysList || !m_manager) return;
    m_hotkeysList->clear();
    if (m_editHotkeyBtn) m_editHotkeyBtn->setEnabled(false);
    if (m_removeHotkeyBtn) m_removeHotkeyBtn->setEnabled(false);

    const auto &hotkeys = m_manager->config().hotkeys;
    if (hotkeys.isEmpty()) {
        auto *empty = new QListWidgetItem(L("hk.none_assigned"), m_hotkeysList);
        empty->setFlags(Qt::NoItemFlags);
        return;
    }

    for (const HotkeyBinding &hb : hotkeys) {
        QString kindTxt = L("hk.kind_wallpaper");
        if (hb.kind == QLatin1String("playlist")) kindTxt = L("hk.kind_playlist");
        else if (hb.kind == QLatin1String("playlist_toggle")) kindTxt = L("hk.kind_pl_toggle");
        else if (hb.kind == QLatin1String("playlist_next")) kindTxt = L("hk.kind_pl_next");

        const QString title = m_manager->displayLabelForHotkey(hb);
        const QString mon = hb.screenName.isEmpty() ? L("hk.monitor_active") : hb.screenName;
        const bool isBuiltinPlAction = (hb.kind == QLatin1String("playlist_toggle") ||
                                        hb.kind == QLatin1String("playlist_next"));
        const QString dispKey = HotkeyManager::formatForDisplay(hb.keySequence);
        const QString rowText = isBuiltinPlAction
                                    ? QStringLiteral("[%1]  %2  (%3)").arg(dispKey, kindTxt, mon)
                                    : QStringLiteral("[%1]  %2 — %3  (%4)")
                                          .arg(dispKey, kindTxt, title.isEmpty() ? kindTxt : title, mon);
        auto *item = new QListWidgetItem(rowText, m_hotkeysList);
        item->setData(Qt::UserRole, hb.id);
    }
}

} // namespace wayloom
