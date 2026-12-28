#pragma once

#include "ConfigManager.h"

#include <QDBusObjectPath>
#include <QHash>
#include <QKeySequence>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QShortcut>
#include <QVector>

class QWidget;

namespace wayloom {

class HotkeyManager : public QObject {
    Q_OBJECT

public:
    enum class Backend {
        InAppOnly,
        KGlobalAccel,
        XdgPortal
    };

    explicit HotkeyManager(QObject *parent = nullptr);
    ~HotkeyManager() override;

    static QString makeWallpaperId(const QString &storageKey);
    static QString makePlaylistId(const QString &playlistName);
    static QString activePlaylistToggleId();
    static QString activePlaylistNextId();
    static QString qtSequenceToXdgTrigger(const QKeySequence &seq);
    static QString formatForDisplay(const QKeySequence &seq);
    static QString formatForDisplay(const QString &portableSeq);
    static bool isValidActionId(const QString &id);
    static bool isSafeGlobalShortcut(const QKeySequence &seq, QString *reasonOut = nullptr);
    static QString commonShortcutWarning(const QKeySequence &seq);

    Backend backend() const { return m_backend; }
    bool hasGlobalBackend() const { return m_backend != Backend::InAppOnly; }
    bool canConfigurePortal() const { return m_backend == Backend::XdgPortal && !m_portalSessionPath.isEmpty(); }
    QString backendDisplayName() const;

    void setInAppHost(QWidget *host);
    void syncBindings(const QVector<HotkeyBinding> &bindings);
    void setGlobalShortcutsBlocked(bool blocked);
    bool isKeyAvailableGlobally(const QKeySequence &seq) const;
    void openPortalConfiguration();

Q_SIGNALS:
    void hotkeyTriggered(const QString &bindingId);
    void statusMessage(const QString &msg);

private Q_SLOTS:
    void onKgaShortcutPressed(const QString &componentUnique, const QString &actionUnique, qint64 timestamp);
    void onPortalSessionResponse(uint response, const QVariantMap &results);
    void onPortalActivated(const QDBusObjectPath &sessionHandle,
                           const QString &shortcutId,
                           qulonglong timestamp,
                           const QVariantMap &options);

private:
    void detectBackend();
    void syncInAppShortcuts();
    void syncKGlobalAccel();
    void ensureKgaComponentSignalConnected();
    void cleanupOrphanedKgaActions(const QSet<QString> &activeIds);
    void deactivateKgaActions();
    void initPortalSession();
    void syncPortalBindings();
    void dispatchBinding(const QString &bindingId);

    Backend m_backend = Backend::InAppOnly;
    QVector<HotkeyBinding> m_bindings;
    QSet<QString> m_registeredKgaIds;
    QHash<QString, QStringList> m_kgaActionIds; // bindingId -> 4-element KGlobalAccel actionId
    QString m_kgaComponentPath;
    bool m_kgaSignalConnected = false;

    QString m_portalSessionPath;
    bool m_portalSessionPending = false;
    bool m_portalNeedBind = false;
    bool m_portalSignalConnected = false;
    quint32 m_portalTokenSeq = 0;

    QPointer<QWidget> m_inAppHost;
    QVector<QShortcut *> m_inAppShortcuts;
    bool m_blocked = false;
    QHash<QString, qint64> m_lastTriggerMs;
};

} // namespace wayloom
