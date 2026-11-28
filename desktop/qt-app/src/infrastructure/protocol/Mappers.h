// Mappers.h — 已校验 envelope → 领域模型的归一化映射（INTERFACE_CONTRACTS v1.2）。
//
// 关键契约（实现于此层，UI/DB 拿到的已是归一化结果）：
//   - 解析期归一化：status=ok 但越界/未注册的 metric 不进入 metrics，计入
//     rejectedMetricCount；越界另生成 sensor_error 事件候选（DATA_SCHEMA §2，
//     由调用方做 60 s 限频后入库，DATABASE_SCHEMA §4.3）。
//     status≠ok 的 sensor 同样生成 sensor_error 事件候选（DB §4.3）。
//   - timestamp_utc_ms=null → 无效 QDateTime（不得 epoch 0）。
//   - DeviceStatus：firmware_version null → 空串（未知）；wifi_rssi_dbm null →
//     std::nullopt。
//   - DeviceEvent.occurredAtUtc：设备时间戳有效用之，否则用接收时刻
//     （device_events.occurred_at_utc_ms NOT NULL；raw_json 保留原文）。
#ifndef SIO_INFRA_PROTOCOL_MAPPERS_H
#define SIO_INFRA_PROTOCOL_MAPPERS_H

#include "common/Result.h"
#include "domain/DomainModels.h"
#include "infrastructure/protocol/MessageValidator.h"

#include <QList>
#include <QString>
#include <QtGlobal>

namespace sio {

// 待入库事件（device_events 行；由仓储写入，设备行已保证存在）
struct PlannedEvent {
    QString deviceId;
    QString eventType;
    QString severity;
    QString message;
    qint64 occurredAtUtcMs = 0;
    QString rawJson; // 可空
    // 限频键（非空时调用方按 60 s 窗口限频，如 sensor_error 的 device+sensor；
    // 空 = 不限频）。
    QString rateKey;
};

struct TelemetryMapping {
    TelemetryData data;
    QList<PlannedEvent> sensorErrorCandidates; // 限频前候选
    QStringList warnings;                      // 仅日志（未注册 metric/未知 sensor_type/越精度）
};

TelemetryMapping mapTelemetry(const ValidatedMessage& msg, qint64 receivedAtUtcMs);
DeviceStatus mapStatus(const ValidatedMessage& msg, qint64 receivedAtUtcMs);
DeviceEvent mapEvent(const ValidatedMessage& msg, qint64 receivedAtUtcMs);
CommandResponse mapResponse(const ValidatedMessage& msg, qint64 receivedAtUtcMs);

// ---------------------------------------------------------------- 命令发布侧

struct CommandEnvelope {
    QString topic;       // iot/v1/devices/{device_id}/command
    QByteArray json;     // envelope 文本（键序固定：schema_version,message_id,
                         //   timestamp_utc_ms,command_id,device_id,type,command,parameters）
    QString requestJson; // 同 json（command_history.request_json）
};

// 发布前构建 + 校验（DATA_SCHEMA §1 ID 格式、MQTT §8 白名单与键集/范围）。
// 失败返回 AppError{1001|1002|1003}（subsystem="infra.mqtt"，retryable=false）。
Result<CommandEnvelope> buildCommandEnvelope(const CommandRequest& request,
                                             qint64 timestampUtcMs,
                                             const QString& messageId);

// ---------------------------------------------------------------- 查询响应 data 结构校验
// 命令关联层使用：response 自身不含命令名，须由 command_history 关联出命令后调用。
bool validateResponseDataForCommand(const QString& commandName,
                                    const json::Value& data, QString* err);

// json::Value → QVariant（data/applied → QVariantMap 用）
QVariant jsonToVariant(const json::Value& v);

} // namespace sio

#endif // SIO_INFRA_PROTOCOL_MAPPERS_H
