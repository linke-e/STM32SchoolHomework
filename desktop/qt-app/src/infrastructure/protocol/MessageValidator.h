// MessageValidator.h — MQTT 收到消息的八步接收校验（MQTT_PROTOCOL v1.2 §3.3，冻结）。
//
// 校验顺序（任一步失败即丢弃，不进入业务处理；一消息归因首个失败项）：
//   1. Topic 合法（根前缀、device_id 格式、末段为五者之一）
//   2. JSON 可解析且顶层为 object
//   3. schema_version 缺失/格式非法/主版本不同 → 拒绝，并记 schema_mismatch(error)
//   4. message_id 格式
//   5. device_id 格式，且与 Topic 段一致
//   6. type 属于枚举，且与 Topic 末段一致
//   7. 该类型的时间字段（§3.2 按类型必填矩阵）
//   8. data / 类型专属字段校验（§4–§7）
//
// 补充规则：
//   - envelope 层与 data 层的未知键一律忽略。
//   - "不得携带"的字段（如 command 的 gateway_uptime_ms/data）若出现，接收方忽略。
//   - 整数型字段必须为 JSON 整数字面量（DATA_SCHEMA §4）；位宽超限拒绝。
//   - 查询类命令 success 响应的 data 结构校验在命令关联层完成（响应自身不含
//     command 名称，validator 只检查 data 为 object；见 CommandBook）。
//
// 注意：Qt 只订阅 telemetry/status/event/response，本校验器对 command 类型同样
// 完整实现（发布侧复用，保证发送 envelope 与接收校验互为镜像）。
#ifndef SIO_INFRA_PROTOCOL_MESSAGEVALIDATOR_H
#define SIO_INFRA_PROTOCOL_MESSAGEVALIDATOR_H

#include "infrastructure/protocol/StrictJson.h"

#include <QString>
#include <QtGlobal>

namespace sio {

// envelope type 枚举（MQTT §3.1）
enum class MsgType {
    Telemetry,
    Status,
    Event,
    Command,
    Response,
};
const char* msgTypeName(MsgType t);        // "telemetry"/...
bool msgTypeFromName(const QString& name, MsgType* out);

// 校验失败的结构化结果
struct ValidationFailure {
    int step = 0;          // 八步中的第几步（1–8；0=未失败）
    QString code;          // 稳定标识：topic_invalid / json_parse / schema_mismatch /
                           //   message_id_format / device_id_format / device_id_mismatch /
                           //   type_invalid / type_topic_mismatch / time_fields / data_invalid
    QString detail;        // 人类可读说明（进日志）
    bool schemaMismatch = false; // 第 3 步失败恒为 true（需写 schema_mismatch 事件）
};

// 校验成功后的可用上下文
struct ValidatedMessage {
    QString topicDeviceId;   // Topic 段（= envelope device_id）
    MsgType type = MsgType::Telemetry;
    QString messageId;
    // 时间字段：hasDeviceTimestamp=false ⇔ timestamp_utc_ms=null（无效时刻）
    bool hasDeviceTimestamp = false;
    qint64 deviceTimestampUtcMs = 0;
    quint32 gatewayUptimeMs = 0;
    json::Value root;        // 解析树（步骤 8 的 data 校验已通过）
    json::Value data() const { return root.key(QStringLiteral("data")); }
};

struct ValidateResult {
    bool ok = false;
    ValidationFailure failure;
    ValidatedMessage message; // ok=true 时有效
};

class MessageValidator {
public:
    // maxDataSensors 等上限取自注册表；可注入便于测试压边界。
    ValidateResult validate(const QString& topic, const QByteArray& payload) const;
};

// 查询类命令 success 响应的 data 结构校验（MQTT §7.3；命令关联层使用，
// 实现于 MessageValidator.cpp，Mappers.cpp 复用）。
bool validateDeviceInfoData(const json::Value& data, QString* err);
bool validateSensorStatusData(const json::Value& data, QString* err);

} // namespace sio

#endif // SIO_INFRA_PROTOCOL_MESSAGEVALIDATOR_H
