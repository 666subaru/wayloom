#include "backends/ProtonBridgeBackend.h"
#include "core/HardwareDetector.h"
#include "core/I18n.h"
#include "core/ProtonFinder.h"
#include "core/WallpaperManager.h"
#include "core/WorkshopScanner.h"
#include "ui/MainWindow.h"
#include "ui/MonitorDialog.h"
#include "ui/SettingsDialog.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutex>
#include <QPixmap>
#include <QScreen>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>
#include <clocale>
#include <unistd.h>

namespace {
QMutex g_logMutex;
QString g_appLogPath;

void appendAppLog(const QString &line) {
    if (g_appLogPath.isEmpty()) {
        return;
    }
    QMutexLocker lock(&g_logMutex);
    QFile f(g_appLogPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream ts(&f);
        ts << QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"))
           << ' ' << line << '\n';
    }
}

void wayloomQtMessageHandler(QtMsgType type, const QMessageLogContext &, const QString &msg) {
    const char *lvl = "INFO";
    switch (type) {
    case QtDebugMsg: lvl = "DEBUG"; break;
    case QtInfoMsg: lvl = "INFO"; break;
    case QtWarningMsg: lvl = "WARN"; break;
    case QtCriticalMsg: lvl = "CRIT"; break;
    case QtFatalMsg: lvl = "FATAL"; break;
    }
    appendAppLog(QStringLiteral("[%1] %2").arg(QLatin1String(lvl), msg));
    if (type == QtFatalMsg) {
        abort();
    }
}
} // namespace

int main(int argc, char *argv[]) {
    // When running from an AppImage, point QtWebEngine to bundled helper/resources inside $APPDIR
    if (!qEnvironmentVariableIsEmpty("APPDIR")) {
        const QString appDir = qEnvironmentVariable("APPDIR");
        const QString weProc = appDir + QStringLiteral("/usr/libexec/QtWebEngineProcess");
        const QString weRes = appDir + QStringLiteral("/usr/resources");
        const QString weLoc = appDir + QStringLiteral("/usr/translations/qtwebengine_locales");
        if (qEnvironmentVariableIsEmpty("QTWEBENGINEPROCESS_PATH") && QFileInfo::exists(weProc)) {
            qputenv("QTWEBENGINEPROCESS_PATH", weProc.toUtf8());
        }
        if (qEnvironmentVariableIsEmpty("QTWEBENGINE_RESOURCES_PATH") && QFileInfo::exists(weRes)) {
            qputenv("QTWEBENGINE_RESOURCES_PATH", weRes.toUtf8());
        }
        if (qEnvironmentVariableIsEmpty("QTWEBENGINE_LOCALES_PATH") && QFileInfo::exists(weLoc)) {
            qputenv("QTWEBENGINE_LOCALES_PATH", weLoc.toUtf8());
        }
    }

    // Enable GPU acceleration for QtWebEngine (Chromium) and completely blackhole all network
    // egress at the Chromium engine layer (QtWebEngine is used strictly for local file:// web
    // wallpapers; Workshop uses QNetworkAccessManager). Routing all TCP (including loopback via
    // <-loopback>) through an unresolvable SOCKS5 proxy + MAP * ~NOTFOUND + disable_non_proxied_udp
    // blocks HTTP/HTTPS/WS/WSS/DNS/STUN/TURN-UDP/TURN-TCP even from synchronous dynamic iframes.
    QByteArray chromiumFlags = qgetenv("QTWEBENGINE_CHROMIUM_FLAGS");
    if (chromiumFlags.isEmpty()) {
        chromiumFlags = "--enable-gpu-rasterization --ignore-gpu-blocklist --enable-webgl";
    }
    chromiumFlags += " --force-webrtc-ip-handling-policy=disable_non_proxied_udp";
    chromiumFlags += " --enforce-webrtc-ip-permission-check";
    chromiumFlags += " --proxy-server=socks5://wayloom-blocked.invalid:1";
    chromiumFlags += " --proxy-bypass-list=<-loopback>";
    chromiumFlags += " --host-resolver-rules=\"MAP * ~NOTFOUND\"";
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", chromiumFlags);
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);

    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    fmt.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Wayloom"));
    app.setApplicationVersion(QStringLiteral("0.5.4"));
    app.setOrganizationName(QStringLiteral("Wayloom"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/wayloom.png")));
    app.setQuitOnLastWindowClosed(false);

    // Load saved language before creating UI
    const auto bootCfg = wayloom::ConfigManager::load();
    wayloom::I18n::instance().setLanguage(bootCfg.language);

    // libmpv strictly requires C numeric locale
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral(
        "Wayloom — Open-source Hybrid Wayland Wallpaper Player (Native mpv/Chromium + Proton Bridge)"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption scanOpt(QStringLiteral("scan"),
                               QStringLiteral("Scan Steam Workshop & Linux environment and print diagnostics, then exit."));
    QCommandLineOption restoreOpt(QStringLiteral("restore"),
                                  QStringLiteral("Restore previously saved wallpapers on startup."));
    QCommandLineOption minimizedOpt(QStringLiteral("minimized"),
                                    QStringLiteral("Start minimized in the system tray."));
    QCommandLineOption setOpt(QStringLiteral("set"),
                              QStringLiteral("Immediately apply a wallpaper folder (containing project.json) or video file."),
                              QStringLiteral("path"));
    QCommandLineOption screenOpt(QStringLiteral("screen"),
                                 QStringLiteral("Target Wayland output name (e.g. DP-1, eDP-1)."),
                                 QStringLiteral("name"));
    QCommandLineOption backendOpt(QStringLiteral("backend"),
                                  QStringLiteral("Override backend: auto, native_mpv, native_web, proton_bridge, native_scene."),
                                  QStringLiteral("mode"),
                                  QStringLiteral("auto"));
    QCommandLineOption testBridgeOpt(QStringLiteral("test-bridge"),
                                     QStringLiteral("Run a headless Proton Bridge end-to-end capture test on the first Scene wallpaper (or --set path)."));
    QCommandLineOption testPropsOpt(QStringLiteral("test-props"),
                                    QStringLiteral("JSON properties to apply during --test-bridge (e.g. '{\"songinfo\":true,\"songnumber\":3}')."),
                                    QStringLiteral("json"));
    QCommandLineOption testPauseOpt(QStringLiteral("test-pause"),
                                    QStringLiteral("During --test-bridge, exercise pause (audio mute + SIGSTOP) and resume (SIGCONT) cycle."));
    QCommandLineOption saveFrameOpt(QStringLiteral("save-frame"),
                                    QStringLiteral("Save the final captured frame PNG during --test-bridge."),
                                    QStringLiteral("png"));
    QCommandLineOption selfTestOpt(QStringLiteral("self-test"),
                                   QStringLiteral("Launch UI, capture diagnostic screenshots and runtime warnings to <dir>, then exit."),
                                   QStringLiteral("dir"));
    QCommandLineOption hotkeyOpt(QStringLiteral("hotkey"),
                                 QStringLiteral("Trigger a saved Wayloom hotkey binding by its ID (forwards to running instance if active)."),
                                 QStringLiteral("id"));
    QCommandLineOption playlistOpt(QStringLiteral("playlist"),
                                   QStringLiteral("Load and start a saved named playlist (forwards to running instance if active)."),
                                   QStringLiteral("name"));

    parser.addOption(scanOpt);
    parser.addOption(restoreOpt);
    parser.addOption(minimizedOpt);
    parser.addOption(setOpt);
    parser.addOption(screenOpt);
    parser.addOption(backendOpt);
    parser.addOption(testBridgeOpt);
    parser.addOption(testPropsOpt);
    parser.addOption(testPauseOpt);
    parser.addOption(saveFrameOpt);
    parser.addOption(selfTestOpt);
    parser.addOption(hotkeyOpt);
    parser.addOption(playlistOpt);
    parser.process(app);

    if (parser.isSet(scanOpt)) {
        QTextStream out(stdout);
        const auto env = wayloom::ProtonFinder::detect();
        out << "=== Wayloom Environment Scan ===\n";
        out << "Qt Platform          : " << QGuiApplication::platformName() << "\n";
        out << "Steam Root           : " << (env.steamRoot.isEmpty() ? "(not found)" : env.steamRoot) << "\n";
        out << "Wallpaper Engine EXE : " << (env.wallpaperEngineExe.isEmpty() ? "(not found)" : env.wallpaperEngineExe) << "\n";
        out << "CompatData (431960)  : " << (env.compatDataPath.isEmpty() ? "(not found)" : env.compatDataPath) << "\n";
        out << "umu-run (SLR)        : " << (env.umuRunPath.isEmpty() ? "(not found)" : env.umuRunPath) << "\n";
        out << "Sniper SLR           : " << (env.sniperEntryPoint.isEmpty() ? "(not found)" : env.sniperEntryPoint) << "\n";
        out << "Gamescope            : " << (env.gamescopePath.isEmpty() ? "(not found)" : env.gamescopePath) << "\n";
        out << "linux-wallpaperengine: " << (env.linuxWallpaperEnginePath.isEmpty() ? "(not found)" : env.linuxWallpaperEnginePath) << "\n";
        out << "Proton Runtimes (" << env.protonRuntimes.size() << "):\n";
        for (const auto &rt : env.protonRuntimes) {
            out << "  - " << rt.name
                << " [v" << rt.majorVersion
                << (rt.hasFullMediaCodecs ? ", full-codecs" : ", stock")
                << (rt.isVideoTextureSafe() ? ", video-tex-safe" : ", wine11")
                << "] => " << rt.protonScript << "\n";
        }

        wayloom::WorkshopScanner scanner;
        const auto items = scanner.scanAll();
        out << "\nDiscovered Wallpapers: " << items.size() << "\n";
        int shown = 0;
        for (const auto &item : items) {
            if (++shown <= 15) {
                out << "  [" << wayloom::wallpaperTypeToString(item.type) << "] "
                    << item.title << " (" << item.id << ")\n";
            }
        }
        if (items.size() > 15) {
            out << "  ... and " << (items.size() - 15) << " more.\n";
        }
        return 0;
    }

    if (parser.isSet(testBridgeOpt)) {
        QTextStream out(stdout);
        const auto env = wayloom::ProtonFinder::detect();
        const auto cfg = wayloom::ConfigManager::load();
        wayloom::WorkshopScanner scanner;
        wayloom::WallpaperItem target;

        if (parser.isSet(setOpt)) {
            target = scanner.parseDirectory(parser.value(setOpt), wayloom::WallpaperSource::LocalCustom);
        } else {
            const auto all = scanner.scanAll(cfg.customDirs);
            for (const auto &it : all) {
                if (it.type == wayloom::WallpaperType::Scene) {
                    target = it;
                    break;
                }
            }
            if (!target.isValid() && !all.isEmpty()) {
                target = all.first();
            }
        }

        if (!target.isValid()) {
            out << "FAIL: No wallpaper found to test.\n";
            return 1;
        }

        out << "Testing Proton Bridge on: " << target.title << " (" << target.dirPath << ")\n";
        out.flush();

        QString resolvedGpu = cfg.preferredGpuPciId;
        if (resolvedGpu.isEmpty()) {
            const auto hw = wayloom::HardwareDetector::detect();
            for (const auto &g : hw.gpus) {
                if (g.discrete && !g.pciId.isEmpty()) {
                    resolvedGpu = g.pciId;
                    break;
                }
            }
        }
        out << "Using Proton=" << (cfg.preferredProton.isEmpty() ? QStringLiteral("(auto)") : cfg.preferredProton)
            << " GPU=" << (resolvedGpu.isEmpty() ? QStringLiteral("(default)") : resolvedGpu) << "\n";
        out.flush();

        wayloom::ProtonBridgeBackend bridge(env, QStringLiteral("TEST"), cfg.preferredProton, resolvedGpu, true);
        int capturedCount = 0;
        double bestNonBlack = 0.0;
        int exitCode = 1;
        bool propsSent = false;
        bool pauseTested = false;
        const bool runPauseTest = parser.isSet(testPauseOpt);
        const QString testPropsStr = parser.value(testPropsOpt);
        const QString saveFramePath = parser.value(saveFrameOpt);

        auto finishWithSave = [&](int code) {
            if (!saveFramePath.isEmpty()) {
                const auto snap = bridge.latestFrameSnapshot();
                if (snap.valid()) {
                    QImage img(reinterpret_cast<const uchar *>(snap.bgraData.constData()),
                               snap.width, snap.height, snap.width * 4, QImage::Format_RGB32);
                    img.copy().save(saveFramePath);
                    out << "[SAVED] Frame saved to " << saveFramePath << "\n";
                    out.flush();
                }
            }
            exitCode = code;
            bridge.stop();
            app.exit(code);
        };

        QObject::connect(&bridge, &wayloom::WallpaperBackend::statusMessage, [&](const QString &msg) {
            out << "[STATUS] " << msg << "\n";
            out.flush();
        });
        QObject::connect(&bridge, &wayloom::WallpaperBackend::errorOccurred, [&](const QString &err) {
            out << "[ERROR] " << err << "\n";
            out.flush();
            finishWithSave(1);
        });
        QObject::connect(&bridge, &wayloom::ProtonBridgeBackend::frameCaptured, [&](int w, int h, double nonBlack) {
            ++capturedCount;
            if (nonBlack > bestNonBlack) bestNonBlack = nonBlack;
            if (capturedCount == 1 || (nonBlack > 5.0 && capturedCount % 5 == 0) || (nonBlack > 5.0 && bestNonBlack == nonBlack)) {
                out << "[FRAME #" << capturedCount << "] " << w << "x" << h
                    << " non-black=" << QString::number(nonBlack, 'f', 1) << "%\n";
                out.flush();
            }
            if (nonBlack > 5.0 && capturedCount >= 5) {
                if (runPauseTest && !pauseTested) {
                    pauseTested = true;
                    out << "[PAUSE-TEST] Pausing bridge (PipeWire mute + SIGSTOP)...\n";
                    out.flush();
                    bridge.setPaused(true);
                    QTimer::singleShot(2500, &app, [&]() {
                        out << "[PAUSE-TEST] Resuming bridge (SIGCONT + unmute)...\n";
                        out.flush();
                        bridge.setPaused(false);
                        QTimer::singleShot(3000, &app, [&]() { finishWithSave(0); });
                    });
                    return;
                }
                if (!testPropsStr.isEmpty() && !propsSent) {
                    propsSent = true;
                    const QJsonDocument pd = QJsonDocument::fromJson(testPropsStr.toUtf8());
                    if (pd.isObject()) {
                        out << "[PROPS] Applying test properties: " << testPropsStr << "\n";
                        out.flush();
                        bridge.applyCustomProperties(pd.object());
                        QTimer::singleShot(7000, &app, [&]() { finishWithSave(0); });
                        return;
                    }
                }
                if (testPropsStr.isEmpty() && !runPauseTest) {
                    finishWithSave(0);
                }
            }
        });

        QTimer::singleShot(45000, &app, [&]() {
            out << "[TIMEOUT] Captured " << capturedCount << " frames (best non-black="
                << QString::number(bestNonBlack, 'f', 1) << "%).\n";
            out.flush();
            finishWithSave(bestNonBlack > 5.0 ? 0 : 2);
        });

        if (!bridge.start(target, QSize(1280, 720))) {
            return 1;
        }
        exitCode = app.exec();

        out << "\n--- Proton Bridge Log (" << wayloom::ProtonBridgeBackend::logFilePath() << ") ---\n";
        QFile logFile(wayloom::ProtonBridgeBackend::logFilePath());
        if (logFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            out << QString::fromUtf8(logFile.readAll()) << "\n";
        }
        out.flush();
        return exitCode;
    }

    const bool isIpcCommand = parser.isSet(hotkeyOpt) || parser.isSet(playlistOpt);
    const bool isNormalGuiLaunch = !parser.isSet(selfTestOpt) && !parser.isSet(setOpt) && !isIpcCommand;
    // Place IPC socket inside user-private XDG_RUNTIME_DIR (0700) instead of world-writable /tmp
    const QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const QString ipcName = !runtimeDir.isEmpty()
                                ? (runtimeDir + QStringLiteral("/wayloom_single_instance_v1"))
                                : QStringLiteral("wayloom_%1_single_instance_v1").arg(static_cast<qulonglong>(geteuid()));
    QLocalServer ipcServer;

    if (isIpcCommand) {
        QLocalSocket probe;
        probe.connectToServer(ipcName);
        if (probe.waitForConnected(350)) {
            QByteArray cmd;
            if (parser.isSet(hotkeyOpt)) {
                cmd = QByteArrayLiteral("HOTKEY:") + parser.value(hotkeyOpt).toUtf8() + '\n';
            } else if (parser.isSet(playlistOpt)) {
                cmd = QByteArrayLiteral("PLAYLIST:") + parser.value(playlistOpt).toUtf8() + '\n';
            }
            probe.write(cmd);
            probe.flush();
            probe.waitForBytesWritten(350);
            probe.disconnectFromServer();
            return 0;
        }
    }

    if (isNormalGuiLaunch) {
        QLocalSocket probe;
        probe.connectToServer(ipcName);
        if (probe.waitForConnected(250)) {
            probe.write("SHOW\n");
            probe.flush();
            probe.waitForBytesWritten(250);
            probe.disconnectFromServer();
            return 0;
        }
        QLocalServer::removeServer(ipcName);
        ipcServer.setSocketOptions(QLocalServer::UserAccessOption);
        ipcServer.listen(ipcName);
    }

    // Initialize live application log (~/.cache/wayloom/wayloom.log) after single-instance check
    g_appLogPath = wayloom::ProtonBridgeBackend::appLogFilePath();
    {
        QFile f(g_appLogPath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            QTextStream ts(&f);
            ts << "=== Wayloom Application Log (" << QDateTime::currentDateTime().toString(Qt::ISODate) << ") ===\n";
        }
    }
    qInstallMessageHandler(wayloomQtMessageHandler);

    wayloom::WallpaperManager manager;
    QObject::connect(&manager, &wayloom::WallpaperManager::statusChanged, [](const QString &msg) {
        appendAppLog(QStringLiteral("[STATUS] ") + msg);
    });
    QObject::connect(&manager, &wayloom::WallpaperManager::errorOccurred, [](const QString &err) {
        appendAppLog(QStringLiteral("[ERROR] ") + err);
    });

    if (parser.isSet(setOpt)) {
        const QString targetPath = parser.value(setOpt);
        wayloom::WorkshopScanner scanner;
        wayloom::WallpaperItem item;
        QFileInfo fi(targetPath);
        if (fi.isDir()) {
            item = scanner.parseDirectory(targetPath, wayloom::WallpaperSource::LocalCustom);
        } else if (fi.isFile()) {
            item = scanner.createFromVideoFile(targetPath);
        }

        QScreen *targetScreen = QGuiApplication::primaryScreen();
        if (parser.isSet(screenOpt)) {
            const QString wanted = parser.value(screenOpt);
            for (QScreen *s : QGuiApplication::screens()) {
                if (s->name() == wanted) {
                    targetScreen = s;
                    break;
                }
            }
        }

        wayloom::ScreenWallpaperConfig cfg;
        cfg.backendMode = wayloom::backendModeFromString(parser.value(backendOpt));
        manager.applyWallpaper(targetScreen, item, cfg);
    }

    // Keep existing autostart desktop entry upgraded (e.g. X-KDE-autostart-phase=2)
    if (isNormalGuiLaunch && manager.config().autostart) {
        wayloom::ConfigManager::syncAutostartDesktopFile(true);
    }

    wayloom::MainWindow mainWindow(&manager);

    if (isNormalGuiLaunch || isIpcCommand) {
        manager.syncHotkeys();
    }

    if (parser.isSet(hotkeyOpt)) {
        manager.triggerHotkeyById(parser.value(hotkeyOpt));
    } else if (parser.isSet(playlistOpt)) {
        manager.startNamedPlaylist(parser.value(playlistOpt),
                                   parser.isSet(screenOpt) ? parser.value(screenOpt) : QString());
    }

    // Restore saved wallpapers/playlists both on autostart (--restore) and on normal GUI relaunch
    // after closing Wayloom. Autostart waits slightly longer for KDE/PipeWire boot settle.
    const bool shouldAutoRestore = (parser.isSet(restoreOpt) || isNormalGuiLaunch) &&
                                   qEnvironmentVariableIntValue("WAYLOOM_NO_RESTORE") <= 0;
    if (shouldAutoRestore) {
        manager.restoreSavedWallpapersDeferred(parser.isSet(restoreOpt) ? 1200 : 250);
    }

    if (isNormalGuiLaunch && ipcServer.isListening()) {
        QObject::connect(&ipcServer, &QLocalServer::newConnection, &mainWindow, [&]() {
            while (QLocalSocket *client = ipcServer.nextPendingConnection()) {
                QObject::connect(client, &QLocalSocket::readyRead, client, [client, &mainWindow, &manager]() {
                    // Bound IPC payload size (1 KiB) and take only the first line
                    const QString payload = QString::fromUtf8(client->read(1024))
                                                .section(QLatin1Char('\n'), 0, 0)
                                                .trimmed();
                    if (payload.startsWith(QLatin1String("HOTKEY:"))) {
                        const QString id = payload.mid(7).trimmed();
                        if (wayloom::HotkeyManager::isValidActionId(id)) {
                            manager.triggerHotkeyById(id);
                        }
                    } else if (payload.startsWith(QLatin1String("PLAYLIST:"))) {
                        manager.startNamedPlaylist(payload.mid(9).trimmed());
                    } else {
                        mainWindow.showNormal();
                        mainWindow.raise();
                        mainWindow.activateWindow();
                    }
                    client->disconnectFromServer();
                });
                QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
            }
        });
    }

    if (parser.isSet(selfTestOpt)) {
        const QString outDir = parser.value(selfTestOpt);
        QDir().mkpath(outDir);
        mainWindow.resize(1900, 1020);
        mainWindow.show();

        QTimer::singleShot(1200, &mainWindow, [&, outDir]() {
            const QString targetId = qEnvironmentVariable("WAYLOOM_SELFTEST_ID");
            if (!targetId.isEmpty()) {
                mainWindow.selectWallpaperById(targetId);
            }
            const QString targetTab = qEnvironmentVariable("WAYLOOM_SELFTEST_TAB");
            if (targetTab == QLatin1String("discover")) {
                mainWindow.openDiscoverTab();
            } else if (targetTab == QLatin1String("workshop")) {
                mainWindow.openWorkshopTab();
            } else if (targetTab == QLatin1String("favorites")) {
                mainWindow.openFavoritesTab();
            } else if (targetTab == QLatin1String("monitors")) {
                const QString firstScreen = QGuiApplication::screens().isEmpty()
                                                ? QString()
                                                : QGuiApplication::screens().first()->name();
                auto *dlg = new wayloom::MonitorDialog(&manager, firstScreen, &mainWindow);
                dlg->setAttribute(Qt::WA_DeleteOnClose);
                dlg->show();
                QTimer::singleShot(350, dlg, [dlg, &manager, &app, outDir]() {
                    dlg->grab().save(outDir + QStringLiteral("/07_monitors_dialog.png"));
                    dlg->close();
                    manager.stopAll();
                    app.quit();
                });
                return;
            } else if (targetTab == QLatin1String("settings")) {
                auto *dlg = new wayloom::SettingsDialog(&manager, &mainWindow);
                dlg->setAttribute(Qt::WA_DeleteOnClose);
                dlg->show();
                QTimer::singleShot(350, dlg, [dlg, &manager, &app, outDir]() {
                    dlg->grab().save(outDir + QStringLiteral("/04_settings_perf.png"));
                    if (auto *tw = dlg->findChild<QTabWidget *>()) {
                        tw->setCurrentIndex(2);
                        QTimer::singleShot(150, dlg, [dlg, tw, &manager, &app, outDir]() {
                            dlg->grab().save(outDir + QStringLiteral("/05_settings_proton.png"));
                            tw->setCurrentIndex(3);
                            QTimer::singleShot(150, dlg, [dlg, &manager, &app, outDir]() {
                                dlg->grab().save(outDir + QStringLiteral("/06_settings_logs.png"));
                                dlg->close();
                                manager.stopAll();
                                app.quit();
                            });
                        });
                    } else {
                        dlg->close();
                        manager.stopAll();
                        app.quit();
                    }
                });
                return;
            }
            const int waitMs = (targetTab == QLatin1String("workshop") || targetTab == QLatin1String("discover"))
                                   ? 3200
                                   : 350;
            QTimer::singleShot(waitMs, &mainWindow, [&, outDir]() {
                if (qEnvironmentVariableIntValue("WAYLOOM_SELFTEST_SCROLL") > 0) {
                    mainWindow.scrollInspectorToBottom();
                }
                QTimer::singleShot(200, &mainWindow, [&, outDir]() {
                    mainWindow.grab().save(outDir + QStringLiteral("/01_main_props.png"));
                    manager.stopAll();
                    app.quit();
                });
            });
        });
        return app.exec();
    }

    if (!parser.isSet(minimizedOpt)) {
        mainWindow.show();
    }

    return app.exec();
}
