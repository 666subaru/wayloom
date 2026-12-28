#include "HotkeyManager.h"

#include "I18n.h"

#include <QCryptographicHash>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QDateTime>
#include <QKeyCombination>
#include <QMetaType>
#include <QWidget>

namespace wayloom {

namespace {
constexpr auto kKgaService = "org.kde.kglobalaccel";
constexpr auto kKgaPath = "/kglobalaccel";
constexpr auto kKgaInterface = "org.kde.KGlobalAccel";
constexpr auto kKgaCompInterface = "org.kde.kglobalaccel.Component";
constexpr auto kComponentUnique = "wayloom";
constexpr auto kComponentFriendly = "Wayloom";
constexpr quint32 kKgaSetPresent = 2u;
constexpr quint32 kKgaNoAutoloading = 4u;

constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kPortalGsInterface = "org.freedesktop.portal.GlobalShortcuts";
constexpr auto kPortalReqInterface = "org.freedesktop.portal.Request";
} // namespace

struct KgaKeySequenceArg {
    QList<int> keys;
};

struct PortalShortcutArg {
    QString id;
    QVariantMap options;
};

inline QDBusArgument &operator<<(QDBusArgument &arg, const KgaKeySequenceArg &val) {
    arg.beginStructure();
    arg << val.keys;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, KgaKeySequenceArg &val) {
    arg.beginStructure();
    arg >> val.keys;
    arg.endStructure();
    return arg;
}

inline QDBusArgument &operator<<(QDBusArgument &arg, const PortalShortcutArg &val) {
    arg.beginStructure();
    arg << val.id << val.options;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, PortalShortcutArg &val) {
    arg.beginStructure();
    arg >> val.id >> val.options;
    arg.endStructure();
    return arg;
}

} // namespace wayloom

Q_DECLARE_METATYPE(wayloom::KgaKeySequenceArg)
Q_DECLARE_METATYPE(QList<wayloom::KgaKeySequenceArg>)
Q_DECLARE_METATYPE(wayloom::PortalShortcutArg)
Q_DECLARE_METATYPE(QList<wayloom::PortalShortcutArg>)

namespace wayloom {

namespace {
void registerDbusTypesOnce() {
    static bool registered = false;
    if (!registered) {
        qDBusRegisterMetaType<QList<int>>();
        qDBusRegisterMetaType<KgaKeySequenceArg>();
        qDBusRegisterMetaType<QList<KgaKeySequenceArg>>();
        qDBusRegisterMetaType<PortalShortcutArg>();
        qDBusRegisterMetaType<QList<PortalShortcutArg>>();
        registered = true;
    }
}

QString shortHash12(const QString &input) {
    const QByteArray digest = QCryptographicHash::hash(input.toUtf8(), QCryptographicHash::Sha1).toHex();
    return QString::fromLatin1(digest.left(12));
}

QString friendlyActionLabel(const HotkeyBinding &b) {
    if (b.kind == QLatin1String("wallpaper")) {
        if (b.privacyMasked) {
            const QString tag = b.id.startsWith(QLatin1String("wp_")) ? b.id.mid(3, 6) : b.id.left(6);
            return QStringLiteral("Wallpaper Shortcut [%1]").arg(tag);
        }
        return QStringLiteral("Wallpaper: %1").arg(b.label.isEmpty() ? b.target : b.label);
    }
    if (b.kind == QLatin1String("playlist")) {
        return QStringLiteral("Playlist: %1").arg(b.label.isEmpty() ? b.target : b.label);
    }
    if (b.kind == QLatin1String("playlist_toggle")) {
        return QStringLiteral("Playlist: Start / Stop");
    }
    if (b.kind == QLatin1String("playlist_next")) {
        return QStringLiteral("Playlist: Next Wallpaper");
    }
    return b.label.isEmpty() ? b.id : b.label;
}
} // namespace

HotkeyManager::HotkeyManager(QObject *parent)
    : QObject(parent) {
    registerDbusTypesOnce();
    detectBackend();
}

HotkeyManager::~HotkeyManager() {
    if (m_blocked) {
        setGlobalShortcutsBlocked(false);
    }
    if (m_backend == Backend::KGlobalAccel) {
        deactivateKgaActions();
    }
    if (m_backend == Backend::XdgPortal && !m_portalSessionPath.isEmpty()) {
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QString::fromLatin1(kPortalService),
            m_portalSessionPath,
            QStringLiteral("org.freedesktop.portal.Session"),
            QStringLiteral("Close"));
        QDBusConnection::sessionBus().call(msg, QDBus::NoBlock);
    }
    qDeleteAll(m_inAppShortcuts);
    m_inAppShortcuts.clear();
}

QString HotkeyManager::makeWallpaperId(const QString &storageKey) {
    return QStringLiteral("wp_") + shortHash12(storageKey);
}

QString HotkeyManager::makePlaylistId(const QString &playlistName) {
    return QStringLiteral("pl_") + shortHash12(playlistName);
}

QString HotkeyManager::activePlaylistToggleId() {
    return QStringLiteral("pl_active_toggle");
}

QString HotkeyManager::activePlaylistNextId() {
    return QStringLiteral("pl_active_next");
}

QString HotkeyManager::qtSequenceToXdgTrigger(const QKeySequence &seq) {
    if (seq.isEmpty()) {
        return {};
    }
    const QKeyCombination combo = seq[0];
    const Qt::KeyboardModifiers mods = combo.keyboardModifiers();
    const Qt::Key key = combo.key();

    QStringList parts;
    if (mods.testFlag(Qt::MetaModifier)) parts.append(QStringLiteral("LOGO"));
    if (mods.testFlag(Qt::ControlModifier)) parts.append(QStringLiteral("CTRL"));
    if (mods.testFlag(Qt::AltModifier)) parts.append(QStringLiteral("ALT"));
    if (mods.testFlag(Qt::ShiftModifier)) parts.append(QStringLiteral("SHIFT"));

    QString keyStr = QKeySequence(key).toString(QKeySequence::PortableText);
    if (keyStr.size() == 1) {
        keyStr = keyStr.toLower();
    } else if (key == Qt::Key_Space) {
        keyStr = QStringLiteral("space");
    } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        keyStr = QStringLiteral("Return");
    } else if (key == Qt::Key_Tab) {
        keyStr = QStringLiteral("Tab");
    } else if (key == Qt::Key_Escape) {
        keyStr = QStringLiteral("Escape");
    } else if (key == Qt::Key_Backspace) {
        keyStr = QStringLiteral("BackSpace");
    } else if (key == Qt::Key_Delete) {
        keyStr = QStringLiteral("Delete");
    } else if (key == Qt::Key_Left) {
        keyStr = QStringLiteral("Left");
    } else if (key == Qt::Key_Right) {
        keyStr = QStringLiteral("Right");
    } else if (key == Qt::Key_Up) {
        keyStr = QStringLiteral("Up");
    } else if (key == Qt::Key_Down) {
        keyStr = QStringLiteral("Down");
    }
    if (keyStr.isEmpty()) {
        return {};
    }
    parts.append(keyStr);
    return parts.join(QLatin1Char('+'));
}

bool HotkeyManager::isSafeGlobalShortcut(const QKeySequence &seq, QString *reasonOut) {
    if (seq.isEmpty()) {
        if (reasonOut) *reasonOut = L("hk.err_unsafe_key");
        return false;
    }

    const QKeyCombination combo = seq[0];
    const Qt::Key key = combo.key();
    const Qt::KeyboardModifiers mods = combo.keyboardModifiers();

    // Reject unknown or bare modifier/lock keys
    if (key == Qt::Key_unknown ||
        key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Meta ||
        key == Qt::Key_Alt || key == Qt::Key_AltGr || key == Qt::Key_CapsLock ||
        key == Qt::Key_NumLock || key == Qt::Key_ScrollLock ||
        key == Qt::Key_Super_L || key == Qt::Key_Super_R ||
        key == Qt::Key_Hyper_L || key == Qt::Key_Hyper_R) {
        if (reasonOut) *reasonOut = L("hk.err_unsafe_key");
        return false;
    }

    // Any combo with Ctrl, Alt, or Meta is safe as a global shortcut
    const bool hasPrimaryMod = mods.testFlag(Qt::ControlModifier) ||
                               mods.testFlag(Qt::AltModifier) ||
                               mods.testFlag(Qt::MetaModifier);
    if (hasPrimaryMod) {
        return true;
    }

    // Without Ctrl/Alt/Meta (including bare keys and Shift-only), only allow F1-F35
    // and dedicated special/media/launch keys — never letters, digits, punctuation, or typing keys.
    if (key >= Qt::Key_F1 && key <= Qt::Key_F35) {
        return true;
    }
    switch (key) {
    case Qt::Key_Pause:
    case Qt::Key_Print:
    case Qt::Key_SysReq:
    case Qt::Key_Menu:
    case Qt::Key_VolumeDown:
    case Qt::Key_VolumeMute:
    case Qt::Key_VolumeUp:
    case Qt::Key_MediaPlay:
    case Qt::Key_MediaStop:
    case Qt::Key_MediaPrevious:
    case Qt::Key_MediaNext:
    case Qt::Key_MediaRecord:
    case Qt::Key_MediaPause:
    case Qt::Key_MediaTogglePlayPause:
    case Qt::Key_HomePage:
    case Qt::Key_Favorites:
    case Qt::Key_Search:
    case Qt::Key_LaunchMail:
    case Qt::Key_LaunchMedia:
    case Qt::Key_Launch0:
    case Qt::Key_Launch1:
    case Qt::Key_Launch2:
    case Qt::Key_Launch3:
    case Qt::Key_Launch4:
    case Qt::Key_Launch5:
    case Qt::Key_Launch6:
    case Qt::Key_Launch7:
    case Qt::Key_Launch8:
    case Qt::Key_Launch9:
    case Qt::Key_LaunchA:
    case Qt::Key_LaunchB:
    case Qt::Key_LaunchC:
    case Qt::Key_LaunchD:
    case Qt::Key_LaunchE:
    case Qt::Key_LaunchF:
    case Qt::Key_Calculator:
    case Qt::Key_Tools:
        return true;
    default:
        if (reasonOut) *reasonOut = L("hk.err_unsafe_key");
        return false;
    }
}

QString HotkeyManager::backendDisplayName() const {
    switch (m_backend) {
    case Backend::KGlobalAccel:
        return L("hk.backend_kga");
    case Backend::XdgPortal:
        return L("hk.backend_portal");
    case Backend::InAppOnly:
    default:
        return L("hk.backend_local");
    }
}

void HotkeyManager::detectBackend() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()) {
        m_backend = Backend::InAppOnly;
        return;
    }

    if (bus.interface()->isServiceRegistered(QString::fromLatin1(kKgaService))) {
        m_backend = Backend::KGlobalAccel;
        return;
    }

    if (bus.interface()->isServiceRegistered(QString::fromLatin1(kPortalService))) {
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QString::fromLatin1(kPortalService),
            QString::fromLatin1(kPortalPath),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("Get"));
        msg << QString::fromLatin1(kPortalGsInterface) << QStringLiteral("version");
        QDBusMessage reply = bus.call(msg, QDBus::Block, 800);
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
            m_backend = Backend::XdgPortal;
            return;
        }
    }

    m_backend = Backend::InAppOnly;
}

void HotkeyManager::setInAppHost(QWidget *host) {
    if (m_inAppHost == host) {
        return;
    }
    m_inAppHost = host;
    syncInAppShortcuts();
}

void HotkeyManager::syncBindings(const QVector<HotkeyBinding> &bindings) {
    m_bindings = bindings;
    syncInAppShortcuts();

    if (m_backend == Backend::KGlobalAccel) {
        syncKGlobalAccel();
    } else if (m_backend == Backend::XdgPortal) {
        if (m_bindings.isEmpty() && m_portalSessionPath.isEmpty()) {
            return;
        }
        if (m_portalSessionPath.isEmpty()) {
            m_portalNeedBind = true;
            initPortalSession();
        } else {
            syncPortalBindings();
        }
    }
}

void HotkeyManager::setGlobalShortcutsBlocked(bool blocked) {
    if (m_blocked == blocked) {
        return;
    }
    m_blocked = blocked;
    for (QShortcut *sc : m_inAppShortcuts) {
        if (sc) sc->setEnabled(!blocked);
    }
    // IMPORTANT: Never call org.kde.KGlobalAccel::blockGlobalShortcuts(true)!
    // KGlobalAccelD::blockGlobalShortcuts toggles an untracked global flag in KWin, so a crash
    // (e.g. SIGKILL) while the dialog is open would leave ALL KDE global shortcuts locked.
    // Instead, temporarily deactivate ONLY Wayloom's own registered actions via setInactive()
    // and reactivate them when recording finishes.
    if (m_backend == Backend::KGlobalAccel) {
        if (blocked) {
            deactivateKgaActions();
        } else {
            syncKGlobalAccel();
        }
    }
}

bool HotkeyManager::isKeyAvailableGlobally(const QKeySequence &seq) const {
    if (seq.isEmpty() || m_backend != Backend::KGlobalAccel) {
        return true;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return true;
    }

    const int combined = seq[0].toCombined();
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QString::fromLatin1(kKgaService),
        QString::fromLatin1(kKgaPath),
        QString::fromLatin1(kKgaInterface),
        QStringLiteral("isGlobalShortcutAvailable"));
    msg << combined << QString::fromLatin1(kComponentUnique);
    QDBusReply<bool> reply = bus.call(msg, QDBus::Block, 600);
    if (reply.isValid()) {
        return reply.value();
    }
    return true;
}

void HotkeyManager::openPortalConfiguration() {
    if (m_backend != Backend::XdgPortal || m_portalSessionPath.isEmpty()) {
        return;
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService),
        QString::fromLatin1(kPortalPath),
        QString::fromLatin1(kPortalGsInterface),
        QStringLiteral("ConfigureShortcuts"));
    msg << QVariant::fromValue(QDBusObjectPath(m_portalSessionPath))
        << QString()
        << QVariantMap{};
    QDBusConnection::sessionBus().call(msg, QDBus::NoBlock);
}

void HotkeyManager::syncInAppShortcuts() {
    qDeleteAll(m_inAppShortcuts);
    m_inAppShortcuts.clear();

    if (!m_inAppHost) {
        return;
    }

    for (const HotkeyBinding &b : m_bindings) {
        const QKeySequence seq = QKeySequence::fromString(b.keySequence, QKeySequence::PortableText);
        if (!isSafeGlobalShortcut(seq)) {
            continue;
        }
        auto *sc = new QShortcut(seq, m_inAppHost);
        sc->setContext(Qt::ApplicationShortcut);
        sc->setEnabled(!m_blocked);
        const QString id = b.id;
        connect(sc, &QShortcut::activated, this, [this, id]() {
            dispatchBinding(id);
        });
        m_inAppShortcuts.append(sc);
    }
}

void HotkeyManager::ensureKgaComponentSignalConnected() {
    if (m_kgaSignalConnected) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    QDBusMessage getComp = QDBusMessage::createMethodCall(
        QString::fromLatin1(kKgaService),
        QString::fromLatin1(kKgaPath),
        QString::fromLatin1(kKgaInterface),
        QStringLiteral("getComponent"));
    getComp << QString::fromLatin1(kComponentUnique);
    QDBusReply<QDBusObjectPath> compReply = bus.call(getComp, QDBus::Block, 1000);
    if (!compReply.isValid() || compReply.value().path().isEmpty()) {
        return;
    }

    m_kgaComponentPath = compReply.value().path();
    m_kgaSignalConnected = bus.connect(
        QString::fromLatin1(kKgaService),
        m_kgaComponentPath,
        QString::fromLatin1(kKgaCompInterface),
        QStringLiteral("globalShortcutPressed"),
        this,
        SLOT(onKgaShortcutPressed(QString, QString, qint64)));
}

void HotkeyManager::cleanupOrphanedKgaActions(const QSet<QString> &activeIds) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return;
    }

    // Unregister any previously tracked IDs no longer present
    QSet<QString> toRemove;
    for (const QString &oldId : m_registeredKgaIds) {
        if (!activeIds.contains(oldId)) {
            toRemove.insert(oldId);
        }
    }

    // Also inspect component shortcutNames on KDE so deleted bindings from earlier runs are purged
    if (!m_kgaComponentPath.isEmpty()) {
        QDBusMessage namesMsg = QDBusMessage::createMethodCall(
            QString::fromLatin1(kKgaService),
            m_kgaComponentPath,
            QString::fromLatin1(kKgaCompInterface),
            QStringLiteral("shortcutNames"));
        QDBusReply<QStringList> namesReply = bus.call(namesMsg, QDBus::Block, 800);
        if (namesReply.isValid()) {
            for (const QString &name : namesReply.value()) {
                if (!activeIds.contains(name)) {
                    toRemove.insert(name);
                }
            }
        }
    }

    for (const QString &rmId : toRemove) {
        QDBusMessage unreg = QDBusMessage::createMethodCall(
            QString::fromLatin1(kKgaService),
            QString::fromLatin1(kKgaPath),
            QString::fromLatin1(kKgaInterface),
            QStringLiteral("unregister"));
        unreg << QString::fromLatin1(kComponentUnique) << rmId;
        bus.call(unreg, QDBus::Block, 600);
        m_registeredKgaIds.remove(rmId);
        m_kgaActionIds.remove(rmId);
    }
}

void HotkeyManager::syncKGlobalAccel() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return;
    }

    QSet<QString> activeIds;
    for (const HotkeyBinding &b : m_bindings) {
        const QKeySequence seq = QKeySequence::fromString(b.keySequence, QKeySequence::PortableText);
        if (!isSafeGlobalShortcut(seq)) {
            continue;
        }
        activeIds.insert(b.id);

        const QStringList actionId = {
            QString::fromLatin1(kComponentUnique),
            b.id,
            QString::fromLatin1(kComponentFriendly),
            friendlyActionLabel(b)
        };

        // If the friendly label changed (for example, masking an 18+/unrated title or reclassifying),
        // unregister first so KGlobalAccel immediately replaces the stored friendly name in kglobalshortcutsrc.
        const auto prevIt = m_kgaActionIds.constFind(b.id);
        if (prevIt != m_kgaActionIds.constEnd() && prevIt.value() != actionId) {
            QDBusMessage unreg = QDBusMessage::createMethodCall(
                QString::fromLatin1(kKgaService),
                QString::fromLatin1(kKgaPath),
                QString::fromLatin1(kKgaInterface),
                QStringLiteral("unregister"));
            unreg << QString::fromLatin1(kComponentUnique) << b.id;
            bus.call(unreg, QDBus::Block, 600);
        }

        QDBusMessage regMsg = QDBusMessage::createMethodCall(
            QString::fromLatin1(kKgaService),
            QString::fromLatin1(kKgaPath),
            QString::fromLatin1(kKgaInterface),
            QStringLiteral("doRegister"));
        regMsg << actionId;
        bus.call(regMsg, QDBus::Block, 800);

        const int combined = seq[0].toCombined();
        const quint32 flags = kKgaSetPresent | kKgaNoAutoloading;

        // Prefer v2 setShortcutKeys(as, a(ai), u) on KF6; fallback to setShortcut(as, ai, u) on KF5
        QList<KgaKeySequenceArg> v2Keys;
        v2Keys.append(KgaKeySequenceArg{{combined}});
        QDBusMessage setV2 = QDBusMessage::createMethodCall(
            QString::fromLatin1(kKgaService),
            QString::fromLatin1(kKgaPath),
            QString::fromLatin1(kKgaInterface),
            QStringLiteral("setShortcutKeys"));
        setV2 << actionId << QVariant::fromValue(v2Keys) << flags;
        QDBusMessage v2Reply = bus.call(setV2, QDBus::Block, 800);
        if (v2Reply.type() == QDBusMessage::ErrorMessage) {
            QDBusMessage setV1 = QDBusMessage::createMethodCall(
                QString::fromLatin1(kKgaService),
                QString::fromLatin1(kKgaPath),
                QString::fromLatin1(kKgaInterface),
                QStringLiteral("setShortcut"));
            setV1 << actionId << QVariant::fromValue(QList<int>{combined}) << flags;
            bus.call(setV1, QDBus::Block, 800);
        }

        m_registeredKgaIds.insert(b.id);
        m_kgaActionIds.insert(b.id, actionId);
    }

    ensureKgaComponentSignalConnected();
    cleanupOrphanedKgaActions(activeIds);
}

void HotkeyManager::deactivateKgaActions() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return;
    }
    for (auto it = m_kgaActionIds.constBegin(); it != m_kgaActionIds.constEnd(); ++it) {
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QString::fromLatin1(kKgaService),
            QString::fromLatin1(kKgaPath),
            QString::fromLatin1(kKgaInterface),
            QStringLiteral("setInactive"));
        msg << it.value();
        bus.call(msg, QDBus::NoBlock);
    }
}

void HotkeyManager::initPortalSession() {
    if (m_portalSessionPending || !m_portalSessionPath.isEmpty()) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return;
    }
    m_portalSessionPending = true;

    const QString handleToken = QStringLiteral("wayloom_gs_req_%1").arg(++m_portalTokenSeq);
    const QString sessionToken = QStringLiteral("wayloom_gs_sess_%1").arg(m_portalTokenSeq);
    QString sender = bus.baseService();
    sender.remove(0, 1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString expectedReqPath = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2")
                                        .arg(sender, handleToken);

    bus.connect(QString::fromLatin1(kPortalService),
                expectedReqPath,
                QString::fromLatin1(kPortalReqInterface),
                QStringLiteral("Response"),
                this,
                SLOT(onPortalSessionResponse(uint, QVariantMap)));

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), handleToken);
    options.insert(QStringLiteral("session_handle_token"), sessionToken);

    QDBusMessage call = QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService),
        QString::fromLatin1(kPortalPath),
        QString::fromLatin1(kPortalGsInterface),
        QStringLiteral("CreateSession"));
    call << options;
    QDBusReply<QDBusObjectPath> reply = bus.call(call, QDBus::Block, 1200);
    if (!reply.isValid()) {
        m_portalSessionPending = false;
        return;
    }
    const QString actualPath = reply.value().path();
    if (!actualPath.isEmpty() && actualPath != expectedReqPath) {
        bus.connect(QString::fromLatin1(kPortalService),
                    actualPath,
                    QString::fromLatin1(kPortalReqInterface),
                    QStringLiteral("Response"),
                    this,
                    SLOT(onPortalSessionResponse(uint, QVariantMap)));
    }
}

void HotkeyManager::onPortalSessionResponse(uint response, const QVariantMap &results) {
    m_portalSessionPending = false;
    if (response != 0) {
        return;
    }
    m_portalSessionPath = results.value(QStringLiteral("session_handle")).toString();
    if (m_portalSessionPath.isEmpty()) {
        return;
    }

    if (!m_portalSignalConnected) {
        m_portalSignalConnected = QDBusConnection::sessionBus().connect(
            QString::fromLatin1(kPortalService),
            QString::fromLatin1(kPortalPath),
            QString::fromLatin1(kPortalGsInterface),
            QStringLiteral("Activated"),
            this,
            SLOT(onPortalActivated(QDBusObjectPath, QString, qulonglong, QVariantMap)));
    }

    if (m_portalNeedBind) {
        m_portalNeedBind = false;
        syncPortalBindings();
    }
}

void HotkeyManager::syncPortalBindings() {
    if (m_portalSessionPath.isEmpty()) {
        return;
    }
    QList<PortalShortcutArg> specs;
    for (const HotkeyBinding &b : m_bindings) {
        const QKeySequence seq = QKeySequence::fromString(b.keySequence, QKeySequence::PortableText);
        if (!isSafeGlobalShortcut(seq)) continue;
        QVariantMap props;
        props.insert(QStringLiteral("description"), friendlyActionLabel(b));
        const QString trig = qtSequenceToXdgTrigger(seq);
        if (!trig.isEmpty()) {
            props.insert(QStringLiteral("preferred_trigger"), trig);
        }
        specs.append(PortalShortcutArg{b.id, props});
    }

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), QStringLiteral("wayloom_gs_bind_%1").arg(++m_portalTokenSeq));

    QDBusMessage call = QDBusMessage::createMethodCall(
        QString::fromLatin1(kPortalService),
        QString::fromLatin1(kPortalPath),
        QString::fromLatin1(kPortalGsInterface),
        QStringLiteral("BindShortcuts"));
    call << QVariant::fromValue(QDBusObjectPath(m_portalSessionPath))
         << QVariant::fromValue(specs)
         << QString()
         << options;
    QDBusConnection::sessionBus().call(call, QDBus::NoBlock);
}

void HotkeyManager::onKgaShortcutPressed(const QString &componentUnique,
                                         const QString &actionUnique,
                                         qint64 timestamp) {
    Q_UNUSED(timestamp);
    if (componentUnique != QLatin1String(kComponentUnique)) {
        return;
    }
    dispatchBinding(actionUnique);
}

void HotkeyManager::onPortalActivated(const QDBusObjectPath &sessionHandle,
                                      const QString &shortcutId,
                                      qulonglong timestamp,
                                      const QVariantMap &options) {
    Q_UNUSED(timestamp);
    Q_UNUSED(options);
    if (sessionHandle.path() != m_portalSessionPath) {
        return;
    }
    dispatchBinding(shortcutId);
}

void HotkeyManager::dispatchBinding(const QString &bindingId) {
    if (m_blocked || bindingId.isEmpty()) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 prev = m_lastTriggerMs.value(bindingId, 0);
    if (now - prev < 250) {
        return;
    }
    m_lastTriggerMs.insert(bindingId, now);
    Q_EMIT hotkeyTriggered(bindingId);
}

} // namespace wayloom
