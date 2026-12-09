#include "HardwareDetector.h"
#include "HostEnv.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>

namespace wayloom {

bool HardwareDetector::isOnBatteryPower() {
    QDir psDir(QStringLiteral("/sys/class/power_supply"));
    if (!psDir.exists()) {
        return false;
    }

    bool anyAcFound = false;
    bool acOnline = false;
    for (const QString &entry : psDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile typeFile(psDir.filePath(entry + QStringLiteral("/type")));
        if (!typeFile.open(QIODevice::ReadOnly)) continue;
        const QString type = QString::fromUtf8(typeFile.readAll()).trimmed();
        if (type == QLatin1String("Mains")) {
            anyAcFound = true;
            QFile onlineFile(psDir.filePath(entry + QStringLiteral("/online")));
            if (onlineFile.open(QIODevice::ReadOnly)) {
                if (QString::fromUtf8(onlineFile.readAll()).trimmed() == QLatin1String("1")) {
                    acOnline = true;
                }
            }
        }
    }
    return anyAcFound && !acOnline;
}

SystemHardwareProfile HardwareDetector::detect() {
    SystemHardwareProfile prof;

    // Detect battery presence & AC status
    QDir psDir(QStringLiteral("/sys/class/power_supply"));
    for (const QString &entry : psDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile typeFile(psDir.filePath(entry + QStringLiteral("/type")));
        if (typeFile.open(QIODevice::ReadOnly)) {
            if (QString::fromUtf8(typeFile.readAll()).trimmed() == QLatin1String("Battery")) {
                prof.hasBattery = true;
            }
        }
    }
    prof.onBattery = isOnBatteryPower();

    // Detect refresh rate from primary screen
    if (QScreen *scr = QGuiApplication::primaryScreen()) {
        const int hz = qRound(scr->refreshRate());
        if (hz >= 30 && hz <= 360) {
            prof.primaryRefreshHz = hz;
        }
    }

    // Detect GPUs via /sys/class/drm/card*/device/{vendor,device} + lspci fallback
    QProcess lspci;
    lspci.setProcessEnvironment(cleanHostEnvironment());
    lspci.start(QStringLiteral("lspci"), {QStringLiteral("-nn")});
    if (lspci.waitForFinished(1500)) {
        const QString out = QString::fromUtf8(lspci.readAllStandardOutput());
        static const QRegularExpression gpuRe(
            QStringLiteral(R"((?:VGA compatible controller|3D controller|Display controller)[^:]*:\s*(.+?)\s*\[([0-9a-fA-F]{4}:[0-9a-fA-F]{4})\])"));
        auto it = gpuRe.globalMatch(out);
        while (it.hasNext()) {
            const auto m = it.next();
            GpuInfo info;
            info.name = m.captured(1).trimmed();
            info.pciId = m.captured(2).toLower();
            if (info.pciId.startsWith(QLatin1String("10de")) || info.name.contains(QStringLiteral("NVIDIA"), Qt::CaseInsensitive)) {
                info.vendor = QStringLiteral("NVIDIA");
                info.discrete = true;
            } else if (info.pciId.startsWith(QLatin1String("1002")) || info.name.contains(QStringLiteral("AMD"), Qt::CaseInsensitive) || info.name.contains(QStringLiteral("Radeon"), Qt::CaseInsensitive)) {
                info.vendor = QStringLiteral("AMD");
                info.discrete = !info.name.contains(QStringLiteral("Integrated"), Qt::CaseInsensitive) &&
                                !info.name.contains(QStringLiteral("Vega"), Qt::CaseInsensitive);
            } else if (info.pciId.startsWith(QLatin1String("8086")) || info.name.contains(QStringLiteral("Intel"), Qt::CaseInsensitive)) {
                info.vendor = QStringLiteral("Intel");
                info.discrete = info.name.contains(QStringLiteral("Arc"), Qt::CaseInsensitive);
            } else {
                info.vendor = QStringLiteral("Unknown");
            }
            prof.gpus.append(info);
        }
    }

    // Compute smart Auto-Tune recommendation
    bool hasDiscrete = false;
    for (const auto &g : prof.gpus) {
        if (g.discrete) hasDiscrete = true;
    }

    if (hasDiscrete) {
        prof.recommendedQuality = QStringLiteral("high");
        prof.recommendedFps = qMin(60, prof.primaryRefreshHz);
    } else {
        prof.recommendedQuality = QStringLiteral("medium");
        prof.recommendedFps = prof.hasBattery ? 30 : qMin(60, prof.primaryRefreshHz);
    }
    prof.recommendedPauseOnBattery = prof.hasBattery;
    return prof;
}

} // namespace wayloom
