#include "HotkeyDialog.h"

#include "core/HotkeyManager.h"
#include "core/I18n.h"
#include "ui/UiIcons.h"

#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyCombination>
#include <QKeyEvent>
#include <QMessageBox>
#include <QScreen>
#include <QScrollArea>

namespace wayloom {

namespace {
QString dialogQss() {
    return QStringLiteral(R"qss(
        QDialog, QWidget { background:#181a1f; color:#e5e9f0; font-size:12px; }
        QLineEdit#HotkeyRecorder, QComboBox {
            background:#121316; border:1px solid #2e3440; border-radius:6px;
            padding:8px 10px; color:#f3f6fb; font-size:13px; font-weight:600;
        }
        QLineEdit#HotkeyRecorder:focus, QComboBox:focus { border-color:#5b9bf8; }
        QComboBox::drop-down { border:none; width:22px; }
        QPushButton {
            background:#242832; border:1px solid #303643; border-radius:5px;
            padding:6px 13px; color:#dce1ea; font-weight:600;
        }
        QPushButton:hover { background:#2d323e; border-color:#444d5e; color:#ffffff; }
        QPushButton:pressed { background:#1d2028; }
        QPushButton:disabled { color:#666d7a; background:#1c1f26; border-color:#262a33; }
        QPushButton#PrimaryBtn { background:#3b82f6; border-color:#3b82f6; color:#ffffff; }
        QPushButton#PrimaryBtn:hover { background:#4f8ff7; border-color:#4f8ff7; }
        QPushButton#PrimaryBtn:disabled { background:#1e2636; border-color:#2a3447; color:#647084; }
        QPushButton#DangerBtn { background:#2c1c20; border-color:#5c2832; color:#fca5a5; }
        QPushButton#DangerBtn:hover { background:#3c2228; border-color:#8a3444; color:#fecaca; }
        QPushButton#DangerBtn:disabled { background:#1c1f26; border-color:#262a33; color:#666d7a; }
        QFrame#RowCard {
            background:#14161b; border:1px solid #262b35; border-radius:7px;
        }
        QLabel#KeyPill {
            background:#1f2737; border:1px solid #354769; border-radius:5px;
            color:#bfdbfe; font-weight:700; padding:3px 9px; font-size:11px;
        }
        QLabel#EmptyPill {
            background:#181b21; border:1px solid #282d37; border-radius:5px;
            color:#767f8e; font-weight:600; padding:3px 9px; font-size:11px;
        }
        QCheckBox { spacing:8px; color:#fcd34d; font-size:11px; font-weight:600; }
        QCheckBox::indicator { width:15px; height:15px; border:1px solid #8a5a19; border-radius:4px; background:#121316; }
        QCheckBox::indicator:checked { background:#d97706; border-color:#f59e0b; image: url(:/icons/check.png); }
        QScrollArea { border:none; background:transparent; }
    )qss");
}
} // namespace

// ================= HotkeyRecorderEdit =================

HotkeyRecorderEdit::HotkeyRecorderEdit(QWidget *parent)
    : QLineEdit(parent) {
    setObjectName(QStringLiteral("HotkeyRecorder"));
    setReadOnly(true);
    setPlaceholderText(L("hk.recorder_placeholder"));
}

void HotkeyRecorderEdit::setKeySequence(const QKeySequence &seq) {
    if (m_sequence != seq) {
        m_sequence = seq;
        setText(HotkeyManager::formatForDisplay(m_sequence));
        Q_EMIT keySequenceChanged(m_sequence);
    } else {
        setText(HotkeyManager::formatForDisplay(m_sequence));
    }
}

void HotkeyRecorderEdit::keyPressEvent(QKeyEvent *event) {
    const int k = event->key();
    const Qt::KeyboardModifiers mods = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);

    // Show live modifier preview while modifier keys are held down
    if (k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt ||
        k == Qt::Key_Meta || k == Qt::Key_AltGr || k == Qt::Key_Super_L || k == Qt::Key_Super_R) {
        Qt::KeyboardModifiers previewMods = mods;
        if (k == Qt::Key_Control) previewMods |= Qt::ControlModifier;
        else if (k == Qt::Key_Alt || k == Qt::Key_AltGr) previewMods |= Qt::AltModifier;
        else if (k == Qt::Key_Shift) previewMods |= Qt::ShiftModifier;
        else if (k == Qt::Key_Meta || k == Qt::Key_Super_L || k == Qt::Key_Super_R) previewMods |= Qt::MetaModifier;

        QKeySequence dummy(QKeyCombination(previewMods, Qt::Key_F1));
        QString preview = HotkeyManager::formatForDisplay(dummy);
        if (preview.endsWith(QLatin1String("F1"))) {
            preview.chop(2);
            preview += QStringLiteral("...");
            setText(preview);
        }
        event->accept();
        return;
    }

    if (k == Qt::Key_unknown) {
        event->ignore();
        return;
    }

    Qt::Key cleanKey = static_cast<Qt::Key>(k);
    if (cleanKey == Qt::Key_Backtab) {
        cleanKey = Qt::Key_Tab;
    }
    setKeySequence(QKeySequence(QKeyCombination(mods, cleanKey)));
    event->accept();
}

void HotkeyRecorderEdit::keyReleaseEvent(QKeyEvent *event) {
    const int k = event->key();
    if (k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt ||
        k == Qt::Key_Meta || k == Qt::Key_AltGr || k == Qt::Key_Super_L || k == Qt::Key_Super_R) {
        setText(HotkeyManager::formatForDisplay(m_sequence));
    }
    event->accept();
}

// ================= HotkeyCaptureDialog =================

HotkeyCaptureDialog::HotkeyCaptureDialog(WallpaperManager *manager,
                                         const HotkeyBinding &initialBinding,
                                         bool showScreenSelector,
                                         QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_binding(initialBinding) {
    setWindowTitle(L("hk.assign_title"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/wayloom.png")));
    setMinimumWidth(480);
    setStyleSheet(dialogQss());

    if (m_manager && m_manager->hotkeyManager()) {
        m_manager->hotkeyManager()->setGlobalShortcutsBlocked(true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(12);

    auto *header = new QLabel(this);
    QString kindTxt = L("hk.kind_wallpaper");
    if (m_binding.kind == QLatin1String("playlist")) kindTxt = L("hk.kind_playlist");
    else if (m_binding.kind == QLatin1String("playlist_toggle")) kindTxt = L("hk.kind_pl_toggle");
    else if (m_binding.kind == QLatin1String("playlist_next")) kindTxt = L("hk.kind_pl_next");
    const QString targetTitle = m_manager
                                    ? m_manager->displayLabelForHotkey(m_binding)
                                    : (m_binding.label.isEmpty() ? m_binding.target : m_binding.label);
    const bool isBuiltinPlAction = (m_binding.kind == QLatin1String("playlist_toggle") ||
                                    m_binding.kind == QLatin1String("playlist_next"));
    header->setText((isBuiltinPlAction || targetTitle.isEmpty() || targetTitle == kindTxt)
                        ? kindTxt
                        : QStringLiteral("%1:  %2").arg(kindTxt, targetTitle));
    header->setWordWrap(true);
    header->setStyleSheet(QStringLiteral("font-size:13px; font-weight:700; color:#eef2f7;"));
    root->addWidget(header);

    auto *hint = new QLabel(L("hk.press_prompt"), this);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color:#9aa2b0; font-size:11px;"));
    root->addWidget(hint);

    m_keyEdit = new HotkeyRecorderEdit(this);
    if (!m_binding.keySequence.isEmpty()) {
        m_keyEdit->setKeySequence(QKeySequence::fromString(m_binding.keySequence, QKeySequence::PortableText));
    }
    connect(m_keyEdit, &HotkeyRecorderEdit::keySequenceChanged, this, &HotkeyCaptureDialog::onKeyChanged);
    root->addWidget(m_keyEdit);

    m_warnLabel = new QLabel(this);
    m_warnLabel->setWordWrap(true);
    m_warnLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    m_warnLabel->setStyleSheet(QStringLiteral(
        "background:#2b2113; border:1px solid #78521c; border-radius:6px; "
        "padding:8px 10px; color:#fcd34d; font-size:11px;"));
    m_warnLabel->hide();
    root->addWidget(m_warnLabel);

    m_confirmCommonCheck = new QCheckBox(L("hk.confirm_common_risk"), this);
    m_confirmCommonCheck->hide();
    connect(m_confirmCommonCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_requiresCommonConfirm && m_saveBtn) {
            m_saveBtn->setEnabled(checked);
        }
    });
    root->addWidget(m_confirmCommonCheck);

    if (showScreenSelector) {
        auto *scrRow = new QHBoxLayout();
        scrRow->setSpacing(8);
        auto *scrLbl = new QLabel(L("hk.target_monitor"), this);
        scrLbl->setStyleSheet(QStringLiteral("color:#b6becb; font-weight:600;"));
        m_screenCombo = new QComboBox(this);
        if (m_manager && m_manager->displayMode() != DisplayMode::PerMonitor) {
            m_screenCombo->addItem(L("hk.monitor_shared"), QString());
            m_screenCombo->setEnabled(false);
        } else {
            m_screenCombo->addItem(L("hk.monitor_active"), QString());
            for (QScreen *s : QGuiApplication::screens()) {
                if (!s) continue;
                const QSize phys = WallpaperManager::physicalResolutionForScreen(s);
                m_screenCombo->addItem(
                    QStringLiteral("%1 (%2x%3)").arg(s->name()).arg(phys.width()).arg(phys.height()),
                    s->name());
            }
            const int idx = m_screenCombo->findData(m_binding.screenName);
            if (idx >= 0) m_screenCombo->setCurrentIndex(idx);
        }
        scrRow->addWidget(scrLbl);
        scrRow->addWidget(m_screenCombo, 1);
        root->addLayout(scrRow);
    }

    if (m_manager && m_manager->hotkeyManager()) {
        auto *backendLbl = new QLabel(
            L("hk.backend_label").arg(m_manager->hotkeyManager()->backendDisplayName()), this);
        backendLbl->setWordWrap(true);
        backendLbl->setStyleSheet(QStringLiteral("color:#7f8898; font-size:11px;"));
        root->addWidget(backendLbl);
    }

    auto *btns = new QHBoxLayout();
    btns->setSpacing(8);

    m_clearBtn = new QPushButton(L("hk.clear"), this);
    m_clearBtn->setObjectName(QStringLiteral("DangerBtn"));
    m_clearBtn->setEnabled(!m_binding.keySequence.isEmpty());
    connect(m_clearBtn, &QPushButton::clicked, this, [this]() {
        m_cleared = true;
        accept();
    });

    auto *cancelBtn = new QPushButton(L("btn.cancel"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    m_saveBtn = new QPushButton(L("pl.save"), this);
    m_saveBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_saveBtn->setEnabled(!m_keyEdit->keySequence().isEmpty());
    connect(m_saveBtn, &QPushButton::clicked, this, &QDialog::accept);

    btns->addWidget(m_clearBtn);
    btns->addStretch(1);
    btns->addWidget(cancelBtn);
    btns->addWidget(m_saveBtn);
    root->addLayout(btns);

    m_keyEdit->setFocus();
    onKeyChanged(m_keyEdit->keySequence());
}

HotkeyCaptureDialog::~HotkeyCaptureDialog() {
    if (m_manager && m_manager->hotkeyManager()) {
        m_manager->hotkeyManager()->setGlobalShortcutsBlocked(false);
    }
}

void HotkeyCaptureDialog::onKeyChanged(const QKeySequence &seq) {
    const QString seqStr = seq.toString(QKeySequence::PortableText);
    m_saveBtn->setEnabled(false);
    m_warnLabel->hide();
    m_requiresCommonConfirm = false;
    if (m_confirmCommonCheck) {
        const QSignalBlocker blk(m_confirmCommonCheck);
        m_confirmCommonCheck->setChecked(false);
        m_confirmCommonCheck->hide();
    }

    if (seqStr.isEmpty() || !m_manager) {
        layout()->activate();
        adjustSize();
        return;
    }

    QString unsafeReason;
    if (!HotkeyManager::isSafeGlobalShortcut(seq, &unsafeReason)) {
        m_warnLabel->setStyleSheet(QStringLiteral(
            "background:#35181c; border:1px solid #8f303c; border-radius:6px; "
            "padding:8px 10px; color:#fca5a5; font-size:11px;"));
        m_warnLabel->setText(unsafeReason);
        m_warnLabel->show();
        layout()->activate();
        adjustSize();
        return;
    }

    QStringList warnings;
    const QString commonWarn = HotkeyManager::commonShortcutWarning(seq);
    if (!commonWarn.isEmpty()) {
        m_requiresCommonConfirm = true;
        warnings.append(commonWarn);
    }

    const QString owner = m_manager->hotkeyConflictOwner(seqStr, m_binding.id);
    if (!owner.isEmpty()) {
        warnings.append(L("hk.warn_internal_conflict").arg(owner));
    }

    const QString currentNorm = QKeySequence::fromString(m_binding.keySequence, QKeySequence::PortableText)
                                    .toString(QKeySequence::PortableText);
    if (seqStr != currentNorm && m_manager->hotkeyManager() &&
        !m_manager->hotkeyManager()->isKeyAvailableGlobally(seq)) {
        warnings.append(L("hk.warn_system_conflict"));
    }

    if (m_requiresCommonConfirm) {
        m_warnLabel->setStyleSheet(QStringLiteral(
            "background:#351f14; border:1px solid #b45309; border-radius:6px; "
            "padding:8px 10px; color:#fde68a; font-size:11px;"));
        if (m_confirmCommonCheck) {
            m_confirmCommonCheck->show();
        }
        m_saveBtn->setEnabled(false);
    } else {
        m_warnLabel->setStyleSheet(QStringLiteral(
            "background:#2b2113; border:1px solid #78521c; border-radius:6px; "
            "padding:7px 10px; color:#fcd34d; font-size:11px;"));
        m_saveBtn->setEnabled(true);
    }

    if (!warnings.isEmpty()) {
        m_warnLabel->setText(warnings.join(QLatin1Char('\n')));
        m_warnLabel->show();
    }
    layout()->activate();
    adjustSize();
}

HotkeyBinding HotkeyCaptureDialog::resultBinding() const {
    HotkeyBinding out = m_binding;
    out.keySequence = m_cleared ? QString() : m_keyEdit->keySequence().toString(QKeySequence::PortableText);
    if (m_screenCombo && m_screenCombo->isEnabled()) {
        out.screenName = m_screenCombo->currentData().toString();
    } else if (m_manager && m_manager->displayMode() != DisplayMode::PerMonitor) {
        out.screenName.clear();
    }
    return out;
}

bool HotkeyCaptureDialog::editAndApply(WallpaperManager *manager,
                                       const HotkeyBinding &initialBinding,
                                       bool showScreenSelector,
                                       QWidget *parent) {
    if (!manager) return false;
    HotkeyCaptureDialog dlg(manager, initialBinding, showScreenSelector, parent);
    if (dlg.exec() != QDialog::Accepted) {
        return false;
    }
    if (dlg.wasCleared() || dlg.resultBinding().keySequence.isEmpty()) {
        manager->removeHotkeyById(initialBinding.id);
        return true;
    }
    manager->setHotkeyBinding(dlg.resultBinding());
    return true;
}

// ================= PlaylistHotkeysDialog =================

PlaylistHotkeysDialog::PlaylistHotkeysDialog(WallpaperManager *manager,
                                             const QString &activeScreenName,
                                             QWidget *parent)
    : QDialog(parent)
    , m_manager(manager)
    , m_activeScreenName(activeScreenName) {
    setWindowTitle(L("hk.pl_dialog_title"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/wayloom.png")));
    resize(600, 480);
    setStyleSheet(dialogQss());

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 16);
    root->setSpacing(12);

    auto *intro = new QLabel(L("hk.pl_dialog_desc"), this);
    intro->setWordWrap(true);
    intro->setStyleSheet(QStringLiteral("color:#9aa2b0; font-size:11px;"));
    root->addWidget(intro);

    // Section 1: Active playlist playback shortcuts
    auto *actTitle = new QLabel(I18n::instance().toUpper(L("hk.sec_active_pl")), this);
    actTitle->setStyleSheet(QStringLiteral("color:#8b93a1; font-size:10px; font-weight:700; letter-spacing:0.6px;"));
    root->addWidget(actTitle);

    m_activeRowsLayout = new QVBoxLayout();
    m_activeRowsLayout->setSpacing(6);
    root->addLayout(m_activeRowsLayout);

    // Section 2: Saved named playlists
    auto *savedHead = new QHBoxLayout();
    auto *savedTitle = new QLabel(I18n::instance().toUpper(L("hk.sec_saved_pl")), this);
    savedTitle->setStyleSheet(QStringLiteral("color:#8b93a1; font-size:10px; font-weight:700; letter-spacing:0.6px;"));

    m_saveCurrentBtn = new QPushButton(L("hk.save_current_pl"), this);
    m_saveCurrentBtn->setIcon(UiIcons::icon(UiIcons::Name::Save, QColor(0xc8, 0xd0, 0xdc), 13));
    m_saveCurrentBtn->setIconSize(QSize(13, 13));
    connect(m_saveCurrentBtn, &QPushButton::clicked, this, [this]() {
        if (!m_manager) return;
        const PlaylistConfig &pc = m_manager->playlistConfigForScreen(m_activeScreenName);
        if (pc.items.isEmpty()) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, L("pl.save"), L("pl.save_prompt"),
                                                   QLineEdit::Normal, L("pl.default_name"), &ok);
        const QString trimmed = name.trimmed();
        if (ok && !trimmed.isEmpty()) {
            m_manager->config().playlist.savedPlaylists.insert(trimmed, pc.items);
            m_manager->saveConfig();
            rebuildRows();
        }
    });

    savedHead->addWidget(savedTitle);
    savedHead->addStretch(1);
    savedHead->addWidget(m_saveCurrentBtn);
    root->addLayout(savedHead);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto *savedContainer = new QWidget(scroll);
    m_savedRowsLayout = new QVBoxLayout(savedContainer);
    m_savedRowsLayout->setContentsMargins(0, 0, 4, 0);
    m_savedRowsLayout->setSpacing(6);
    scroll->setWidget(savedContainer);
    root->addWidget(scroll, 1);

    auto *footer = new QHBoxLayout();
    m_backendLabel = new QLabel(this);
    m_backendLabel->setStyleSheet(QStringLiteral("color:#7f8898; font-size:11px;"));
    if (m_manager && m_manager->hotkeyManager()) {
        m_backendLabel->setText(L("hk.backend_label").arg(m_manager->hotkeyManager()->backendDisplayName()));
    }
    auto *closeBtn = new QPushButton(L("btn.ok"), this);
    closeBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(m_backendLabel, 1);
    footer->addWidget(closeBtn);
    root->addLayout(footer);

    rebuildRows();
}

QWidget *PlaylistHotkeysDialog::makeActionRow(const QString &title,
                                              const QString &subtitle,
                                              const HotkeyBinding &currentBinding,
                                              const std::function<void()> &onEdit,
                                              const std::function<void()> &onClear,
                                              const std::function<void()> &onPlay,
                                              const std::function<void()> &onDeletePlaylist) {
    auto *card = new QFrame(this);
    card->setObjectName(QStringLiteral("RowCard"));
    auto *lay = new QHBoxLayout(card);
    lay->setContentsMargins(10, 8, 10, 8);
    lay->setSpacing(8);

    auto *info = new QVBoxLayout();
    info->setSpacing(2);
    auto *titleLbl = new QLabel(title, card);
    titleLbl->setStyleSheet(QStringLiteral("font-weight:700; color:#eef2f7; background:transparent;"));
    auto *subLbl = new QLabel(subtitle, card);
    subLbl->setStyleSheet(QStringLiteral("color:#8b93a1; font-size:11px; background:transparent;"));
    info->addWidget(titleLbl);
    info->addWidget(subLbl);
    lay->addLayout(info, 1);

    const bool hasKey = !currentBinding.keySequence.isEmpty();
    auto *pill = new QLabel(hasKey ? HotkeyManager::formatForDisplay(currentBinding.keySequence) : L("hk.unassigned"), card);
    pill->setObjectName(hasKey ? QStringLiteral("KeyPill") : QStringLiteral("EmptyPill"));
    lay->addWidget(pill);

    if (onPlay) {
        auto *playBtn = new QPushButton(card);
        playBtn->setToolTip(L("pl.play"));
        playBtn->setFixedSize(30, 28);
        playBtn->setIcon(UiIcons::icon(UiIcons::Name::Play, QColor(0x93, 0xc5, 0xfd), 13));
        connect(playBtn, &QPushButton::clicked, this, onPlay);
        lay->addWidget(playBtn);
    }

    auto *editBtn = new QPushButton(hasKey ? L("hk.change") : L("hk.assign"), card);
    editBtn->setIcon(UiIcons::icon(UiIcons::Name::Keyboard, QColor(0xd2, 0xd9, 0xe5), 13));
    editBtn->setIconSize(QSize(13, 13));
    connect(editBtn, &QPushButton::clicked, this, onEdit);
    lay->addWidget(editBtn);

    if (hasKey && onClear) {
        auto *clrBtn = new QPushButton(card);
        clrBtn->setToolTip(L("hk.clear"));
        clrBtn->setFixedSize(30, 28);
        clrBtn->setIcon(UiIcons::icon(UiIcons::Name::Reset, QColor(0xfc, 0xa5, 0xa5), 13));
        connect(clrBtn, &QPushButton::clicked, this, onClear);
        lay->addWidget(clrBtn);
    }

    if (onDeletePlaylist) {
        auto *delBtn = new QPushButton(card);
        delBtn->setObjectName(QStringLiteral("DangerBtn"));
        delBtn->setToolTip(L("hk.delete_pl"));
        delBtn->setFixedSize(30, 28);
        delBtn->setIcon(UiIcons::icon(UiIcons::Name::Trash, QColor(0xfc, 0xa5, 0xa5), 13));
        connect(delBtn, &QPushButton::clicked, this, onDeletePlaylist);
        lay->addWidget(delBtn);
    }

    return card;
}

void PlaylistHotkeysDialog::rebuildRows() {
    auto clearLayout = [](QVBoxLayout *lay) {
        while (QLayoutItem *child = lay->takeAt(0)) {
            if (auto *w = child->widget()) {
                w->hide();
                w->setParent(nullptr);
                w->deleteLater();
            }
            delete child;
        }
    };

    clearLayout(m_activeRowsLayout);
    clearLayout(m_savedRowsLayout);

    if (!m_manager) return;

    const PlaylistConfig &curPc = m_manager->playlistConfigForScreen(m_activeScreenName);
    m_saveCurrentBtn->setEnabled(!curPc.items.isEmpty());

    // 1) Active playlist toggle
    {
        const QString id = HotkeyManager::activePlaylistToggleId();
        HotkeyBinding b = m_manager->hotkeyById(id);
        if (b.id.isEmpty()) {
            b.id = id;
            b.kind = QStringLiteral("playlist_toggle");
            b.label = L("hk.kind_pl_toggle");
        }
        m_activeRowsLayout->addWidget(makeActionRow(
            L("hk.kind_pl_toggle"),
            b.screenName.isEmpty() ? L("hk.monitor_active") : b.screenName,
            b,
            [this, b]() {
                if (HotkeyCaptureDialog::editAndApply(m_manager, b, true, this)) {
                    rebuildRows();
                }
            },
            [this, id]() {
                m_manager->removeHotkeyById(id);
                rebuildRows();
            }));
    }

    // 2) Active playlist next wallpaper
    {
        const QString id = HotkeyManager::activePlaylistNextId();
        HotkeyBinding b = m_manager->hotkeyById(id);
        if (b.id.isEmpty()) {
            b.id = id;
            b.kind = QStringLiteral("playlist_next");
            b.label = L("hk.kind_pl_next");
        }
        m_activeRowsLayout->addWidget(makeActionRow(
            L("hk.kind_pl_next"),
            b.screenName.isEmpty() ? L("hk.monitor_active") : b.screenName,
            b,
            [this, b]() {
                if (HotkeyCaptureDialog::editAndApply(m_manager, b, true, this)) {
                    rebuildRows();
                }
            },
            [this, id]() {
                m_manager->removeHotkeyById(id);
                rebuildRows();
            }));
    }

    // 3) Saved named playlists
    const auto saved = m_manager->config().playlist.savedPlaylists;
    if (saved.isEmpty()) {
        auto *emptyLbl = new QLabel(L("hk.no_saved_pl"), this);
        emptyLbl->setWordWrap(true);
        emptyLbl->setAlignment(Qt::AlignCenter);
        emptyLbl->setStyleSheet(QStringLiteral(
            "color:#7a8291; padding:24px 16px; background:#14161b; "
            "border:1px dashed #2b303c; border-radius:7px;"));
        m_savedRowsLayout->addWidget(emptyLbl);
    } else {
        for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
            const QString plName = it.key();
            const int count = it.value().size();
            HotkeyBinding b = m_manager->hotkeyForPlaylist(plName);
            if (b.id.isEmpty()) {
                b.id = HotkeyManager::makePlaylistId(plName);
                b.kind = QStringLiteral("playlist");
                b.target = plName;
                b.label = plName;
            }
            const QString monTxt = b.screenName.isEmpty() ? L("hk.monitor_active") : b.screenName;
            const QString sub = L("hk.pl_row_sub").arg(count).arg(monTxt);
            const QString bindingId = b.id;

            m_savedRowsLayout->addWidget(makeActionRow(
                plName,
                sub,
                b,
                [this, b]() {
                    if (HotkeyCaptureDialog::editAndApply(m_manager, b, true, this)) {
                        rebuildRows();
                    }
                },
                [this, bindingId]() {
                    m_manager->removeHotkeyById(bindingId);
                    rebuildRows();
                },
                [this, plName, b]() {
                    m_manager->startNamedPlaylist(plName, b.screenName.isEmpty() ? m_activeScreenName : b.screenName);
                },
                [this, plName]() {
                    m_manager->deleteSavedPlaylist(plName);
                    rebuildRows();
                }));
        }
    }
    m_savedRowsLayout->addStretch(1);
}

} // namespace wayloom
