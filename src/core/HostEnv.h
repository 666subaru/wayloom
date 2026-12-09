#pragma once

#include <QDesktopServices>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QStringList>
#include <QUrl>

namespace wayloom {

// Returns a clean host QProcessEnvironment when Wayloom runs from an AppImage,
// stripping APPDIR library/plugin overrides so host tools (gamescope, umu-run,
// pw-dump, xdg-open, lspci, linux-wallpaperengine) never load bundled Ubuntu libs.
inline QProcessEnvironment cleanHostEnvironment() {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString appDir = env.value(QStringLiteral("APPDIR"));
    if (appDir.isEmpty()) {
        return env;
    }

    auto restoreVar = [&](const QString &name, const QString &origName) {
        if (env.contains(origName)) {
            const QString orig = env.value(origName);
            if (orig.isEmpty()) {
                env.remove(name);
            } else {
                env.insert(name, orig);
            }
        } else {
            env.remove(name);
        }
        env.remove(origName);
    };

    restoreVar(QStringLiteral("LD_LIBRARY_PATH"), QStringLiteral("WAYLOOM_ORIG_LD_LIBRARY_PATH"));
    restoreVar(QStringLiteral("QT_PLUGIN_PATH"), QStringLiteral("WAYLOOM_ORIG_QT_PLUGIN_PATH"));
    restoreVar(QStringLiteral("QT_QPA_PLATFORM_PLUGIN_PATH"), QStringLiteral("WAYLOOM_ORIG_QT_QPA_PLATFORM_PLUGIN_PATH"));
    restoreVar(QStringLiteral("QML2_IMPORT_PATH"), QStringLiteral("WAYLOOM_ORIG_QML2_IMPORT_PATH"));
    restoreVar(QStringLiteral("GST_PLUGIN_SYSTEM_PATH_1_0"), QStringLiteral("WAYLOOM_ORIG_GST_PLUGIN_SYSTEM_PATH_1_0"));
    restoreVar(QStringLiteral("GST_PLUGIN_SCANNER"), QStringLiteral("WAYLOOM_ORIG_GST_PLUGIN_SCANNER"));
    restoreVar(QStringLiteral("GST_REGISTRY_1_0"), QStringLiteral("WAYLOOM_ORIG_GST_REGISTRY_1_0"));
    restoreVar(QStringLiteral("SPA_PLUGIN_DIR"), QStringLiteral("WAYLOOM_ORIG_SPA_PLUGIN_DIR"));
    restoreVar(QStringLiteral("PIPEWIRE_MODULE_DIR"), QStringLiteral("WAYLOOM_ORIG_PIPEWIRE_MODULE_DIR"));
    restoreVar(QStringLiteral("PIPEWIRE_CONFIG_DIR"), QStringLiteral("WAYLOOM_ORIG_PIPEWIRE_CONFIG_DIR"));

    env.remove(QStringLiteral("QTWEBENGINEPROCESS_PATH"));
    env.remove(QStringLiteral("QTWEBENGINE_RESOURCES_PATH"));
    env.remove(QStringLiteral("QTWEBENGINE_LOCALES_PATH"));
    env.remove(QStringLiteral("QTWEBENGINE_CHROMIUM_FLAGS"));

    // Strip $APPDIR/usr/bin from PATH
    const QString appBin = appDir + QStringLiteral("/usr/bin");
    const QStringList pathParts = env.value(QStringLiteral("PATH")).split(QLatin1Char(':'), Qt::SkipEmptyParts);
    QStringList cleanParts;
    for (const QString &p : pathParts) {
        if (p != appBin && !p.startsWith(appDir + QLatin1Char('/'))) {
            cleanParts.append(p);
        }
    }
    if (!cleanParts.isEmpty()) {
        env.insert(QStringLiteral("PATH"), cleanParts.join(QLatin1Char(':')));
    }

    return env;
}

// Opens a URL or local folder using the host's xdg-open with a sanitized environment
// when running inside an AppImage (prevents kioclient/browser crashes from bundled Qt/libs).
inline bool openHostUrl(const QUrl &url) {
    if (!url.isValid()) {
        return false;
    }
    if (!qEnvironmentVariableIsEmpty("APPDIR")) {
        const QString xdgOpen = QStandardPaths::findExecutable(QStringLiteral("xdg-open"));
        if (!xdgOpen.isEmpty()) {
            QProcess proc;
            proc.setProgram(xdgOpen);
            proc.setArguments({url.toString()});
            proc.setProcessEnvironment(cleanHostEnvironment());
            if (proc.startDetached()) {
                return true;
            }
        }
    }
    return QDesktopServices::openUrl(url);
}

} // namespace wayloom
