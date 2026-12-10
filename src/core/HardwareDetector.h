#pragma once

#include <QString>
#include <QVector>

namespace wayloom {

struct GpuInfo {
    QString name;        // Raw lspci description
    QString displayName; // Clean human-friendly GPU model name (without raw PCI IDs)
    QString vendor;      // "Intel", "AMD", "NVIDIA", "Unknown"
    QString pciId;       // e.g. "8086:9a49"
    bool discrete = false;
};

struct SystemHardwareProfile {
    QVector<GpuInfo> gpus;
    bool hasBattery = false;
    bool onBattery = false;
    int primaryRefreshHz = 60;
    QString recommendedQuality; // "low", "medium", "high", "ultra"
    int recommendedFps = 60;
    bool recommendedPauseOnBattery = true;
};

class HardwareDetector {
public:
    static SystemHardwareProfile detect();
    static bool isOnBatteryPower();
};

} // namespace wayloom
