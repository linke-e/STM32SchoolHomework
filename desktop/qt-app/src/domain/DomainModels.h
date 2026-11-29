// DomainModels.h — Qt 领域模型（头文件状态：[FROZEN]，ADR-0005 J4——结构与
// namespace sio / Q_DECLARE_METATYPE / operator== 打包方式一并批准）。
//
// 结构体成员与语义逐字对应 INTERFACE_CONTRACTS v1.2，仅外加：
//   - namespace sio（打包，不改变结构形状）；
//   - Q_DECLARE_METATYPE（queued signal 跨线程传值所需）；
//   - 相等比较（供测试；不属于协议语义）。
//
// 契约要点（实现侧强制义务，见 infrastructure/protocol 层）：
//   - Infrastructure 在解析阶段完成归一化：status=ok 但越界/未注册的 metric 不进入
//     metrics，计入 rejectedMetricCount（越界另生成 sensor_error 事件，DATA_SCHEMA §2）。
//   - timestamp_utc_ms=null 必须表示为无效 QDateTime（QDateTime()），不得 epoch 0。
//   - DeviceStatus 以 std::optional 表示未知 RSSI；firmwareVersion 空串 = 未知（遗嘱）。
#ifndef SIO_DOMAIN_DOMAINMODELS_H
#define SIO_DOMAIN_DOMAINMODELS_H

#include <QDateTime>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QVariantMap>
#include <QtGlobal>

#include <optional>

namespace sio {

struct MetricValue {
    QString key;      // DATA_SCHEMA §2 注册表键
    double value;     // 仅有效样本（已注册且在范围内）
    QString unit;
};

struct SensorData {
    QString sensorId;
    QString sensorType;          // "DHT22" | "BH1750" | 其他（UI 按未知类型展示）
    QString status;              // "ok" | "error" | "unavailable"
    int errorCode = 0;           // DATA_SCHEMA §5；status==ok 时恒为 0
    QString errorMessage;
    QList<MetricValue> metrics;  // status!=ok 时为空
    int rejectedMetricCount = 0; // status==ok 时因越界/未注册被拒收的 metric 数
};

struct TelemetryData {
    QString deviceId;
    QString messageId;
    quint32 sequence = 0;         // payload 业务序列（uint32）
    QDateTime deviceTimestampUtc; // timestamp_utc_ms=null → 无效 QDateTime（不得 epoch 0）
    qint64 mcuUptimeMs = 0;
    QDateTime receivedAtUtc;
    QList<SensorData> sensors;
};

struct DeviceStatus {
    QString deviceId;
    QString state;                // "online" | "offline"
    QString firmwareVersion;      // 空 = 未知（遗嘱消息）
    std::optional<qint64> wifiRssiDbm; // -128..0；无值 = 未知（遗嘱消息）
    bool brokerConnected = false;
    QDateTime receivedAtUtc;
};

struct DeviceEvent {
    QString deviceId;
    QString eventType;   // MQTT_PROTOCOL §6.1 ∪ DATABASE_SCHEMA §4.3 注册表
    QString severity;    // "info" | "warning" | "error"
    QString message;
    QDateTime occurredAtUtc;
};

struct CommandRequest {
    QString deviceId;
    QString commandId;      // DATA_SCHEMA §1 ID 格式，Qt 生成
    QString command;        // MQTT_PROTOCOL §8 白名单
    QVariantMap parameters; // 键集必须与白名单完全一致
};

struct CommandResponse {
    QString commandId;
    QString result;      // "success" | "rejected" | "error" | "timeout"
    int errorCode = 0;   // DATA_SCHEMA §5；result==success 时恒为 0
    QString message;
    QVariantMap applied; // 仅 set_sampling_interval success
    QVariantMap data;    // 仅查询类命令 success
};

// ---- 相等比较（测试辅助，非协议语义） ----
inline bool operator==(const MetricValue& a, const MetricValue& b)
{
    return a.key == b.key && a.value == b.value && a.unit == b.unit;
}
inline bool operator==(const SensorData& a, const SensorData& b)
{
    return a.sensorId == b.sensorId && a.sensorType == b.sensorType
        && a.status == b.status && a.errorCode == b.errorCode
        && a.errorMessage == b.errorMessage && a.metrics == b.metrics
        && a.rejectedMetricCount == b.rejectedMetricCount;
}
inline bool operator==(const TelemetryData& a, const TelemetryData& b)
{
    return a.deviceId == b.deviceId && a.messageId == b.messageId
        && a.sequence == b.sequence && a.deviceTimestampUtc == b.deviceTimestampUtc
        && a.mcuUptimeMs == b.mcuUptimeMs && a.receivedAtUtc == b.receivedAtUtc
        && a.sensors == b.sensors;
}
inline bool operator==(const DeviceStatus& a, const DeviceStatus& b)
{
    return a.deviceId == b.deviceId && a.state == b.state
        && a.firmwareVersion == b.firmwareVersion
        && a.wifiRssiDbm == b.wifiRssiDbm
        && a.brokerConnected == b.brokerConnected
        && a.receivedAtUtc == b.receivedAtUtc;
}
inline bool operator==(const DeviceEvent& a, const DeviceEvent& b)
{
    return a.deviceId == b.deviceId && a.eventType == b.eventType
        && a.severity == b.severity && a.message == b.message
        && a.occurredAtUtc == b.occurredAtUtc;
}

} // namespace sio

Q_DECLARE_METATYPE(sio::MetricValue)
Q_DECLARE_METATYPE(sio::SensorData)
Q_DECLARE_METATYPE(sio::TelemetryData)
Q_DECLARE_METATYPE(sio::DeviceStatus)
Q_DECLARE_METATYPE(sio::DeviceEvent)
Q_DECLARE_METATYPE(sio::CommandRequest)
Q_DECLARE_METATYPE(sio::CommandResponse)

#endif // SIO_DOMAIN_DOMAINMODELS_H
