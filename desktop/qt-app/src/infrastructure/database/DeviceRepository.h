// DeviceRepository.h — devices/sensors 注册与设备状态（DATABASE_SCHEMA §2/§4.1/§4.4）。
//
// 写入规则（冻结）：
//   - 收到任何通过校验的 telemetry/status/response：devices 不存在 → INSERT
//     （display_name=device_id；status 消息 → online/offline，其余 → unknown）；
//     已存在 → 更新 last_seen_utc_ms、updated_at_utc_ms；status 消息另更新 status，
//     其 firmware_version 非 null 时一并更新。
//   - sensors 按 (device_id, sensor_id) 自动注册（display_name=sensor_id；已存在
//     时更新 sensor_type），与首条遥测同一事务。
//   - devices.status 变化时生成 device_status_changed(info) 事件（DB §4.3）。
#ifndef SIO_INFRA_DATABASE_DEVICEREPOSITORY_H
#define SIO_INFRA_DATABASE_DEVICEREPOSITORY_H

#include "common/Page.h"
#include "common/Result.h"

#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QtGlobal>

#include <optional>

namespace sio {

class DatabaseManager;

struct DeviceRow {
    QString deviceId;
    QString displayName;
    QString status; // online | offline | unknown
    QString firmwareVersion;
    std::optional<qint64> lastSeenUtcMs;
    qint64 createdAtUtcMs = 0;
    qint64 updatedAtUtcMs = 0;
};

struct SensorRow {
    QString deviceId;
    QString sensorId;
    QString sensorType;
    QString displayName;
    bool enabled = true;
};

struct DeviceStatusApply {
    QString deviceId;
    QString state;                  // "online" | "offline"（已校验）
    QString firmwareVersion;        // 空 = 未知/null（不更新）
    qint64 receivedAtUtcMs = 0;
};

struct StatusApplyOutcome {
    bool inserted = false;          // 设备为本次新建
    bool stateChanged = false;      // 引发 device_status_changed 事件
    QString previousStatus;
};

class DeviceRepository {
public:
    // purpose 用于线程内连接命名（如 "writer"/"reader"）。
    DeviceRepository(DatabaseManager& db, QString purpose);

    // gateway 类消息（telemetry/event/response）触发的 last_seen 更新 + 自动注册。
    // status 列不改（仅 status 消息改）。
    Result<void> touchFromGateway(const QString& deviceId, qint64 receivedAtUtcMs);

    // 仅注册不更新（schema_mismatch 事件需要 FK，但非法消息不得更新 last_seen）。
    Result<void> registerIfMissing(const QString& deviceId);

    // 应用 status 消息（同事务：upsert + 必要的 device_status_changed 事件）。
    Result<StatusApplyOutcome> applyStatus(const DeviceStatusApply& apply);

    // sensors 批量 UPSERT（TelemetryRepository 事务内调用；此处提供独立版本）。
    Result<void> upsertSensors(QSqlDatabase db, const QString& deviceId,
                               const QList<SensorRow>& sensors);

    Result<QList<DeviceRow>> listDevices();
    Result<QList<SensorRow>> sensorsOf(const QString& deviceId);
    Result<std::optional<DeviceRow>> find(const QString& deviceId);

private:
    DatabaseManager& m_db;
    QString m_purpose;
};

} // namespace sio

#endif // SIO_INFRA_DATABASE_DEVICEREPOSITORY_H
