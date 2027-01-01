#include "MonitorDialog.h"

#include "core/I18n.h"
#include "ui/UiIcons.h"

#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScreen>
#include <QVBoxLayout>

namespace wayloom {

// ================= MonitorLayoutWidget =================

MonitorLayoutWidget::MonitorLayoutWidget(WallpaperManager *manager, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager) {
    setMinimumSize(560, 260);
    setCursor(Qt::PointingHandCursor);
    refresh();
}

void MonitorLayoutWidget::setSelectedScreenName(const QString &name) {
    if (m_selectedScreen != name) {
        m_selectedScreen = name;
        update();
    }
}

void MonitorLayoutWidget::refresh() {
    recomputeLayout();
    update();
}

void MonitorLayoutWidget::recomputeLayout() {
    m_tiles.clear();
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        return;
    }

    if (m_selectedScreen.isEmpty()) {
        m_selectedScreen = QGuiApplication::primaryScreen()
                               ? QGuiApplication::primaryScreen()->name()
                               : screens.first()->name();
    }

    QRect total;
    for (QScreen *s : screens) {
        total = total.united(s->geometry());
    }
    if (total.width() <= 0 || total.height() <= 0) {
        return;
    }

    const qreal pad = 22.0;
    const qreal availW = qMax(100.0, width() - pad * 2.0);
    const qreal availH = qMax(100.0, height() - pad * 2.0);
    const qreal scale = qMin(availW / total.width(), availH / total.height());

    const qreal drawnW = total.width() * scale;
    const qreal drawnH = total.height() * scale;
    const qreal offX = (width() - drawnW) * 0.5;
    const qreal offY = (height() - drawnH) * 0.5;

    for (int i = 0; i < screens.size(); ++i) {
        QScreen *s = screens[i];
        const QRect g = s->geometry();
        QRectF r(
            offX + (g.x() - total.x()) * scale,
            offY + (g.y() - total.y()) * scale,
            g.width() * scale,
            g.height() * scale
        );
        r = r.adjusted(4.0, 4.0, -4.0, -4.0);

        const QSize phys = WallpaperManager::physicalResolutionForScreen(s);
        ScreenTileRect tile;
        tile.name = s->name();
        tile.resolutionLabel = QStringLiteral("%1x%2, %3").arg(phys.width()).arg(phys.height()).arg(s->name());
        tile.rect = r;
        tile.muteBtnRect = QRectF(r.left() + 8.0, r.bottom() - 32.0, 26.0, 24.0);
        tile.index = i + 1;
        m_tiles.append(tile);
    }
}

void MonitorLayoutWidget::paintEvent(QPaintEvent *) {
    recomputeLayout();

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // Recessed container background
    p.setPen(QPen(QColor(0x28, 0x2c, 0x34), 1.0));
    p.setBrush(QColor(0x12, 0x13, 0x16));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8.0, 8.0);

    const DisplayMode mode = m_manager ? m_manager->displayMode() : DisplayMode::PerMonitor;

    for (const ScreenTileRect &t : m_tiles) {
        const bool selected = (t.name == m_selectedScreen);
        QPainterPath clip;
        clip.addRoundedRect(t.rect, 6.0, 6.0);
        p.save();
        p.setClipPath(clip);

        // Background or active wallpaper preview thumbnail
        p.fillRect(t.rect, QColor(0x20, 0x24, 0x2d));
        if (m_manager) {
            const WallpaperItem active = m_manager->activeWallpaper(t.name);
            if (active.isValid() && !active.previewPath.isEmpty() && QFileInfo::exists(active.previewPath)) {
                QPixmap px(active.previewPath);
                if (!px.isNull()) {
                    const QPixmap scaled = px.scaled(t.rect.size().toSize(),
                                                     Qt::KeepAspectRatioByExpanding,
                                                     Qt::SmoothTransformation);
                    const int sx = qMax(0, (scaled.width() - static_cast<int>(t.rect.width())) / 2);
                    const int sy = qMax(0, (scaled.height() - static_cast<int>(t.rect.height())) / 2);
                    p.drawPixmap(t.rect.toRect(),
                                 scaled.copy(sx, sy,
                                             qMin(static_cast<int>(t.rect.width()), scaled.width()),
                                             qMin(static_cast<int>(t.rect.height()), scaled.height())));
                    p.fillRect(t.rect, QColor(12, 14, 18, 95));
                }
            }
        }

        // Top-left resolution + screen name pill
        QFont pillFont = font();
        pillFont.setPointSize(8);
        pillFont.setWeight(QFont::DemiBold);
        p.setFont(pillFont);
        QFontMetrics fm(pillFont);
        const int pw = fm.horizontalAdvance(t.resolutionLabel) + 14;
        const QRectF pillRect(t.rect.left() + 8.0, t.rect.top() + 8.0, qMin<qreal>(pw, t.rect.width() - 16.0), 20.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(16, 18, 22, 210));
        p.drawRoundedRect(pillRect, 4.0, 4.0);
        p.setPen(QColor(0xe5, 0xe9, 0xf0));
        p.drawText(pillRect.adjusted(6, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   fm.elidedText(t.resolutionLabel, Qt::ElideRight, static_cast<int>(pillRect.width()) - 12));

        // Center circular monitor badge ("1", "2", "C1" in Clone, "S1/S2" in Stretch)
        QString badgeTxt = QString::number(t.index);
        if (mode == DisplayMode::Clone && t.index > 1) {
            badgeTxt = QStringLiteral("C1");
        } else if (mode == DisplayMode::Stretch) {
            badgeTxt = QStringLiteral("S%1").arg(t.index);
        }
        const QPointF c = t.rect.center();
        p.setPen(Qt::NoPen);
        p.setBrush(selected ? QColor(0x3b, 0x82, 0xf6, 225) : QColor(24, 27, 34, 215));
        p.drawEllipse(c, 18.0, 18.0);
        QFont badgeFont = font();
        badgeFont.setPointSize(11);
        badgeFont.setBold(true);
        p.setFont(badgeFont);
        p.setPen(Qt::white);
        p.drawText(QRectF(c.x() - 18.0, c.y() - 18.0, 36.0, 36.0), Qt::AlignCenter, badgeTxt);

        // Bottom-left mute/unmute icon button
        const bool muted = m_manager && m_manager->isScreenMuted(t.name);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(16, 18, 22, 210));
        p.drawRoundedRect(t.muteBtnRect, 4.0, 4.0);
        const QIcon volIcon = UiIcons::icon(
            muted ? UiIcons::Name::VolumeOff : UiIcons::Name::VolumeOn,
            muted ? QColor(0xf2, 0x8b, 0x95) : QColor(0xe5, 0xe9, 0xf0), 15);
        volIcon.paint(&p, t.muteBtnRect.toRect(), Qt::AlignCenter);

        p.restore();

        // Crisp border outline
        p.setPen(selected ? QPen(QColor(0x5b, 0x9b, 0xf8), 2.2) : QPen(QColor(0x38, 0x3e, 0x4b), 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(t.rect, 6.0, 6.0);
    }
}

void MonitorLayoutWidget::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        const QPointF pos = event->position();
        for (const ScreenTileRect &t : m_tiles) {
            if (t.muteBtnRect.contains(pos)) {
                if (m_manager) {
                    const bool newMuted = !m_manager->isScreenMuted(t.name);
                    m_manager->setMuted(t.name, newMuted);
                    Q_EMIT muteToggled(t.name, newMuted);
                    update();
                }
                return;
            }
            if (t.rect.contains(pos)) {
                m_selectedScreen = t.name;
                update();
                Q_EMIT screenSelected(t.name);
                return;
            }
        }
    }
    QWidget::mousePressEvent(event);
}

void MonitorLayoutWidget::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        const QPointF pos = event->position();
        for (const ScreenTileRect &t : m_tiles) {
            if (t.rect.contains(pos) && !t.muteBtnRect.contains(pos)) {
                m_selectedScreen = t.name;
                Q_EMIT screenDoubleClicked(t.name);
                return;
            }
        }
    }
    QWidget::mouseDoubleClickEvent(event);
}

// ================= MonitorDialog =================

MonitorDialog::MonitorDialog(WallpaperManager *manager,
                             const QString &initialScreenName,
                             QWidget *parent)
    : QDialog(parent)
    , m_manager(manager) {
    setWindowTitle(L("mon.title"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/wayloom.png")));
    resize(640, 440);
    setStyleSheet(QStringLiteral(R"qss(
        QDialog, QWidget { background:#181a1f; color:#e5e9f0; font-size:12px; }
        QComboBox { background:#121316; border:1px solid #2b2f38; border-radius:5px; padding:6px 10px; color:#eceff4; }
        QComboBox:focus { border-color:#5b9bf8; }
        QPushButton { background:#242832; border:none; border-radius:5px; padding:7px 14px; color:#dce1ea; font-weight:600; }
        QPushButton:hover { background:#2d323e; color:#ffffff; }
        QPushButton#PrimaryBtn { background:#3b82f6; color:#ffffff; }
        QPushButton#PrimaryBtn:hover { background:#4f8ff7; }
        QPushButton#DangerBtn { background:#2d1b1e; color:#f28b95; }
        QPushButton#DangerBtn:hover { background:#3c2227; color:#ffb3ba; }
    )qss"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(12);

    auto *hdr = new QLabel(L("mon.title"), this);
    hdr->setAlignment(Qt::AlignCenter);
    hdr->setStyleSheet(QStringLiteral("font-size:18px; font-weight:700; color:#f1f4f9;"));
    root->addWidget(hdr);

    // Display Mode Selector (PerMonitor / Stretch / Clone)
    m_modeCombo = new QComboBox(this);
    m_modeCombo->addItem(L("mon.mode_per"), static_cast<int>(DisplayMode::PerMonitor));
    m_modeCombo->addItem(L("mon.mode_stretch"), static_cast<int>(DisplayMode::Stretch));
    m_modeCombo->addItem(L("mon.mode_clone"), static_cast<int>(DisplayMode::Clone));
    const int modeIdx = m_modeCombo->findData(static_cast<int>(m_manager->displayMode()));
    if (modeIdx >= 0) m_modeCombo->setCurrentIndex(modeIdx);
    connect(m_modeCombo, &QComboBox::currentIndexChanged, this, &MonitorDialog::onModeChanged);
    root->addWidget(m_modeCombo);

    // Profile Load / Save Row
    const QColor ink(0xc8, 0xd0, 0xdc);
    auto *profRow = new QHBoxLayout();
    profRow->setSpacing(8);
    m_loadProfileBtn = new QPushButton(L("mon.load_profile"), this);
    m_loadProfileBtn->setIcon(UiIcons::icon(UiIcons::Name::FolderOpen, ink, 14));
    m_saveProfileBtn = new QPushButton(L("mon.save_profile"), this);
    m_saveProfileBtn->setIcon(UiIcons::icon(UiIcons::Name::Save, ink, 14));
    connect(m_loadProfileBtn, &QPushButton::clicked, this, &MonitorDialog::onLoadProfile);
    connect(m_saveProfileBtn, &QPushButton::clicked, this, &MonitorDialog::onSaveProfile);
    profRow->addWidget(m_loadProfileBtn, 1);
    profRow->addWidget(m_saveProfileBtn, 1);
    root->addLayout(profRow);

    // Visual Monitor Layout Canvas
    m_canvas = new MonitorLayoutWidget(m_manager, this);
    m_canvas->setSelectedScreenName(initialScreenName);
    connect(m_canvas, &MonitorLayoutWidget::screenDoubleClicked, this, [this](const QString &name) {
        Q_EMIT screenChosen(name);
        accept();
    });
    root->addWidget(m_canvas, 1);

    // Bottom Actions
    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(8);
    actRow->addStretch(1);
    m_changeBtn = new QPushButton(L("mon.change_wp"), this);
    m_changeBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_removeBtn = new QPushButton(L("mon.remove_wp"), this);
    m_removeBtn->setObjectName(QStringLiteral("DangerBtn"));
    connect(m_changeBtn, &QPushButton::clicked, this, [this]() {
        Q_EMIT screenChosen(m_canvas->selectedScreenName());
        accept();
    });
    connect(m_removeBtn, &QPushButton::clicked, this, &MonitorDialog::onRemoveWallpaper);
    actRow->addWidget(m_changeBtn);
    actRow->addWidget(m_removeBtn);
    actRow->addStretch(1);
    root->addLayout(actRow);
}

QString MonitorDialog::selectedScreenName() const {
    return m_canvas ? m_canvas->selectedScreenName() : QString();
}

void MonitorDialog::onModeChanged(int idx) {
    if (idx < 0 || !m_manager) return;
    const auto mode = static_cast<DisplayMode>(m_modeCombo->itemData(idx).toInt());
    m_manager->setDisplayMode(mode);
    m_canvas->refresh();
}

void MonitorDialog::onLoadProfile() {
    if (!m_manager) return;
    const QStringList names = m_manager->config().monitorProfiles.keys();
    if (names.isEmpty()) {
        QMessageBox::information(this, L("mon.load_profile"), L("mon.no_profiles"));
        return;
    }
    bool ok = false;
    const QString choice = QInputDialog::getItem(this, L("mon.load_profile"),
                                                 L("mon.profile_load_prompt"),
                                                 names, 0, false, &ok);
    if (ok && !choice.isEmpty()) {
        m_manager->loadMonitorProfile(choice);
        const int modeIdx = m_modeCombo->findData(static_cast<int>(m_manager->displayMode()));
        if (modeIdx >= 0) m_modeCombo->setCurrentIndex(modeIdx);
        m_canvas->refresh();
    }
}

void MonitorDialog::onSaveProfile() {
    if (!m_manager) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, L("mon.save_profile"),
                                               L("mon.profile_name_prompt"),
                                               QLineEdit::Normal, QStringLiteral("Dual Monitor"), &ok);
    if (ok && !name.trimmed().isEmpty()) {
        m_manager->saveMonitorProfile(name.trimmed());
    }
}

void MonitorDialog::onRemoveWallpaper() {
    if (!m_manager) return;
    const QString target = m_canvas->selectedScreenName();
    if (!target.isEmpty()) {
        // Also forget the saved entry, otherwise the wallpaper returns on the next launch
        m_manager->clearScreenWallpaper(target);
        m_canvas->refresh();
    }
}

} // namespace wayloom
