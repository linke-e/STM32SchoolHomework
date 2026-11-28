// Registries.h — DATA_SCHEMA / MQTT_PROTOCOL 冻结注册表的 C++ 镜像。
//
// 唯一权威来源是文档；本文件是实现镜像（v1.2.0），任何不一致以文档为准并向
// Agent 00 报告。修改本文件前必须先修改对应协议文档（ADR 流程）。
//
// 依据：
//   - DATA_SCHEMA.md v1.2 §1（ID/message_id 格式）§2（指标注册表）§3（状态枚举）
//     §4（位宽/整数字面量）§5（错误码）§6（schema_version）
//   - MQTT_PROTOCOL.md v1.2 §2（Topic）§3（envelope）§6.1（event 注册表）
//     §7（command/response）§8（命令白名单）
//   - UART_PROTOCOL.md v1.2 §4.1（telemetry payload 字段约束，经 MQTT §4 透传）
#ifndef SIO_INFRA_PROTOCOL_REGISTRIES_H
#define SIO_INFRA_PROTOCOL_REGISTRIES_H

#include <QString>
#include <QVariantMap>
#include <QtGlobal>

namespace sio {
namespace registry {

// ---------------------------------------------------------------- 版本
inline constexpr const char* kSchemaVersion = "1.0"; // 当前值（DATA_SCHEMA §6）
inline constexpr const char* kSchemaVersionMajor = "1"; // 主版本号字符串（精确比较）

// ---------------------------------------------------------------- ID 格式（DATA_SCHEMA §1）
// device_id / sensor_id / command_id：
//   正则 ^[a-z0-9_][a-z0-9_-]{0,31}$，精确整串匹配（禁止尾随换行等）。
bool isValidId(const QString& id);

// message_id：^[A-Za-z0-9_-]{1,64}$，精确整串匹配。
bool isValidMessageId(const QString& id);

// schema_version：^[0-9]+\.[0-9]+$ 且主版本号（点号前部分）与当前主版本
// 精确字符串相等。DATA_SCHEMA §6 判定顺序的 1+2 合并：
//   - 缺失/格式非法 → false（记 schema_mismatch）
//   - "1.x"（主版本相同）→ true；"2.0" → false
//   - 解释性判定（REVIEW_T05-001 §6 TV-MQTT-029 规划预期）："01.0" 拒绝——
//     主版本号按字符串精确比较，不做数值归一化。
bool isCompatibleSchemaVersion(const QString& v);
// 仅格式检查（不含主版本判定）。
bool isSchemaVersionFormat(const QString& v);

// ---------------------------------------------------------------- 指标注册表（DATA_SCHEMA §2）
struct MetricSpec {
    const char* key;
    const char* unit;
    double min;   // 含端点
    double max;   // 含端点
    int decimals; // 数值精度（发送方约束；接收方越精度仅告警）
};

inline constexpr MetricSpec kMetrics[] = {
    { "temperature_c", "\xC2\xB0" "C", -40.0, 80.0, 1 },      // °C
    { "humidity_rh", "%RH", 0.0, 100.0, 1 },
    { "illuminance_lux", "lx", 0.0, 54612.5, 1 },
};

const MetricSpec* findMetric(const QString& key);
// 越界判定（含端点）。仅对已注册 metric 调用。
bool metricOutOfRange(const QString& key, double v);

// ---------------------------------------------------------------- 状态枚举（DATA_SCHEMA §3）
inline constexpr const char* kSensorStatusOk = "ok";
inline constexpr const char* kSensorStatusError = "error";
inline constexpr const char* kSensorStatusUnavailable = "unavailable";
bool isSensorStatus(const QString& s);

// ---------------------------------------------------------------- sensor_type（DATA_SCHEMA §1）
inline constexpr const char* kSensorTypeDht22 = "DHT22";
inline constexpr const char* kSensorTypeBh1750 = "BH1750";
// 未注册 sensor_type：透传 + 告警（不拒绝）。
bool isKnownSensorType(const QString& t);

// ---------------------------------------------------------------- envelope 常量（MQTT §2/§3）
inline constexpr const char* kTopicRootPrefix = "iot/v1/devices/";
inline constexpr int kMaxSensorsPerTelemetry = 8;   // UART §4.1 数组上限（v1.2 J18）
inline constexpr quint32 kU32Max = 4294967295u;     // uint32 上限（DATA_SCHEMA §4）

// ---------------------------------------------------------------- event 注册表（MQTT §6.1，11 项冻结）
struct EventSpec {
    const char* type;
    const char* severity; // severity 必须等于注册表值（v1.2）
};
inline constexpr EventSpec kEventTypes[] = {
    { "gateway_started", "info" },
    { "wifi_connected", "info" },
    { "wifi_disconnected", "error" },
    { "mqtt_connected", "info" },
    { "mqtt_disconnected", "error" },
    { "stm32_heartbeat_lost", "error" },
    { "stm32_heartbeat_recovered", "info" },
    { "uart_error_rate_high", "warning" },
    { "uart_error_rate_recovered", "info" },
    { "publish_failed", "warning" },
    { "schema_mismatch", "error" },
};
const EventSpec* findEvent(const QString& type);

// Qt 自建事件类型（DATABASE_SCHEMA §4.3；写库层使用，非 MQTT event_type）
inline constexpr const char* kQtEventSensorError = "sensor_error";
inline constexpr const char* kQtEventDeviceStatusChanged = "device_status_changed";
inline constexpr const char* kQtEventDbWriteFailed = "db_write_failed";

// ---------------------------------------------------------------- 命令白名单（MQTT §8 冻结）
struct CommandSpec {
    const char* name;
    bool hasInterval;         // parameters 恰为 {interval_ms}
    bool isQuery;             // get_device_info / get_sensor_status（success 响应必带 data）
    int intervalMin = 0;      // 含端点（仅 hasInterval）
    int intervalMax = 0;
};
inline constexpr CommandSpec kCommands[] = {
    { "set_sampling_interval", true, false, 2000, 3600000 },
    { "get_device_info", false, true, 0, 0 },
    { "get_sensor_status", false, true, 0, 0 },
};
const CommandSpec* findCommand(const QString& name);
// 白名单键集精确匹配：多、少键均为违规（v1.2 J5/Q5）。
// 返回空串 = 合法；否则返回违规描述（用于 1002/1003 判定说明）。
QString checkCommandParameters(const CommandSpec& spec, const QVariantMap& params,
                               QString* outOfRangeName = nullptr);

// ---------------------------------------------------------------- result 枚举与错误码类别（DATA_SCHEMA §5）
// result ∈ {success, rejected, error, timeout}；
//   rejected → 1001–1004；error → 1005；timeout → 1006；error_code=0 ⇔ success。
// 不满足对应关系的响应视为校验失败。
bool isValidResult(const QString& r);
// 合法时返回 true；非法时 outCategory 填写违规描述。
bool resultCodeConsistent(const QString& result, qint64 errorCode, QString* outViolation = nullptr);

// ---------------------------------------------------------------- 字符串约束（UART §5 / v1.2 J18）
// 可打印 ASCII（0x20–0x7E）检查——接收方对来自发送方的字符串做此校验
// （发送方约束；接收方校验失败按整条消息处理失败对待）。
bool isPrintableAscii(const QString& s);
// 1..maxLen 个可打印 ASCII。
bool isShortPrintableAscii(const QString& s, int maxLen);

} // namespace registry
} // namespace sio

#endif // SIO_INFRA_PROTOCOL_REGISTRIES_H
