#include "SettingsDialog.h"

#include "backends/ProtonBridgeBackend.h"
#include "core/I18n.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace wayloom {

SettingsDialog::SettingsDialog(WallpaperManager *manager, QWidget *parent)
    : QDialog(parent)
    , m_manager(manager) {
    setWindowTitle(L("set.title"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/wayloom.png")));
    resize(700, 520);
    setStyleSheet(QStringLiteral(R"qss(
        QDialog, QWidget { background:#141921; color:#dce6f0; font-size:12px; }
        QTabWidget::pane { border:1px solid #263140; background:#171d26; top:-1px; }
        QTabBar::tab {
            background:#1c232e; color:#8f9fb2; padding:9px 18px;
            border:1px solid #263140; border-bottom:none; margin-right:2px; font-weight:600;
        }
        QTabBar::tab:selected { background:#171d26; color:#ffffff; border-top:2px solid #38bdf8; }
        QComboBox, QListWidget, QPlainTextEdit {
            background:#0f131a; border:1px solid #2a3545; border-radius:3px; padding:6px; color:#e5eef6;
        }
        QPushButton {
            background:#202936; border:1px solid #324154; border-radius:3px;
            padding:6px 14px; color:#e5eef6; font-weight:600;
        }
        QPushButton:hover { background:#2a3647; border-color:#38bdf8; }
        QPushButton#OkBtn { background:#0284c7; border:1px solid #38bdf8; color:#ffffff; }
        QPushButton#OkBtn:hover { background:#0ea5e9; }
        QPushButton#AutoBtn { background:#164e63; border:1px solid #22d3ee; color:#e0f2fe; padding:8px 16px; }
        QPushButton#AutoBtn:hover { background:#0e7490; }
        QCheckBox { spacing:7px; color:#dce6f0; }
        QCheckBox::indicator {
            width:14px; height:14px; border:1px solid #435266; border-radius:3px; background:#0f131a;
        }
        QCheckBox::indicator:checked {
            background:#0284c7; border-color:#38bdf8;
            image: url(:/icons/check.png);
        }
    )qss"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    auto *tabs = new QTabWidget(this);

    // ================= TAB 1: PERFORMANCE & GPU =================
    auto *perfTab = new QWidget(tabs);
    auto *perfLayout = new QVBoxLayout(perfTab);
    perfLayout->setContentsMargins(14, 14, 14, 14);
    perfLayout->setSpacing(12);

    auto *autoBtn = new QPushButton(QStringLiteral("⚡ ") + L("set.auto_tune"), perfTab);
    autoBtn->setObjectName(QStringLiteral("AutoBtn"));
    connect(autoBtn, &QPushButton::clicked, this, &SettingsDialog::onAutoTuneClicked);
    perfLayout->addWidget(autoBtn);

    auto *perfForm = new QFormLayout();
    perfForm->setSpacing(10);

    m_qualityCombo = new QComboBox(perfTab);
    m_qualityCombo->addItem(QStringLiteral("Otomatik (Auto)"), QStringLiteral("auto"));
    m_qualityCombo->addItem(QStringLiteral("Düşük (Low • 30 FPS)"), QStringLiteral("low"));
    m_qualityCombo->addItem(QStringLiteral("Orta (Medium • 30-60 FPS)"), QStringLiteral("medium"));
    m_qualityCombo->addItem(QStringLiteral("Yüksek (High • 60 FPS)"), QStringLiteral("high"));
    m_qualityCombo->addItem(QStringLiteral("Ultra (Max FPS)"), QStringLiteral("ultra"));
    int qIdx = m_qualityCombo->findData(m_manager->config().qualityPreset);
    if (qIdx >= 0) m_qualityCombo->setCurrentIndex(qIdx);

    m_gpuCombo = new QComboBox(perfTab);
    m_gpuCombo->addItem(L("set.gpu_auto"), QString());
    for (const auto &g : m_manager->hardware().gpus) {
        const QString lbl = QStringLiteral("%1 [%2]%3")
                                .arg(g.name, g.pciId, g.discrete ? QStringLiteral(" ★ dGPU") : QStringLiteral(" (iGPU)"));
        m_gpuCombo->addItem(lbl, g.pciId);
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
    perfForm->addRow(L("set.gpu_select"), m_gpuCombo);
    perfForm->addRow(L("set.pause_battery"), m_batteryActionCombo);
    perfForm->addRow(L("set.pause_fullscreen"), m_fullscreenActionCombo);
    perfLayout->addLayout(perfForm);

    const auto &hw = m_manager->hardware();
    QStringList gpuLines;
    for (const auto &g : hw.gpus) {
        gpuLines.append(QStringLiteral("%1 (%2)").arg(g.name, g.pciId));
    }
    m_hwSummaryLabel = new QLabel(perfTab);
    m_hwSummaryLabel->setWordWrap(true);
    m_hwSummaryLabel->setStyleSheet(QStringLiteral("background:#0f131a; border:1px solid #263140; border-radius:4px; padding:10px; line-height:1.5;"));
    m_hwSummaryLabel->setText(QStringLiteral(
        "<b>Algılanan GPU:</b> %1<br>"
        "<b>Ekran Yenileme Hızı:</b> %2 Hz<br>"
        "<b>Güç Kaynağı:</b> %3<br>"
        "<b>Önerilen Profil:</b> %4 (%5 FPS • OpenGL/Vulkan GPU Aktif)"
    ).arg(
        gpuLines.isEmpty() ? QStringLiteral("OpenGL / Vulkan GPU") : gpuLines.join(QStringLiteral(" | ")),
        QString::number(hw.primaryRefreshHz),
        hw.hasBattery ? (hw.onBattery ? QStringLiteral("Pil (Dizüstü)") : QStringLiteral("Şarjda (Dizüstü)")) : QStringLiteral("Masaüstü AC"),
        hw.recommendedQuality.toUpper(),
        QString::number(hw.recommendedFps)
    ));
    perfLayout->addWidget(m_hwSummaryLabel);
    perfLayout->addStretch(1);

    tabs->addTab(perfTab, L("set.tab_perf").replace(QStringLiteral("&"), QStringLiteral("&&")));

    // ================= TAB 2: GENERAL & LANGUAGE =================
    auto *generalTab = new QWidget(tabs);
    auto *genLayout = new QVBoxLayout(generalTab);
    genLayout->setContentsMargins(14, 14, 14, 14);
    genLayout->setSpacing(10);

    auto *langForm = new QFormLayout();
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

    genLayout->addWidget(new QLabel(QStringLiteral("Ekstra Yerel Duvar Kağıdı Klasörleri:"), generalTab));
    m_folderList = new QListWidget(generalTab);
    for (const QString &dir : m_manager->config().customDirs) {
        m_folderList->addItem(dir);
    }
    genLayout->addWidget(m_folderList, 1);

    auto *folderBtns = new QHBoxLayout();
    auto *addBtn = new QPushButton(QStringLiteral("+ Klasör Ekle"), generalTab);
    auto *remBtn = new QPushButton(QStringLiteral("Seçiliyi Kaldır"), generalTab);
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
    engLayout->setContentsMargins(14, 14, 14, 14);
    engLayout->setSpacing(12);

    auto *form = new QFormLayout();
    form->setSpacing(10);

    m_protonCombo = new QComboBox(engineTab);
    if (m_manager->environment().protonRuntimes.isEmpty()) {
        m_protonCombo->addItem(QStringLiteral("Proton bulunamadı"), QString());
    } else {
        const ProtonRuntime &bestRt = m_manager->environment().protonRuntimes.first();
        m_protonCombo->addItem(
            QStringLiteral("Otomatik — Önerilen (%1)").arg(bestRt.name),
            QString());
        for (const ProtonRuntime &rt : m_manager->environment().protonRuntimes) {
            QStringList tags;
            if (rt.isVideoTextureSafe() && rt.hasFullMediaCodecs) {
                tags << QStringLiteral("Önerilen • Video Doku");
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
        if (m_manager->config().preferredProton.isEmpty()) {
            m_protonCombo->setCurrentIndex(0);
        } else {
            const int idx = m_protonCombo->findData(m_manager->config().preferredProton);
            m_protonCombo->setCurrentIndex(idx >= 0 ? idx : 0);
        }
    }

    m_headlessGamescopeCheck = new QCheckBox(L("set.headless"), engineTab);
    m_headlessGamescopeCheck->setChecked(m_manager->config().useHeadlessGamescope);

    form->addRow(L("set.proton"), m_protonCombo);
    form->addRow(QString(), m_headlessGamescopeCheck);
    engLayout->addLayout(form);

    const auto &env = m_manager->environment();
    auto mark = [](bool ok) {
        return ok ? QStringLiteral("<span style='color:#4ade80;'>Hazır</span>")
                  : QStringLiteral("<span style='color:#f87171;'>Bulunamadı</span>");
    };

    auto *diagLabel = new QLabel(engineTab);
    diagLabel->setWordWrap(true);
    diagLabel->setStyleSheet(QStringLiteral("background:#0f131a; border:1px solid #263140; border-radius:4px; padding:10px; line-height:1.5;"));
    diagLabel->setText(QStringLiteral(
        "<b>Wayland Oturumu:</b> %1 (LayerShellQt / wlr-layer-shell)<br>"
        "<b>Native Video:</b> %2 (libmpv OpenGL GPU)<br>"
        "<b>Native Web:</b> %3 (Qt6 Chromium GPU)<br>"
        "<b>Steam Wallpaper Engine:</b> %4<br>"
        "<b>Proton Sürümleri:</b> %5 (%6 adet)<br>"
        "<b>umu-run (SLR Köprüsü):</b> %7<br>"
        "<b>Gamescope + PipeWire:</b> %8<br>"
        "<b>linux-wallpaperengine:</b> %9"
    ).arg(
        QGuiApplication::platformName(),
        mark(true),
        mark(true),
        mark(!env.wallpaperEngineExe.isEmpty()),
        mark(!env.protonRuntimes.isEmpty()),
        QString::number(env.protonRuntimes.size()),
        mark(!env.umuRunPath.isEmpty()),
        mark(!env.gamescopePath.isEmpty()),
        mark(!env.linuxWallpaperEnginePath.isEmpty())
    ));
    engLayout->addWidget(diagLabel);
    engLayout->addStretch(1);

    tabs->addTab(engineTab, L("set.tab_engine").replace(QStringLiteral("&"), QStringLiteral("&&")));

    // ================= TAB 4: LOGS =================
    auto *logTab = new QWidget(tabs);
    auto *logLayout = new QVBoxLayout(logTab);
    logLayout->setContentsMargins(12, 12, 12, 12);
    logLayout->setSpacing(8);

    auto *logHeader = new QHBoxLayout();
    m_logSourceCombo = new QComboBox(logTab);
    m_logSourceCombo->addItem(QStringLiteral("Proton Köprüsü Logu (proton-bridge.log)"),
                              ProtonBridgeBackend::logFilePath());
    m_logSourceCombo->addItem(QStringLiteral("Uygulama Logu (wayloom.log)"),
                              ProtonBridgeBackend::appLogFilePath());
    connect(m_logSourceCombo, &QComboBox::currentIndexChanged, this, &SettingsDialog::refreshLogs);
    logHeader->addWidget(m_logSourceCombo);
    auto *refreshLogBtn = new QPushButton(L("btn.refresh"), logTab);
    auto *copyLogBtn = new QPushButton(QStringLiteral("Kopyala"), logTab);
    connect(refreshLogBtn, &QPushButton::clicked, this, &SettingsDialog::refreshLogs);
    connect(copyLogBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_logView->toPlainText());
    });
    logHeader->addStretch(1);
    logHeader->addWidget(refreshLogBtn);
    logHeader->addWidget(copyLogBtn);

    m_logView = new QPlainTextEdit(logTab);
    m_logView->setReadOnly(true);
    QFont mono(QStringLiteral("monospace"));
    mono.setPointSize(9);
    m_logView->setFont(mono);

    logLayout->addLayout(logHeader);
    logLayout->addWidget(m_logView, 1);
    tabs->addTab(logTab, L("set.tab_logs"));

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
        m_manager->config().qualityPreset = m_qualityCombo->currentData().toString();
        m_manager->config().preferredGpuPciId = m_gpuCombo->currentData().toString();
        m_manager->config().onBatteryAction = m_batteryActionCombo->currentData().toString();
        m_manager->config().onFullscreenAction = m_fullscreenActionCombo->currentData().toString();
        m_manager->config().language = m_languageCombo->currentData().toString();
        m_manager->config().autostart = m_autostartCheck->isChecked();
        m_manager->config().minimizeToTray = m_trayCheck->isChecked();
        m_manager->config().preferredProton = m_protonCombo->currentData().toString();
        m_manager->config().useHeadlessGamescope = m_headlessGamescopeCheck->isChecked();
        m_manager->saveConfig();
        ConfigManager::syncAutostartDesktopFile(m_manager->config().autostart);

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
}

void SettingsDialog::onAutoTuneClicked() {
    m_manager->applyAutoHardwarePreset();
    int qIdx = m_qualityCombo->findData(m_manager->config().qualityPreset);
    if (qIdx >= 0) m_qualityCombo->setCurrentIndex(qIdx);
    int bIdx = m_batteryActionCombo->findData(m_manager->config().onBatteryAction);
    if (bIdx >= 0) m_batteryActionCombo->setCurrentIndex(bIdx);
    m_gpuCombo->setCurrentIndex(0);
}

void SettingsDialog::onAddFolder() {
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Duvar Kağıdı Klasörü Seç"));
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
        m_logView->setPlainText(QString::fromUtf8(f.readAll()));
    } else {
        m_logView->setPlainText(QStringLiteral("Henüz log dosyası oluşturulmadı: ") + path);
    }
}

} // namespace wayloom
