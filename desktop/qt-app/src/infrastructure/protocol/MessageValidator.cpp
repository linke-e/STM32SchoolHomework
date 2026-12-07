// MessageValidator.cpp — 八步接收校验实现（依据见头文件；逐条注释对应文档条款）。
#include "infrastructure/protocol/MessageValidator.h"

#include "infrastructure/protocol/Registries.h"

#include <limits>
#include <optional>

namespace sio {

const char* msgTypeName(MsgType t)
{
    switch (t) {
    case MsgType::Telemetry: return "telemetry";
    case MsgType::Status: return "status";
    case MsgType::Event: return "event";
    case MsgType::Command: return "command";
    case MsgType::Response: return "response";
    }
    return "?";
}

bool msgTypeFromName(const QString& name, MsgType* out)
{
    struct { const char* n; MsgType t; } table[] = {
        { "telemetry", MsgType::Telemetry },
        { "status", MsgType::Status },
        { "event", MsgType::Event },
        { "command", MsgType::Command },
        { "response", MsgType::Response },
    };
    for (const auto& e : table) {
        if (name == QLatin1String(e.n)) {
            if (out)
                *out = e.t;
            return true;
        }
    }
    return false;
}

namespace {

using json::Value;

// 整数字面量字段读取：必须为 Int 类型（StrictJson 保证无小数点/指数），
// 且在 [lo, hi] 内。返回 std::nullopt = 校验失败（*err 填写原因）。
std::optional<qint64> intField(const Value& obj, const QString& key,
                               qint64 lo, qint64 hi, QString* err)
{
    const Value* v = obj.find(key);
    if (!v) {
        if (err)
            *err = QStringLiteral("缺少必填键 %1").arg(key);
        return std::nullopt;
    }
    if (!v->isInt()) {
        if (err)
            *err = QStringLiteral("%1 必须为 JSON 整数字面量").arg(key);
        return std::nullopt;
    }
    const qint64 x = v->toInt();
    if (x < lo || x > hi) {
        if (err)
            *err = QStringLiteral("%1 超出位宽/范围 [%2, %3]").arg(key).arg(lo).arg(hi);
        return std::nullopt;
    }
    return x;
}

// ---------------- 各类型 data 校验（步骤 8） ----------------

// telemetry（MQTT §4 = UART §4.1 透传，去掉 device_id、uptime_ms 更名 mcu_uptime_ms）
bool validateTelemetryData(const Value& data, QString* err)
{
    if (!data.isObject()) {
        *err = QStringLiteral("data 必须为 object");
        return false;
    }
    if (!intField(data, QStringLiteral("sequence"), 0,
                  qint64(registry::kU32Max), err))
        return false;
    if (!intField(data, QStringLiteral("mcu_uptime_ms"), 0,
                  qint64(registry::kU32Max), err))
        return false;
    const Value& sensors = data.key(QStringLiteral("sensors"));
    if (!sensors.isArray()) {
        *err = QStringLiteral("sensors 必须为数组（0..8 个元素）");
        return false;
    }
    if (sensors.size() > registry::kMaxSensorsPerTelemetry) {
        *err = QStringLiteral("sensors 元素数 %1 超过上限 8").arg(sensors.size());
        return false;
    }
    for (qsizetype i = 0; i < sensors.size(); ++i) {
        const Value& s = sensors.at(i);
        if (!s.isObject()) {
            *err = QStringLiteral("sensors[%1] 必须为 object").arg(i);
            return false;
        }
        const QString sid = s.key(QStringLiteral("sensor_id")).toString();
        if (!registry::isValidId(sid)) {
            *err = QStringLiteral("sensors[%1].sensor_id 不符合 ID 格式").arg(i);
            return false;
        }
        const QString stype = s.key(QStringLiteral("sensor_type")).toString();
        // 1..16 个可打印 ASCII（UART §4.1）；未知类型透传告警，不在此拒绝。
        if (!registry::isShortPrintableAscii(stype, 16)) {
            *err = QStringLiteral("sensors[%1].sensor_type 须为 1..16 可打印 ASCII").arg(i);
            return false;
        }
        const QString status = s.key(QStringLiteral("status")).toString();
        if (!registry::isSensorStatus(status)) {
            *err = QStringLiteral("sensors[%1].status 枚举非法（区分大小写）").arg(i);
            return false;
        }
        const Value& ec = s.key(QStringLiteral("error_code"));
        const bool ok = status == QLatin1String(registry::kSensorStatusOk);
        if (!ok) {
            // status≠ok：error_code 必填；=0 ⇔ ok（硬错误，OD-2 对齐）；
            // unavailable 必须 2003。未注册码：告警不拒绝（DATA_SCHEMA §5）。
            if (!ec.isInt()) {
                *err = QStringLiteral("sensors[%1].status≠ok 时 error_code 必填且为整数").arg(i);
                return false;
            }
            const qint64 code = ec.toInt();
            if (code == 0) {
                *err = QStringLiteral("sensors[%1].error_code=0 与 status=%2 矛盾")
                           .arg(i)
                           .arg(status);
                return false;
            }
            if (status == QLatin1String(registry::kSensorStatusUnavailable) && code != 2003) {
                *err = QStringLiteral("sensors[%1].status=unavailable 时 error_code 必须为 2003").arg(i);
                return false;
            }
        } else if (!ec.isNull() && !ec.isInt()) {
            *err = QStringLiteral("sensors[%1].error_code 类型非法").arg(i);
            return false;
        } else if (ec.isInt() && ec.toInt() != 0) {
            *err = QStringLiteral("sensors[%1].error_code=%2 与 status=ok 矛盾")
                       .arg(i).arg(ec.toInt());
            return false;
        }
        // error_message：可选（O）；键缺失或显式 null 均视为未提供；
        // 提供时须为 ≤64 可打印 ASCII。
        const Value& em = s.find(QStringLiteral("error_message")) != nullptr
                              ? s.key(QStringLiteral("error_message"))
                              : json::Value::nullValue();
        if (em.isString() && !em.toString().isEmpty()
            && !registry::isShortPrintableAscii(em.toString(), 64)) {
            *err = QStringLiteral("sensors[%1].error_message 须为 ≤64 可打印 ASCII").arg(i);
            return false;
        }
        if (!em.isNull() && !em.isString()
            && s.find(QStringLiteral("error_message")) != nullptr) {
            *err = QStringLiteral("sensors[%1].error_message 类型非法").arg(i);
            return false;
        }
        const Value& values = s.key(QStringLiteral("values"));
        if (!values.isObject()) {
            *err = QStringLiteral("sensors[%1].values 必须为 object（可为空）").arg(i);
            return false;
        }
        // 指标值：number 且有限（StrictJson 拒绝 NaN/Infinity 字面量）。
        // 未注册键/越界在入库侧逐 metric 处理——传输侧只告警不拒绝（DATA_SCHEMA §2）。
        const QList<QString> keys = values.objectKeys();
        for (const QString& mk : keys) {
            const Value& mv = values.key(mk);
            if (!mv.isNumber()) {
                *err = QStringLiteral("sensors[%1].values.%2 必须为 number")
                           .arg(i)
                           .arg(mk);
                return false;
            }
        }
    }
    return true;
}

// status（MQTT §5；firmware_version / wifi_rssi_dbm 键必填，遗嘱中可为 null）
bool validateStatusData(const Value& data, QString* err)
{
    if (!data.isObject()) {
        *err = QStringLiteral("data 必须为 object");
        return false;
    }
    const QString state = data.key(QStringLiteral("state")).toString();
    if (!(state == QLatin1String("online") || state == QLatin1String("offline"))) {
        *err = QStringLiteral("state 枚举非法（online|offline，区分大小写）");
        return false;
    }
    if (!data.find(QStringLiteral("firmware_version"))) {
        *err = QStringLiteral("firmware_version 键必填（string|null；遗嘱为 null）");
        return false;
    }
    const Value& fw = data.key(QStringLiteral("firmware_version"));
    if (!fw.isString() && !fw.isNull()) {
        *err = QStringLiteral("firmware_version 必须为 string 或 null");
        return false;
    }
    if (!data.find(QStringLiteral("wifi_rssi_dbm"))) {
        *err = QStringLiteral("wifi_rssi_dbm 键必填（int ∈ [-128,0] | null）");
        return false;
    }
    const Value& rssi = data.key(QStringLiteral("wifi_rssi_dbm"));
    if (!rssi.isInt() && !rssi.isNull()) {
        *err = QStringLiteral("wifi_rssi_dbm 必须为整数或 null");
        return false;
    }
    if (rssi.isInt() && (rssi.toInt() < -128 || rssi.toInt() > 0)) {
        *err = QStringLiteral("wifi_rssi_dbm 超出范围 [-128, 0]");
        return false;
    }
    const Value& bc = data.key(QStringLiteral("broker_connected"));
    if (!bc.isBool()) {
        *err = QStringLiteral("broker_connected 必须为 bool");
        return false;
    }
    return true;
}

// event（MQTT §6；severity 必须等于注册表值）
bool validateEventData(const Value& data, QString* err)
{
    if (!data.isObject()) {
        *err = QStringLiteral("data 必须为 object");
        return false;
    }
    const QString et = data.key(QStringLiteral("event_type")).toString();
    const registry::EventSpec* spec = registry::findEvent(et);
    if (!spec) {
        *err = QStringLiteral("event_type 不在冻结注册表（MQTT §6.1）");
        return false;
    }
    const QString sev = data.key(QStringLiteral("severity")).toString();
    if (sev != QLatin1String(spec->severity)) {
        *err = QStringLiteral("severity=%1 与注册表值 %2 不一致").arg(sev, spec->severity);
        return false;
    }
    const QString msg = data.key(QStringLiteral("message")).toString();
    if (msg.isEmpty() || msg.size() > 256) {
        *err = QStringLiteral("message 长度须为 1..256");
        return false;
    }
    return true;
}

// command（MQTT §7.1 + §8；Qt 发布侧与接收校验互为镜像）
bool validateCommandFields(const Value& root, QString* err)
{
    const QString commandId = root.key(QStringLiteral("command_id")).toString();
    if (!registry::isValidId(commandId)) {
        *err = QStringLiteral("command_id 不符合 ID 格式");
        return false;
    }
    const QString command = root.key(QStringLiteral("command")).toString();
    const registry::CommandSpec* spec = registry::findCommand(command);
    if (!spec) {
        *err = QStringLiteral("command 不在白名单（MQTT §8）");
        return false;
    }
    const Value& params = root.key(QStringLiteral("parameters"));
    if (!params.isObject()) {
        *err = QStringLiteral("parameters 必须为 object");
        return false;
    }
    QVariantMap pv;
    for (const QString& k : params.objectKeys()) {
        if (!params.key(k).isInt()) {
            *err = QStringLiteral("parameters.%1 必须为 JSON 整数字面量").arg(k);
            return false;
        }
        pv.insert(k, QVariant(params.key(k).toInt()));
    }
    QString rangeKey;
    const QString why = registry::checkCommandParameters(*spec, pv, &rangeKey);
    if (!why.isEmpty()) {
        *err = why;
        return false;
    }
    return true;
}

// response（MQTT §7.2）
bool validateResponseFields(const Value& root, QString* err)
{
    const QString commandId = root.key(QStringLiteral("command_id")).toString();
    if (!registry::isValidId(commandId)) {
        *err = QStringLiteral("command_id 不符合 ID 格式");
        return false;
    }
    const QString result = root.key(QStringLiteral("result")).toString();
    if (!registry::isValidResult(result)) {
        *err = QStringLiteral("result 枚举非法（success|rejected|error|timeout）");
        return false;
    }
    const Value& ec = root.key(QStringLiteral("error_code"));
    if (!ec.isInt()) {
        *err = QStringLiteral("error_code 必须为 JSON 整数字面量");
        return false;
    }
    QString violation;
    if (!registry::resultCodeConsistent(result, ec.toInt(), &violation)) {
        *err = violation;
        return false;
    }
    const QString msg = root.key(QStringLiteral("message")).toString();
    if (msg.isEmpty() || msg.size() > 256) {
        *err = QStringLiteral("message 长度须为 1..256");
        return false;
    }
    // applied：仅 set_sampling_interval success 必填（含 interval_ms）；其余情况
    // 出现则忽略（"不得携带"字段接收方忽略）。携带时可校验部分做结构校验。
    const Value& applied = root.key(QStringLiteral("applied"));
    if (applied.isObject() && result == QLatin1String("success")) {
        const Value& iv = applied.key(QStringLiteral("interval_ms"));
        if (!iv.isNull() && !iv.isInt()) {
            *err = QStringLiteral("applied.interval_ms 必须为 JSON 整数字面量");
            return false;
        }
        if (iv.isInt() && (iv.toInt() < 2000 || iv.toInt() > 3600000)) {
            *err = QStringLiteral("applied.interval_ms 越界 [2000, 3600000]");
            return false;
        }
    }
    // data：success 且携带时必须匹配 §7.3 两套结构之一（TV-MQTT-025 case3
    // 官方裁决：无命令上下文亦拒绝 garbage——OD-3 收紧）。响应不含命令名，
    // 无法选结构 → 双结构试探：任一完全通过即放行；都不通过则报"不匹配"
    // 并附两个结构的具体错误（官方判据要求错误文本含具体键名，如
    // "capabilities"/"mcu_uptime_ms"）。命令级精确校验仍在关联层
    // （validateResponseDataForCommand）。非 success 时 data 出现则忽略。
    const Value& data = root.key(QStringLiteral("data"));
    if (result == QLatin1String("success") && data.isObject()) {
        QString errInfo;
        QString errStatus;
        const bool okInfo = validateDeviceInfoData(data, &errInfo);
        const bool okStatus = validateSensorStatusData(data, &errStatus);
        if (!okInfo && !okStatus) {
            *err = QStringLiteral("success 响应 data 与 §7.3 device_info/"
                                  "sensor_status 结构不匹配（device_info: %1 | "
                                  "sensor_status: %2）")
                       .arg(errInfo, errStatus);
            return false;
        }
    } else if (!data.isNull() && !data.isObject()) {
        *err = QStringLiteral("response data 必须为 object");
        return false;
    }
    return true;
}

} // namespace

// ---------------- 查询响应 data 结构校验（MQTT §7.3；公开，见头文件） ----------------

// get_device_info：= UART DEVICE_INFO payload 去掉 device_id 后平铺。
bool validateDeviceInfoData(const Value& data, QString* err)
{
    if (!data.isObject()) {
        if (err)
            *err = QStringLiteral("get_device_info data 必须为 object");
        return false;
    }
    if (!registry::isShortPrintableAscii(
            data.key(QStringLiteral("device_model")).toString(), 32)) {
        if (err)
            *err = QStringLiteral("device_model 须为 1..32 可打印 ASCII");
        return false;
    }
    if (!registry::isShortPrintableAscii(
            data.key(QStringLiteral("firmware_version")).toString(), 32)) {
        if (err)
            *err = QStringLiteral("firmware_version 须为 1..32 可打印 ASCII");
        return false;
    }
    const Value& pv = data.key(QStringLiteral("protocol_version"));
    if (!pv.isString() || pv.toString() != QLatin1String("1.0")) {
        if (err)
            *err = QStringLiteral("protocol_version 必须为 \"1.0\"");
        return false;
    }
    const Value& caps = data.key(QStringLiteral("capabilities"));
    if (!caps.isObject()) {
        if (err)
            *err = QStringLiteral("capabilities 必须为 object");
        return false;
    }
    const char* capKeys[] = {
        "sampling_interval_min_ms", "sampling_interval_max_ms",
        "sampling_interval_default_ms",
    };
    qint64 minV = -1;
    qint64 maxV = -1;
    for (const char* ck : capKeys) {
        QString e2;
        auto v = intField(caps, QLatin1String(ck), 0, qint64(registry::kU32Max), &e2);
        if (!v) {
            if (err)
                *err = QStringLiteral("capabilities.%1 必须为 uint32 整数字面量").arg(ck);
            return false;
        }
        if (qstrcmp(ck, "sampling_interval_min_ms") == 0)
            minV = *v;
        if (qstrcmp(ck, "sampling_interval_max_ms") == 0)
            maxV = *v;
    }
    if (minV > maxV) {
        if (err)
            *err = QStringLiteral("capabilities: min > max");
        return false;
    }
    const Value& sensors = data.key(QStringLiteral("sensors"));
    if (!sensors.isArray() || sensors.size() < 1 || sensors.size() > 8) {
        if (err)
            *err = QStringLiteral("sensors 必须为 1..8 个元素的数组");
        return false;
    }
    for (qsizetype i = 0; i < sensors.size(); ++i) {
        const Value& s = sensors.at(i);
        if (!s.isObject()
            || !registry::isValidId(s.key(QStringLiteral("sensor_id")).toString())
            || !registry::isShortPrintableAscii(
                   s.key(QStringLiteral("sensor_type")).toString(), 16)) {
            if (err)
                *err = QStringLiteral("sensors[%1] 须含合法 sensor_id/sensor_type").arg(i);
            return false;
        }
    }
    return true;
}

// get_sensor_status：= UART SENSOR_STATUS payload 去 device_id，uptime 更名。
bool validateSensorStatusData(const Value& data, QString* err)
{
    if (!data.isObject()) {
        if (err)
            *err = QStringLiteral("get_sensor_status data 必须为 object");
        return false;
    }
    if (!intField(data, QStringLiteral("mcu_uptime_ms"), 0,
                  qint64(registry::kU32Max), err)) {
        if (err && !err->contains(QStringLiteral("mcu_uptime_ms")))
            *err = QStringLiteral("缺少必填键 mcu_uptime_ms");
        return false;
    }
    const Value& sensors = data.key(QStringLiteral("sensors"));
    if (!sensors.isArray() || sensors.size() > 8) {
        if (err)
            *err = QStringLiteral("sensors 必须为 0..8 个元素的数组");
        return false;
    }
    for (qsizetype i = 0; i < sensors.size(); ++i) {
        const Value& s = sensors.at(i);
        if (!s.isObject()) {
            if (err)
                *err = QStringLiteral("sensors[%1] 必须为 object").arg(i);
            return false;
        }
        if (!registry::isValidId(s.key(QStringLiteral("sensor_id")).toString())
            || !registry::isShortPrintableAscii(
                   s.key(QStringLiteral("sensor_type")).toString(), 16)) {
            if (err)
                *err = QStringLiteral("sensors[%1] 须含合法 sensor_id/sensor_type").arg(i);
            return false;
        }
        const QString status = s.key(QStringLiteral("status")).toString();
        if (!registry::isSensorStatus(status)) {
            if (err)
                *err = QStringLiteral("sensors[%1].status 枚举非法").arg(i);
            return false;
        }
        const Value& ec = s.key(QStringLiteral("error_code"));
        if (!ec.isInt()) {
            if (err)
                *err = QStringLiteral("sensors[%1].error_code 必填（整数）").arg(i);
            return false;
        }
        const bool ok = status == QLatin1String(registry::kSensorStatusOk);
        const qint64 code = ec.toInt();
        if ((code == 0) != ok) {
            if (err)
                *err = QStringLiteral("sensors[%1].error_code=0 ⇔ status=ok 矛盾").arg(i);
            return false;
        }
        if (status == QLatin1String(registry::kSensorStatusUnavailable) && code != 2003) {
            if (err)
                *err = QStringLiteral("sensors[%1].status=unavailable 时 error_code 必须为 2003").arg(i);
            return false;
        }
    }
    return true;
}

ValidateResult MessageValidator::validate(const QString& topic,
                                          const QByteArray& payload) const
{
    ValidateResult out;
    auto fail = [&](int step, const char* code, const QString& detail,
                    bool schemaMismatch = false) {
        out.ok = false;
        out.failure.step = step;
        out.failure.code = QLatin1String(code);
        out.failure.detail = detail;
        out.failure.schemaMismatch = schemaMismatch;
        return out;
    };

    QString topicDeviceId;
    QString topicLeaf;
    MsgType type = MsgType::Telemetry;

    // ---- 步骤 1：Topic 合法（根前缀、device_id 格式、末段为五者之一） ----
    const QString rootPrefix = QLatin1String(registry::kTopicRootPrefix);
    if (!topic.startsWith(rootPrefix))
        return fail(1, "topic_invalid",
                    QStringLiteral("Topic 不在根前缀 %1 下").arg(rootPrefix));
    const QString rest = topic.mid(rootPrefix.size());
    const qsizetype slash = rest.indexOf(u'/');
    if (slash <= 0 || slash == rest.size() - 1
        || rest.indexOf(u'/', slash + 1) != -1)
        return fail(1, "topic_invalid",
                    QStringLiteral("Topic 结构须为 iot/v1/devices/{device_id}/{leaf}"));
    topicDeviceId = rest.left(slash);
    topicLeaf = rest.mid(slash + 1);
    if (!registry::isValidId(topicDeviceId))
        return fail(1, "topic_invalid", QStringLiteral("Topic 内 device_id 格式非法"));
    if (!msgTypeFromName(topicLeaf, &type))
        return fail(1, "topic_invalid", QStringLiteral("Topic 末段非五种类型之一"));

    // ---- 步骤 2：JSON 可解析且顶层为 object ----
    json::ParseResult pr = json::parse(payload);
    if (!pr.ok)
        return fail(2, "json_parse", QStringLiteral("JSON 解析失败：%1").arg(pr.error));
    if (!pr.value.isObject())
        return fail(2, "json_parse", QStringLiteral("顶层必须为 JSON object"));
    const Value& root = pr.value;
    out.message.root = pr.value;

    // ---- 步骤 3：schema_version（缺失/格式非法/主版本不同 → 拒绝 + schema_mismatch） ----
    const Value& sv = root.key(QStringLiteral("schema_version"));
    if (!sv.isString() || !registry::isCompatibleSchemaVersion(sv.toString()))
        return fail(3, "schema_mismatch",
                    QStringLiteral("schema_version 缺失/格式非法/主版本不同（值=%1）")
                        .arg(sv.isString() ? sv.toString() : QStringLiteral("<非字符串>")),
                    /*schemaMismatch=*/true);

    // ---- 步骤 4：message_id 格式 ----
    const Value& mid = root.key(QStringLiteral("message_id"));
    if (!mid.isString() || !registry::isValidMessageId(mid.toString()))
        return fail(4, "message_id_format", QStringLiteral("message_id 格式非法"));

    // ---- 步骤 5：device_id 格式 + 与 Topic 段一致 ----
    const Value& dev = root.key(QStringLiteral("device_id"));
    if (!dev.isString() || !registry::isValidId(dev.toString()))
        return fail(5, "device_id_format", QStringLiteral("device_id 格式非法"));
    if (dev.toString() != topicDeviceId)
        return fail(5, "device_id_mismatch",
                    QStringLiteral("envelope device_id(%1) 与 Topic 段(%2) 不一致")
                        .arg(dev.toString(), topicDeviceId));

    // ---- 步骤 6：type 枚举 + 与 Topic 末段一致 ----
    const Value& tv = root.key(QStringLiteral("type"));
    MsgType envType;
    if (!tv.isString() || !msgTypeFromName(tv.toString(), &envType))
        return fail(6, "type_invalid", QStringLiteral("type 非五种枚举之一"));
    if (envType != type)
        return fail(6, "type_topic_mismatch",
                    QStringLiteral("type(%1) 与 Topic 末段(%2) 不一致")
                        .arg(tv.toString(), topicLeaf));

    // ---- 步骤 7：时间字段（§3.2 按类型必填矩阵） ----
    // telemetry/status/event/response：timestamp_utc_ms（键必填，int|null）与
    // gateway_uptime_ms（键必填，uint32 整数字面量）均必填。
    // command：timestamp_utc_ms 必填且非 null；gateway_uptime_ms/data 若出现则忽略。
    const bool isCommand = (type == MsgType::Command);
    {
        const Value* tsPtr = root.find(QStringLiteral("timestamp_utc_ms"));
        bool nullTs = false;
        qint64 tsVal = 0;
        qint64 upVal = 0;
        QStringList tfErrs;

        if (isCommand) {
            // command：timestamp_utc_ms 必填且非 null（§3.2）；gateway/data 出现则忽略
            if (!tsPtr)
                return fail(7, "time_fields",
                            QStringLiteral("command 的 timestamp_utc_ms 必填且为非 null 整数"));
            if (tsPtr->isNull())
                return fail(7, "time_fields",
                            QStringLiteral("command 的 timestamp_utc_ms 必填且为非 null 整数"));
            if (!tsPtr->isInt())
                return fail(7, "time_fields",
                            QStringLiteral("command 的 timestamp_utc_ms 必填且为非 null 整数"));
            tsVal = tsPtr->toInt();
            if (tsVal < 0)
                return fail(7, "time_fields", QStringLiteral("timestamp_utc_ms 必须 ≥0"));
        } else {
            // 官方判据（TV-MQTT-028）：一条错误聚合全部时间字段问题
            //（否则"两字段都缺"只报首个键，错过第二键的指名义务）
            if (!tsPtr)
                tfErrs << QStringLiteral("缺少必填键 timestamp_utc_ms");
            else if (tsPtr->isNull())
                nullTs = true; // 合法（未同步）
            else if (!tsPtr->isInt())
                tfErrs << QStringLiteral(
                    "timestamp_utc_ms 必须为 JSON 整数字面量或 null");
            else if (tsPtr->toInt() < 0)
                tfErrs << QStringLiteral("timestamp_utc_ms 必须 ≥0");
            else
                tsVal = tsPtr->toInt(); // CR-T03-5 修复：合法整数写回（原缺陷
                                        // 只校验不赋值 → deviceTimestampUtcMs
                                        // 恒 0 = epoch 0，违 DomainModels 契约）

            const Value* up = root.find(QStringLiteral("gateway_uptime_ms"));
            if (!up)
                tfErrs << QStringLiteral("缺少必填键 gateway_uptime_ms");
            else if (!up->isInt() || up->toInt() < 0
                     || up->toInt() > qint64(registry::kU32Max))
                tfErrs << QStringLiteral(
                    "gateway_uptime_ms 必须为 uint32 整数字面量");
            else
                upVal = up->toInt();

            if (!tfErrs.isEmpty())
                return fail(7, "time_fields", tfErrs.join(QStringLiteral("; ")));
        }
        out.message.hasDeviceTimestamp = !nullTs;
        out.message.deviceTimestampUtcMs = tsVal;
        out.message.gatewayUptimeMs = static_cast<quint32>(upVal);
    }
    out.message.topicDeviceId = topicDeviceId;
    out.message.type = type;
    out.message.messageId = mid.toString();

    // ---- 步骤 8：data / 类型专属字段 ----
    QString err;
    switch (type) {
    case MsgType::Telemetry:
        if (!validateTelemetryData(out.message.data(), &err))
            return fail(8, "data_invalid", err);
        break;
    case MsgType::Status:
        if (!validateStatusData(out.message.data(), &err))
            return fail(8, "data_invalid", err);
        break;
    case MsgType::Event:
        if (!validateEventData(out.message.data(), &err))
            return fail(8, "data_invalid", err);
        break;
    case MsgType::Command:
        if (!validateCommandFields(out.message.root, &err))
            return fail(8, "data_invalid", err);
        break;
    case MsgType::Response:
        if (!validateResponseFields(out.message.root, &err))
            return fail(8, "data_invalid", err);
        break;
    }

    out.ok = true;
    return out;
}

} // namespace sio
