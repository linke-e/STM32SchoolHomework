// DeviceRegistry.h — 设备目录用例：DB 基线（listDevices/sensorsOf，异步回填）
// ⊕ 实时状态（TelemetryMonitor：status 决定 online/offline，遥测更新 last_seen）。
//
// 合并规则（DATABASE_SCHEMA §4.1 冻结口径）：
//   - 设备 online/offline **仅由 status 决定**（DB devices.status 与实时 status
//     同源；实时快照优先，DB 兜底）；
//   - last_seen 取实时最近活动与 DB last_seen 的较新者；
//   - firmware：实时 status 非空优先，DB firmware_version 兜底（空 = 未知）。
#ifndef SIO_BUSINESS_DEVICEREGISTRY_H
#define SIO_BUSINESS_DEVICEREGISTRY_H

#include "TelemetryMonitor.h"
#include "infrastructure/database/DeviceRepository.h"

#include <QHash>
#include <QObject>
#include <QString>

#include <functional>
#include <optional>

namespace sio {

// 设备页行（合并视图）。
struct DeviceSummary {
    QString deviceId;
    QString displayName;
    QString status;          // online | offline | unknown（合并后）
    QString firmwareVersion; // 空 = 未知
    std::optional<qint64> wifiRssiDbm; // nullopt = 未知（遗嘱消息）
    std::optional<qint64> lastSeenUtcMs;
    std::optional<qint64> createdAtUtcMs;
    int sensorCount = 0;
    bool liveKnown = false;  // 本次会话收到过该设备 status/遥测
};

class DeviceRegistry : public QObject {
    Q_OBJECT
public:
    explicit DeviceRegistry(TelemetryMonitor& monitor, QObject* parent = nullptr);

    // HistoryService 异步结果回填（DB 基线）。
    void applyDbDevices(const QList<DeviceRow>& rows);
    void applyDbSensors(const QString& deviceId, const QList<SensorRow>& rows);

    // 合并视图（实时优先，DB 兜底）。
    QList<DeviceSummary> summaries() const;
    QList<SensorRow> sensors(const QString& deviceId) const;
    bool knowsDevice(const QString& deviceId) const;

signals:
    void summariesChanged();
    void sensorsChanged(const QString& deviceId);

private:
    void onMonitorChanged(const QString& deviceId);

    TelemetryMonitor& m_monitor;
    QHash<QString, DeviceRow> m_dbDevices;    // key = deviceId
    QHash<QString, QList<SensorRow>> m_dbSensors;
};

} // namespace sio

#endif // SIO_BUSINESS_DEVICEREGISTRY_H
