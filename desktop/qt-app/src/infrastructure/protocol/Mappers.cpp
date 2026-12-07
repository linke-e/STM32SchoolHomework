// Mappers.cpp — 归一化映射实现（依据见头文件）。
#include "infrastructure/protocol/Mappers.h"

#include "infrastructure/protocol/Registries.h"

#include <QDateTime>
#include <QTimeZone>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>

namespace sio {

namespace {

QDateTime tsFromMs(bool hasValue, qint64 ms)
{
    if (!hasValue)
        return QDateTime(); // 无效 QDateTime（= 协议 timestamp_utc_ms=null）
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::utc());
}

QVariantMap objectToVariantMap(const json::Value& obj)
{
    QVariantMap out;
    if (!obj.isObject())
        return out;
    for (const QString& k : obj.objectKeys())
        out.insert(k, jsonToVariant(obj.key(k)));
    return out;
}

} // namespace

QVariant jsonToVariant(const json::Value& v)
{
    switch (v.type()) {
    case json::Value::Type::Null: return QVariant();
    case json::Value::Type::Bool: return v.toBool();
    case json::Value::Type::Int: return QVariant::fromValue<qlonglong>(v.toInt());
    case json::Value::Type::Double: return v.toDouble();
    case json::Value::Type::String: return v.toString();
    case json::Value::Type::Array: {
        QVariantList list;
        for (qsizetype i = 0; i < v.size(); ++i)
            list.append(jsonToVariant(v.at(i)));
        return list;
    }
    case json::Value::Type::Object: return objectToVariantMap(v);
    }
    return QVariant();
}

TelemetryMapping mapTelemetry(const ValidatedMessage& msg, qint64 receivedAtUtcMs)
{
    TelemetryMapping out;
    out.data.deviceId = msg.topicDeviceId;
    out.data.messageId = msg.messageId;
    out.data.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(receivedAtUtcMs, QTimeZone::utc());
    out.data.deviceTimestampUtc =
        tsFromMs(msg.hasDeviceTimestamp, msg.deviceTimestampUtcMs);

    const json::Value& data = msg.data();
    out.data.sequence = static_cast<quint32>(data.key(QStringLiteral("sequence")).toInt());
    out.data.mcuUptimeMs = data.key(QStringLiteral("mcu_uptime_ms")).toInt();

    const json::Value& sensors = data.key(QStringLiteral("sensors"));
    for (qsizetype i = 0; i < sensors.size(); ++i) {
        const json::Value& s = sensors.at(i);
        SensorData sd;
        sd.sensorId = s.key(QStringLiteral("sensor_id")).toString();
        sd.sensorType = s.key(QStringLiteral("sensor_type")).toString();
        sd.status = s.key(QStringLiteral("status")).toString();

        if (!registry::isKnownSensorType(sd.sensorType))
            out.warnings << QStringLiteral("未知 sensor_type %1（透传，UI 按未知类型展示）")
                                .arg(sd.sensorType);

        const bool ok = sd.status == QLatin1String(registry::kSensorStatusOk);
        if (!ok) {
            sd.errorCode = static_cast<int>(s.key(QStringLiteral("error_code")).toInt());
            const json::Value& em = s.key(QStringLiteral("error_message"));
            if (em.isString())
                sd.errorMessage = em.toString();
            // status≠ok：metrics 恒空；生成 sensor_error 事件候选
        // （口径 = ADR-0005 J7：事件由 status≠ok 或"ok 且存在越界 metric"触发；
        // 未注册 metric 键仅 WARNING 不触发事件）
            out.data.sensors.append(sd);
            PlannedEvent ev;
            ev.deviceId = out.data.deviceId;
            ev.eventType = QLatin1String(registry::kQtEventSensorError);
            ev.severity = QStringLiteral("warning");
            ev.message = QStringLiteral("sensor %1 status=%2 error_code=%3%4")
                             .arg(sd.sensorId, sd.status)
                             .arg(sd.errorCode)
                             .arg(sd.errorMessage.isEmpty()
                                      ? QString()
                                      : QStringLiteral(" (%1)").arg(sd.errorMessage));
            ev.occurredAtUtcMs = receivedAtUtcMs;
            ev.rateKey = out.data.deviceId + QLatin1Char('\x1F') + sd.sensorId;
            out.sensorErrorCandidates.append(std::move(ev));
            continue;
        }

        sd.errorCode = 0; // ok 时恒 0
        const json::Value& values = s.key(QStringLiteral("values"));
        for (const QString& mk : values.objectKeys()) {
            const json::Value& mv = values.key(mk);
            const double v = mv.toDouble();
            const registry::MetricSpec* spec = registry::findMetric(mk);
            if (!spec) {
                // 未注册 metric key：忽略并告警，不入库（DATA_SCHEMA §2）；
                // 计入 rejectedMetricCount（INTERFACE_CONTRACTS SensorData 定义）。
                ++sd.rejectedMetricCount;
                out.warnings << QStringLiteral("未注册 metric key %1（sensor %2）——忽略")
                                    .arg(mk, sd.sensorId);
                continue;
            }
            if (registry::metricOutOfRange(mk, v)) {
                // 越界：逐 metric 拒收 + sensor_error 事件候选（限频后入库）
                ++sd.rejectedMetricCount;
                PlannedEvent ev;
                ev.deviceId = out.data.deviceId;
                ev.eventType = QLatin1String(registry::kQtEventSensorError);
                ev.severity = QStringLiteral("warning");
                ev.message = QStringLiteral("sensor %1 metric %2=%3 超出有效范围 [%4, %5]，已拒收")
                                 .arg(sd.sensorId, mk)
                                 .arg(v)
                                 .arg(spec->min)
                                 .arg(spec->max);
                ev.occurredAtUtcMs = receivedAtUtcMs;
                // 限频键为 device+sensor（同一 sensor 多个越界 metric 合并计入
                // 同一限频窗口）
                ev.rateKey = out.data.deviceId + QLatin1Char('\x1F') + sd.sensorId;
                out.sensorErrorCandidates.append(std::move(ev));
                continue;
            }
            // 越精度仅告警（发送方约束；接收方不拒收）
            const double scale = std::pow(10.0, spec->decimals);
            if (!std::isnan(v) && std::fabs(v * scale - std::round(v * scale)) > 1e-6) {
                out.warnings << QStringLiteral("metric %1=%2 精度超过 %3 位小数（告警不拒收）")
                                    .arg(mk).arg(v).arg(spec->decimals);
            }
            MetricValue mv2;
            mv2.key = mk;
            mv2.value = v;
            // CR-T03-6：注册表 unit 是 UTF-8 字节串（"°C" = C2 B0 43）；
            // QLatin1String 会逐字节误解码成 "Â°C"（C3 82 C2 B0 43）入库，
            // 必须按 UTF-8 解码。ASCII 单位（%RH/lx）两种解码等价，不受影响。
            mv2.unit = QString::fromUtf8(spec->unit);
            sd.metrics.append(std::move(mv2));
        }
        out.data.sensors.append(sd);
    }
    return out;
}

DeviceStatus mapStatus(const ValidatedMessage& msg, qint64 receivedAtUtcMs)
{
    DeviceStatus st;
    st.deviceId = msg.topicDeviceId;
    st.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(receivedAtUtcMs, QTimeZone::utc());
    const json::Value& data = msg.data();
    st.state = data.key(QStringLiteral("state")).toString();
    const json::Value& fw = data.key(QStringLiteral("firmware_version"));
    st.firmwareVersion = fw.isString() ? fw.toString() : QString(); // null → 空 = 未知
    const json::Value& rssi = data.key(QStringLiteral("wifi_rssi_dbm"));
    st.wifiRssiDbm = rssi.isInt() ? std::optional<qint64>(rssi.toInt()) : std::nullopt;
    st.brokerConnected = data.key(QStringLiteral("broker_connected")).toBool();
    return st;
}

DeviceEvent mapEvent(const ValidatedMessage& msg, qint64 receivedAtUtcMs)
{
    DeviceEvent ev;
    ev.deviceId = msg.topicDeviceId;
    const json::Value& data = msg.data();
    ev.eventType = data.key(QStringLiteral("event_type")).toString();
    ev.severity = data.key(QStringLiteral("severity")).toString();
    ev.message = data.key(QStringLiteral("message")).toString();
    // occurred_at：设备时间戳有效用之；否则用接收时刻（NOT NULL 约束）
    const qint64 occurredMs =
        msg.hasDeviceTimestamp ? msg.deviceTimestampUtcMs : receivedAtUtcMs;
    ev.occurredAtUtc = QDateTime::fromMSecsSinceEpoch(occurredMs, QTimeZone::utc());
    return ev;
}

CommandResponse mapResponse(const ValidatedMessage& msg, qint64 receivedAtUtcMs)
{
    Q_UNUSED(receivedAtUtcMs);
    CommandResponse r;
    const json::Value& root = msg.root;
    r.commandId = root.key(QStringLiteral("command_id")).toString();
    r.result = root.key(QStringLiteral("result")).toString();
    r.errorCode = static_cast<int>(root.key(QStringLiteral("error_code")).toInt());
    r.message = root.key(QStringLiteral("message")).toString();
    const json::Value& applied = root.key(QStringLiteral("applied"));
    if (applied.isObject())
        r.applied = objectToVariantMap(applied);
    const json::Value& data = root.key(QStringLiteral("data"));
    if (data.isObject())
        r.data = objectToVariantMap(data);
    return r;
}

Result<CommandEnvelope> buildCommandEnvelope(const CommandRequest& request,
                                             qint64 timestampUtcMs,
                                             const QString& messageId)
{
    if (!registry::isValidId(request.deviceId))
        return Result<CommandEnvelope>::fail(AppError(
            ErrorCode::InvalidParameters,
            QStringLiteral("device_id 不符合 DATA_SCHEMA §1 ID 格式"),
            QStringLiteral("infra.mqtt"), false));
    if (!registry::isValidId(request.commandId))
        return Result<CommandEnvelope>::fail(AppError(
            ErrorCode::InvalidParameters,
            QStringLiteral("command_id 不符合 DATA_SCHEMA §1 ID 格式"),
            QStringLiteral("infra.mqtt"), false));
    const registry::CommandSpec* spec = registry::findCommand(request.command);
    if (!spec)
        return Result<CommandEnvelope>::fail(AppError(
            ErrorCode::UnknownCommand,
            QStringLiteral("command 不在白名单（MQTT_PROTOCOL §8）"),
            QStringLiteral("infra.mqtt"), false));
    QString rangeKey;
    const QString why = registry::checkCommandParameters(*spec, request.parameters, &rangeKey);
    if (!why.isEmpty()) {
        const int code = rangeKey.isEmpty() ? 1002 : 1003;
        return Result<CommandEnvelope>::fail(AppError::make(
            code, why, QStringLiteral("infra.mqtt"), false));
    }

    // 键序固定；parameters 无参命令输出 {}
    QString paramsJson = QStringLiteral("{}");
    if (spec->hasInterval) {
        const qlonglong v = request.parameters.value(QStringLiteral("interval_ms")).toLongLong();
        paramsJson = QStringLiteral("{\"interval_ms\":%1}").arg(v);
    }

    QString json = QStringLiteral(
                       "{\"schema_version\":\"1.0\",\"message_id\":\"%1\","
                       "\"timestamp_utc_ms\":%2,\"command_id\":\"%3\","
                       "\"device_id\":\"%4\",\"type\":\"command\","
                       "\"command\":\"%5\",\"parameters\":%6}")
                       .arg(messageId)
                       .arg(timestampUtcMs)
                       .arg(request.commandId, request.deviceId, request.command)
                       .arg(paramsJson);

    CommandEnvelope env;
    env.topic = QStringLiteral("%1%2/command")
                    .arg(QLatin1String(registry::kTopicRootPrefix), request.deviceId);
    env.json = json.toUtf8();
    env.requestJson = json;
    return Result<CommandEnvelope>::ok(std::move(env));
}

bool validateResponseDataForCommand(const QString& commandName,
                                    const json::Value& data, QString* err)
{
    const registry::CommandSpec* spec = registry::findCommand(commandName);
    if (!spec) {
        if (err)
            *err = QStringLiteral("未知命令 %1").arg(commandName);
        return false;
    }
    if (!spec->isQuery) {
        if (err)
            *err = QStringLiteral("非查询类命令不得携带 data");
        return false;
    }
    if (commandName == QLatin1String("get_device_info"))
        return validateDeviceInfoData(data, err);
    if (commandName == QLatin1String("get_sensor_status"))
        return validateSensorStatusData(data, err);
    return false;
}

} // namespace sio
