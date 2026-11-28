// tst_protocol_validation.cpp — 协议层：StrictJson、八步校验、幂等/限频/序列、
// 查询响应 data 结构校验、命令 envelope 镜像。
//
// 向量重放原则（tests/qt/README：不重新发明断言）：从 tests/vectors/TV-MQTT/
// tv-mqtt.json 机器可读向量重放"可映射到 Qt 产品层"的用例。向量集为 1.0.0
// （v1.1 基线），依据 REVIEW_T05-001 §3.1（OD-1~OD-8）与 ADR-0003 的裁决，
// 产品实现按 v1.2 语义执行：
//   - ID/message_id/schema_version 精确整串匹配（OD-1）；
//   - telemetry error_code=0 ⇔ status=ok 为硬错误（OD-2）；
//   - severity 必须等于注册表值（OD-8）。
// 不可映射到 Qt 层的向量（UART 帧层、ESP 限频器、QoS/retain 常量、事件限频
// 状态机）仍由 Agent 05 的 fixture 执行器覆盖。
#include <QtTest>

#include "infrastructure/mqtt/TopicManager.h"
#include "infrastructure/protocol/Hygiene.h"
#include "infrastructure/protocol/Mappers.h"
#include "infrastructure/protocol/MessageValidator.h"
#include "infrastructure/protocol/Registries.h"
#include "infrastructure/protocol/StrictJson.h"

#include <QFile>

using namespace sio;

namespace {

MessageValidator validator;

QString vectorPath(const QString& rel)
{
    return QStringLiteral(SIO_REPO_ROOT) + QStringLiteral("/tests/vectors/") + rel;
}

// 严格 JSON 写出器：整数不带小数点（QJson 存储把 1 与 1.0 统一为 double；
// 向量约定整数语义，对整值双精度输出整数字面量）。
class StrictWriter {
public:
    static QByteArray obj(const QJsonObject& o)
    {
        QByteArray out = "{";
        bool first = true;
        for (auto it = o.begin(); it != o.end(); ++it) {
            if (!first)
                out += ",";
            first = false;
            out += quote(it.key()) + ":" + value(it.value());
        }
        return out + "}";
    }
    static QByteArray value(const QJsonValue& v)
    {
        switch (v.type()) {
        case QJsonValue::Object: return obj(v.toObject());
        case QJsonValue::Array: {
            QByteArray out = "[";
            bool first = true;
            for (const QJsonValue& x : v.toArray()) {
                if (!first)
                    out += ",";
                first = false;
                out += value(x);
            }
            return out + "]";
        }
        case QJsonValue::Bool:
            return v.toBool() ? QByteArray("true") : QByteArray("false");
        case QJsonValue::Double: {
            const double d = v.toDouble();
            if (d == double(qint64(d)) && qFabs(d) < 1e15)
                return QByteArray::number(qint64(d));
            return QByteArray::number(d, 'g', 15);
        }
        case QJsonValue::String: return quote(v.toString());
        case QJsonValue::Null:
        default: return "null";
        }
    }
    static QByteArray quote(const QString& s)
    {
        QByteArray out = "\"";
        for (const QChar c : s) {
            switch (c.unicode()) {
            case u'"': out += "\\\""; break;
            case u'\\': out += "\\\\"; break;
            case u'\n': out += "\\n"; break;
            case u'\r': out += "\\r"; break;
            case u'\t': out += "\\t"; break;
            default:
                if (c.unicode() < 0x20) {
                    out += QStringLiteral("\\u%1")
                               .arg(int(c.unicode()), 4, 16, QLatin1Char('0'))
                               .toLatin1();
                } else if (c.unicode() < 0x80) {
                    out += char(c.unicode());
                } else {
                    out += QString(c).toUtf8();
                }
            }
        }
        return out + "\"";
    }
};

QJsonObject loadVector(const QString& file, const QString& id, bool* found)
{
    *found = false;
    QFile f(vectorPath(file));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return {};
    const QJsonArray vecs = doc.object().value(QStringLiteral("vectors")).toArray();
    for (const QJsonValue& v : vecs) {
        if (v.toObject().value(QStringLiteral("id")).toString() == id) {
            *found = true;
            return v.toObject();
        }
    }
    return {};
}

QJsonObject msgOf(const QJsonObject& vec)
{
    const QJsonObject inp = vec.value(QStringLiteral("input")).toObject();
    if (inp.contains(QStringLiteral("message")))
        return inp.value(QStringLiteral("message")).toObject();
    // cases 型向量：取 template 作为代表样本（其 expected 为必拒）
    return inp.value(QStringLiteral("template")).toObject();
}

QString topicOf(const QJsonObject& vec)
{
    return vec.value(QStringLiteral("input")).toObject()
        .value(QStringLiteral("topic")).toString();
}

} // namespace

class TestProtocolValidation : public QObject {
    Q_OBJECT

private slots:
    void strict_json_integer_literals();
    void strict_json_rejects();
    void strict_json_utf8_and_depth();
    void id_and_message_id_exact_match();
    void schema_version_rules();
    void telemetry_error_code_symmetry();
    void status_firmware_and_rssi_keys_required();
    void event_severity_must_equal_registry();
    void uint32_width_enforced();
    void replay_tv_mqtt();
    void query_response_data_structure();
    void dedup_device_scoped();
    void rate_limiter_window_boundary();
    void sequence_wrap_and_gaps();
    void command_envelope_build_and_mirror();
    void topic_manager_parse_and_filters();
};

void TestProtocolValidation::strict_json_integer_literals()
{
    // "1" 是整数；"1.0"/"1e3" 是浮点；"1" 字符串不是数
    auto r1 = json::parse("{\"a\":1}");
    QVERIFY(r1.ok);
    QVERIFY(r1.value.key(QStringLiteral("a")).isInt());
    auto r2 = json::parse("{\"a\":1.0}");
    QVERIFY(r2.ok);
    QVERIFY(r2.value.key(QStringLiteral("a")).isDouble());
    QVERIFY(!r2.value.key(QStringLiteral("a")).isInt());
    auto r3 = json::parse("{\"a\":1e3}");
    QVERIFY(r3.ok);
    QVERIFY(!r3.value.key(QStringLiteral("a")).isInt());
    auto r4 = json::parse("{\"a\":\"1\"}");
    QVERIFY(r4.ok);
    QVERIFY(r4.value.key(QStringLiteral("a")).isString());
    // int64 边界与溢出
    auto big = json::parse("{\"a\":9223372036854775807}");
    QVERIFY(big.ok);
    QCOMPARE(big.value.key(QStringLiteral("a")).toInt(),
             qint64(9223372036854775807LL));
    auto over = json::parse("{\"a\":9223372036854775808}");
    QVERIFY(!over.ok);
    // 时间戳精度（> 2^53 仍保真——QJsonDocument 会丢精度）
    auto ts = json::parse("{\"t\":1795750000123456789}");
    QVERIFY(ts.ok);
    QCOMPARE(ts.value.key(QStringLiteral("t")).toInt(),
             qint64(1795750000123456789LL));
    // 前导零非法（严格 JSON）
    QVERIFY(!json::parse("{\"a\":01}").ok);
    QVERIFY(json::parse("{\"a\":0}").ok);
    QVERIFY(json::parse("{\"a\":-0}").ok);
}

void TestProtocolValidation::strict_json_rejects()
{
    QVERIFY(!json::parse("").ok);
    QVERIFY(!json::parse("NaN").ok);
    QVERIFY(!json::parse("Infinity").ok);
    QVERIFY(!json::parse("{\"a\":NaN}").ok);
    QVERIFY(!json::parse("{\"a\":1e999}").ok); // 非有限
    QVERIFY(!json::parse("[1,2,]").ok); // 尾随逗号
    QVERIFY(!json::parse("{\"a\":1}}").ok); // 尾随内容
    QVERIFY(!json::parse("// comment\n{}").ok);
    QVERIFY(!json::parse("{'a':1}").ok);
    QVERIFY(!json::parse(QByteArray("\xEF\xBB\xBF{}")).ok); // BOM 拒绝
}

void TestProtocolValidation::strict_json_utf8_and_depth()
{
    QVERIFY(!json::parse(QByteArray("{\"a\":\"\xC3\x28\"}")).ok); // 非法 UTF-8
    auto ok = json::parse(QStringLiteral("{\"msg\":\"中文\"}").toUtf8());
    QVERIFY(ok.ok);
    QCOMPARE(ok.value.key(QStringLiteral("msg")).toString(),
             QStringLiteral("中文"));
    // 转义：\uXXXX 与代理对
    auto esc = json::parse("{\"a\":\"\\u4e2d\\u6587\"}");
    QVERIFY(esc.ok);
    QCOMPARE(esc.value.key(QStringLiteral("a")).toString(),
             QStringLiteral("中文"));
    auto emoji = json::parse("{\"a\":\"\\uD83D\\uDE00\"}");
    QVERIFY(emoji.ok);
    QCOMPARE(emoji.value.key(QStringLiteral("a")).toString(),
             QString::fromUtf8("\xF0\x9F\x98\x80"));
    QVERIFY(!json::parse("{\"a\":\"\\uD83D\"}").ok); // 孤立高代理
    QVERIFY(!json::parse("{\"a\":\"\\u0041\" \"b\"}").ok);
    // 深度上限（默认 16）
    QByteArray deep;
    for (int i = 0; i < 17; ++i)
        deep += "[";
    deep += "1";
    for (int i = 0; i < 17; ++i)
        deep += "]";
    QVERIFY(!json::parse(deep).ok);
}

void TestProtocolValidation::id_and_message_id_exact_match()
{
    // OD-1：精确整串匹配——尾随换行不得放行
    QVERIFY(registry::isValidId(QStringLiteral("stm32_001")));
    QVERIFY(registry::isValidId(QStringLiteral("a")));
    QVERIFY(registry::isValidId(QStringLiteral("cmd-001")));
    QVERIFY(registry::isValidId(QStringLiteral("_abc"))); // 首字符 = [a-z0-9_]
    QVERIFY(!registry::isValidId(QStringLiteral("stm32_001\n")));
    QVERIFY(!registry::isValidId(QStringLiteral(" STM32_001")));
    QVERIFY(!registry::isValidId(QStringLiteral("STM32_001"))); // 大写
    QVERIFY(!registry::isValidId(QStringLiteral("a b")));
    QVERIFY(!registry::isValidId(QString()));
    QVERIFY(!registry::isValidId(QString(33, 'a')));
    QVERIFY(registry::isValidMessageId(
        QStringLiteral("a6a0c5b8-0000-4000-8000-000000000001")));
    QVERIFY(registry::isValidMessageId(QString(64, 'A')));
    QVERIFY(!registry::isValidMessageId(QString(65, 'A')));
    QVERIFY(!registry::isValidMessageId(QStringLiteral("m\n")));
    QVERIFY(!registry::isValidMessageId(QStringLiteral("a b/c#")));
}

void TestProtocolValidation::schema_version_rules()
{
    QVERIFY(registry::isSchemaVersionFormat(QStringLiteral("1.0")));
    QVERIFY(registry::isSchemaVersionFormat(QStringLiteral("1.9")));
    QVERIFY(!registry::isSchemaVersionFormat(QStringLiteral("1")));
    QVERIFY(!registry::isSchemaVersionFormat(QStringLiteral("1.x")));
    QVERIFY(!registry::isSchemaVersionFormat(QStringLiteral(" 1.0")));
    QVERIFY(registry::isSchemaVersionFormat(QStringLiteral("01.0"))); // 格式合法…
    // …主版本字符串不等 → 拒（REVIEW_T05-001 §6 TV-MQTT-029 计划预期）
    QVERIFY(!registry::isCompatibleSchemaVersion(QStringLiteral("01.0")));
    QVERIFY(registry::isCompatibleSchemaVersion(QStringLiteral("1.0")));
    QVERIFY(registry::isCompatibleSchemaVersion(QStringLiteral("1.9")));
    QVERIFY(!registry::isCompatibleSchemaVersion(QStringLiteral("2.0")));
}

// OD-2：error_code=0 ⇔ status=ok；unavailable ⇔ 2003；未知 sensor_type 透传
void TestProtocolValidation::telemetry_error_code_symmetry()
{
    const QString topic = QStringLiteral("iot/v1/devices/stm32_001/telemetry");
    auto envelope = [](const QString& sensors, const char* mid = "m1") {
        return QStringLiteral(
                   "{\"schema_version\":\"1.0\",\"message_id\":\"%1\",\"device_id\":"
                   "\"stm32_001\",\"timestamp_utc_ms\":null,\"gateway_uptime_ms\":1,"
                   "\"type\":\"telemetry\",\"data\":{\"sequence\":1,"
                   "\"mcu_uptime_ms\":2,\"sensors\":%2}}")
            .arg(QString::fromLatin1(mid), sensors)
            .toUtf8();
    };
    auto expectFail = [&](const QString& sensors, const char* what) {
        const auto r = validator.validate(topic, envelope(sensors));
        QVERIFY2(!r.ok, what);
    };
    auto expectOk = [&](const QString& sensors, const char* what) {
        const auto r = validator.validate(topic, envelope(sensors));
        QVERIFY2(r.ok, qPrintable(QStringLiteral("%1: %2")
                                      .arg(what, r.failure.detail)));
    };

    expectFail(QStringLiteral(
                   "[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\",\"status\":"
                   "\"error\",\"error_code\":0,\"values\":{}}]"),
               "error+0 must reject (OD-2)");
    expectFail(QStringLiteral(
                   "[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\",\"status\":"
                   "\"unavailable\",\"error_code\":9999,\"values\":{}}]"),
               "unavailable+9999 must reject");
    expectOk(QStringLiteral(
                 "[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\",\"status\":"
                 "\"unavailable\",\"error_code\":2003,\"values\":{}}]"),
             "unavailable+2003 ok");
    expectOk(QStringLiteral(
                 "[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\",\"status\":"
                 "\"error\",\"error_code\":2001,\"values\":{}}]"),
             "error+2001 ok");
    expectFail(QStringLiteral(
                   "[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\",\"status\":"
                   "\"ok\",\"error_code\":5,\"values\":{}}]"),
               "ok+5 must reject");
    expectOk(QStringLiteral(
                 "[{\"sensor_id\":\"s1\",\"sensor_type\":\"FOOBAR\",\"status\":"
                 "\"ok\",\"values\":{}}]"),
             "unknown sensor_type passthrough");
    expectFail(QStringLiteral(
                   "[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\",\"status\":"
                   "\"Ok\",\"values\":{}}]"),
               "status case must reject");
    // sensors 9 元素 → 拒（v1.2 数组上限）
    QString nine = "[";
    for (int i = 0; i < 9; ++i) {
        if (i)
            nine += ",";
        nine += QStringLiteral("{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\","
                               "\"status\":\"ok\",\"values\":{}}");
    }
    nine += "]";
    expectFail(nine, "sensors>8 must reject");
    // values 值类型非 number → 拒
    expectFail(QStringLiteral(
                   "[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\",\"status\":"
                   "\"ok\",\"values\":{\"temperature_c\":\"hot\"}}]"),
               "string value must reject");
}

void TestProtocolValidation::status_firmware_and_rssi_keys_required()
{
    const QString topic = QStringLiteral("iot/v1/devices/stm32_001/status");
    auto mk = [](const char* data) {
        return QStringLiteral(
                   "{\"schema_version\":\"1.0\",\"message_id\":\"m1\",\"device_id\":"
                   "\"stm32_001\",\"timestamp_utc_ms\":null,\"gateway_uptime_ms\":1,"
                   "\"type\":\"status\",\"data\":%1}")
            .arg(QString::fromLatin1(data))
            .toUtf8();
    };
    QVERIFY(validator.validate(topic,
                               mk("{\"state\":\"online\",\"firmware_version\":"
                                  "\"1.0.0\",\"wifi_rssi_dbm\":-58,"
                                  "\"broker_connected\":true}"))
                .ok);
    // 遗嘱形态：null 字段
    QVERIFY(validator.validate(topic,
                               mk("{\"state\":\"offline\",\"firmware_version\":null,"
                                  "\"wifi_rssi_dbm\":null,\"broker_connected\":false}"))
                .ok);
    // 键缺失 → 拒（OD-7 / TV-MQTT-033 计划预期）
    QVERIFY(!validator.validate(topic,
                                mk("{\"state\":\"offline\",\"wifi_rssi_dbm\":null,"
                                   "\"broker_connected\":false}"))
                 .ok);
    QVERIFY(!validator.validate(topic,
                                mk("{\"state\":\"offline\",\"firmware_version\":null,"
                                   "\"broker_connected\":false}"))
                 .ok);
    // RSSI 越界（500）→ 拒
    QVERIFY(!validator.validate(topic,
                                mk("{\"state\":\"online\",\"firmware_version\":"
                                   "\"1.0.0\",\"wifi_rssi_dbm\":500,"
                                   "\"broker_connected\":true}"))
                 .ok);
    // state 大小写违规 → 拒
    QVERIFY(!validator.validate(topic,
                                mk("{\"state\":\"Online\",\"firmware_version\":"
                                   "\"1.0.0\",\"wifi_rssi_dbm\":-58,"
                                   "\"broker_connected\":true}"))
                 .ok);
}

void TestProtocolValidation::event_severity_must_equal_registry()
{
    const QString topic = QStringLiteral("iot/v1/devices/stm32_001/event");
    auto mk = [](const char* data, const char* mid = "m1") {
        return QStringLiteral(
                   "{\"schema_version\":\"1.0\",\"message_id\":\"%2\",\"device_id\":"
                   "\"stm32_001\",\"timestamp_utc_ms\":1795750000000,"
                   "\"gateway_uptime_ms\":1,\"type\":\"event\",\"data\":%1}")
            .arg(QString::fromLatin1(data), QString::fromLatin1(mid))
            .toUtf8();
    };
    QVERIFY(validator.validate(topic,
                               mk("{\"event_type\":\"mqtt_disconnected\","
                                  "\"severity\":\"error\",\"message\":\"lost\"}"))
                .ok);
    // severity ≠ 注册表值 → 拒（OD-8）
    QVERIFY(!validator.validate(topic,
                                mk("{\"event_type\":\"mqtt_disconnected\","
                                   "\"severity\":\"info\",\"message\":\"lost\"}"))
                 .ok);
    // 未注册 event_type → 拒
    QVERIFY(!validator.validate(topic,
                                mk("{\"event_type\":\"made_up\",\"severity\":"
                                   "\"error\",\"message\":\"x\"}"))
                 .ok);
    // v1.2 注册表新增项 uart_error_rate_recovered + info
    QVERIFY(validator.validate(topic,
                               mk("{\"event_type\":\"uart_error_rate_recovered\","
                                  "\"severity\":\"info\",\"message\":\"ok\"}"))
                .ok);
    // message 超长 → 拒
    const QString longMsg(257, 'a');
    QVERIFY(!validator
                 .validate(topic,
                           mk(QStringLiteral(
                                  "{\"event_type\":\"mqtt_disconnected\","
                                  "\"severity\":\"error\",\"message\":\"%1\"}")
                                  .arg(longMsg)
                                  .toUtf8()
                                  .constData(),
                              "m2"))
                 .ok);
}

void TestProtocolValidation::uint32_width_enforced()
{
    const QString topic = QStringLiteral("iot/v1/devices/stm32_001/telemetry");
    auto mk = [](const char* seq, const char* gwUp) {
        return QStringLiteral(
                   "{\"schema_version\":\"1.0\",\"message_id\":\"m1\",\"device_id\":"
                   "\"stm32_001\",\"timestamp_utc_ms\":null,\"gateway_uptime_ms\":%1,"
                   "\"type\":\"telemetry\",\"data\":{\"sequence\":%2,"
                   "\"mcu_uptime_ms\":2,\"sensors\":[]}}")
            .arg(QString::fromLatin1(gwUp), QString::fromLatin1(seq))
            .toUtf8();
    };
    QVERIFY(validator.validate(topic, mk("4294967295", "4294967295")).ok);
    QVERIFY(!validator.validate(topic, mk("4294967296", "1")).ok); // 2^32 → 拒
    QVERIFY(!validator.validate(topic, mk("1", "4294967296")).ok);
    QVERIFY(!validator.validate(topic, mk("1.0", "1")).ok); // 浮点字面量
    QVERIFY(!validator.validate(topic, mk("\"1\"", "1")).ok); // 字符串
    // 缺 mcu_uptime_ms → 拒
    QVERIFY(!validator
                 .validate(topic,
                           QByteArrayLiteral("{\"schema_version\":\"1.0\","
                                             "\"message_id\":\"m1\",\"device_id\":"
                                             "\"stm32_001\",\"timestamp_utc_ms\":null,"
                                             "\"gateway_uptime_ms\":1,\"type\":"
                                             "\"telemetry\",\"data\":{\"sequence\":1,"
                                             "\"sensors\":[]}}"))
                 .ok);
    // 缺 gateway_uptime_ms → 拒（TV-MQTT-010）
    QVERIFY(!validator
                 .validate(topic,
                           QByteArrayLiteral("{\"schema_version\":\"1.0\","
                                             "\"message_id\":\"m1\",\"device_id\":"
                                             "\"stm32_001\",\"timestamp_utc_ms\":null,"
                                             "\"type\":\"telemetry\",\"data\":{"
                                             "\"sequence\":1,\"mcu_uptime_ms\":2,"
                                             "\"sensors\":[]}}"))
                 .ok);
}

// TV-MQTT 可映射子集重放（1.0.0 向量；期望按 v1.2 裁决调整处已注明）
void TestProtocolValidation::replay_tv_mqtt()
{
    struct Case {
        const char* id;
        bool expectValid;
        const char* note;
    };
    const Case cases[] = {
        { "TV-MQTT-001", true, "telemetry 全量（timestamp null）" },
        { "TV-MQTT-002", false, "type↔Topic 不一致" },
        { "TV-MQTT-003", false, "device_id↔Topic 不一致" },
        { "TV-MQTT-004", false, "缺 schema_version（schema_mismatch）" },
        { "TV-MQTT-005", false, "主版本不同 2.0" },
        { "TV-MQTT-006", true, "次版本更高 1.1 → 接受" },
        { "TV-MQTT-007", false, "message_id 65 字符" },
        { "TV-MQTT-008", false, "message_id 空串/非 ASCII" },
        { "TV-MQTT-009", false, "timestamp 字符串类型" },
        { "TV-MQTT-010", false, "gateway_uptime_ms 缺失" },
        { "TV-MQTT-011", false, "data 缺失/非对象" },
        { "TV-MQTT-012", true, "envelope 未知键忽略" },
        { "TV-MQTT-013", true, "status online" },
        { "TV-MQTT-014", true, "LWT offline（null 字段）" },
        { "TV-MQTT-015", false, "state 大小写违规" },
        { "TV-MQTT-016", true, "event 合法 + severity 一致" },
        { "TV-MQTT-019", false, "event_type 未注册" },
        { "TV-MQTT-022", false, "非法 Topic 根" },
        // v1.2 必填矩阵（§6 TV-MQTT-028 计划预期）：response/command 缺时间字段
        // → 拒。1.0.0 向量的 response/command envelope 未携带时间字段，期望翻转。
        { "TV-MQTT-023", false, "response timeout/1006：v1.2 缺时间字段 → 拒（翻转）" },
        { "TV-MQTT-024", false, "command 合法：v1.2 缺 timestamp_utc_ms → 拒（翻转）" },
        { "TV-MQTT-025", false, "get_device_info data：v1.2 缺时间字段 → 拒（翻转）" },
    };
    int replayed = 0;
    for (const Case& c : cases) {
        bool found = false;
        const QJsonObject vec = loadVector(QStringLiteral("TV-MQTT/tv-mqtt.json"),
                                           QLatin1String(c.id), &found);
        QVERIFY2(found, c.id);
        const QByteArray bytes = StrictWriter::obj(msgOf(vec));
        const ValidateResult r = validator.validate(topicOf(vec), bytes);
        QVERIFY2(r.ok == c.expectValid,
                 QStringLiteral("%1 (%2): got ok=%3 step=%4 %5")
                     .arg(c.id, c.note)
                     .arg(r.ok)
                     .arg(r.failure.step)
                     .arg(r.failure.detail)
                     .toUtf8()
                     .constData());
        // schema_mismatch 义务：第 3 步失败必须带 schemaMismatch 标记
        if (!c.expectValid && r.failure.step == 3)
            QVERIFY2(r.failure.schemaMismatch, c.id);
        replayed++;
    }
    QVERIFY(replayed >= 20);

    // TV-MQTT-021（幂等 device 作用域）
    bool found = false;
    const QJsonObject dup = loadVector(QStringLiteral("TV-MQTT/tv-mqtt.json"),
                                       QStringLiteral("TV-MQTT-021"), &found);
    QVERIFY(found);
    const QJsonArray deliveries = dup.value(QStringLiteral("input")).toObject()
                                      .value(QStringLiteral("deliveries")).toArray();
    const QJsonArray expectFirst = dup.value(QStringLiteral("expected"))
                                       .toObject()
                                       .value(QStringLiteral("first_time"))
                                       .toArray();
    MessageIdDedup dedup;
    for (int i = 0; i < deliveries.size(); ++i) {
        const QJsonObject d = deliveries.at(i).toObject();
        const bool got = dedup.firstTime(
            d.value(QStringLiteral("device_id")).toString(),
            d.value(QStringLiteral("message_id")).toString());
        QCOMPARE(got, expectFirst.at(i).toBool());
    }
    QCOMPARE(dedup.duplicates(), quint64(2));
}

// OD-3：查询响应 data 按 §7.3 结构校验（命令关联层入口）
void TestProtocolValidation::query_response_data_structure()
{
    QString err;
    // 空对象必拒（缺必填键）
    QVERIFY(!validateResponseDataForCommand(QStringLiteral("get_device_info"),
                                            json::Value::makeObject(), &err));
    // 非查询命令不得携带 data
    QVERIFY(!validateResponseDataForCommand(QStringLiteral("set_sampling_interval"),
                                            json::Value::makeObject(), &err));
    // 未知命令
    QVERIFY(!validateResponseDataForCommand(QStringLiteral("reboot"),
                                            json::Value::makeObject(), &err));

    // get_device_info 合法（§7.3）
    auto good = json::parse(QByteArrayLiteral(
        "{\"device_model\":\"STM32F103C8T6\",\"firmware_version\":\"1.0.0\","
        "\"protocol_version\":\"1.0\",\"capabilities\":{"
        "\"sampling_interval_min_ms\":2000,\"sampling_interval_max_ms\":3600000,"
        "\"sampling_interval_default_ms\":5000},"
        "\"sensors\":[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\"}]}"));
    QVERIFY(good.ok);
    QVERIFY(validateResponseDataForCommand(QStringLiteral("get_device_info"),
                                           good.value, &err));
    // 变体：缺 capabilities → 拒
    auto bad1 = json::parse(QByteArrayLiteral(
        "{\"device_model\":\"M\",\"firmware_version\":\"1.0.0\","
        "\"protocol_version\":\"1.0\",\"sensors\":[]}"));
    QVERIFY(bad1.ok);
    QVERIFY(!validateResponseDataForCommand(QStringLiteral("get_device_info"),
                                            bad1.value, &err));
    // 变体：capabilities min>max → 拒
    auto bad2 = json::parse(QByteArrayLiteral(
        "{\"device_model\":\"M\",\"firmware_version\":\"1.0.0\","
        "\"protocol_version\":\"1.0\",\"capabilities\":{"
        "\"sampling_interval_min_ms\":5000,\"sampling_interval_max_ms\":2000,"
        "\"sampling_interval_default_ms\":5000},"
        "\"sensors\":[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\"}]}"));
    QVERIFY(bad2.ok);
    QVERIFY(!validateResponseDataForCommand(QStringLiteral("get_device_info"),
                                            bad2.value, &err));
    // 变体：整数字面量违规（2000.0）→ 拒（StrictJson 保留 Int/Double 区分）
    auto bad3 = json::parse(QByteArrayLiteral(
        "{\"device_model\":\"M\",\"firmware_version\":\"1.0.0\","
        "\"protocol_version\":\"1.0\",\"capabilities\":{"
        "\"sampling_interval_min_ms\":2000.0,\"sampling_interval_max_ms\":3600000,"
        "\"sampling_interval_default_ms\":5000},"
        "\"sensors\":[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\"}]}"));
    QVERIFY(bad3.ok);
    QVERIFY(!validateResponseDataForCommand(QStringLiteral("get_device_info"),
                                            bad3.value, &err));

    // get_sensor_status 合法（uptime 更名 mcu_uptime_ms）
    auto st = json::parse(QByteArrayLiteral(
        "{\"mcu_uptime_ms\":1234567,\"sensors\":["
        "{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
        "\"error_code\":0},"
        "{\"sensor_id\":\"sensor_002\",\"sensor_type\":\"BH1750\",\"status\":\"error\","
        "\"error_code\":2001,\"error_message\":\"i2c nack\"}]}"));
    QVERIFY(st.ok);
    QVERIFY(validateResponseDataForCommand(QStringLiteral("get_sensor_status"),
                                           st.value, &err));
    // unavailable + 非 2003 → 拒
    auto stBad = json::parse(QByteArrayLiteral(
        "{\"mcu_uptime_ms\":1,\"sensors\":["
        "{\"sensor_id\":\"s\",\"sensor_type\":\"BH1750\",\"status\":\"unavailable\","
        "\"error_code\":9999}]}"));
    QVERIFY(stBad.ok);
    QVERIFY(!validateResponseDataForCommand(QStringLiteral("get_sensor_status"),
                                            stBad.value, &err));
    // error + error_code=0 → 拒
    auto stBad2 = json::parse(QByteArrayLiteral(
        "{\"mcu_uptime_ms\":1,\"sensors\":["
        "{\"sensor_id\":\"s\",\"sensor_type\":\"BH1750\",\"status\":\"error\","
        "\"error_code\":0}]}"));
    QVERIFY(stBad2.ok);
    QVERIFY(!validateResponseDataForCommand(QStringLiteral("get_sensor_status"),
                                            stBad2.value, &err));
}

void TestProtocolValidation::dedup_device_scoped()
{
    MessageIdDedup d;
    QVERIFY(d.firstTime("dev1", "m1"));
    QVERIFY(!d.firstTime("dev1", "m1"));
    QVERIFY(d.firstTime("dev2", "m1")); // 不同 device 同 id 不算重复
    QCOMPARE(d.duplicates(), quint64(1));
    // LRU 有界
    for (int i = 0; i < 10000; ++i)
        d.firstTime(QStringLiteral("d"), QStringLiteral("m%1").arg(i));
    QVERIFY(d.size() <= 8192);
}

void TestProtocolValidation::rate_limiter_window_boundary()
{
    RateLimiter limiter(60000);
    QVERIFY(limiter.allow("k", 0));
    QVERIFY(!limiter.allow("k", 59999));
    QVERIFY(limiter.allow("k", 60000)); // ≥60000 放行（v1.2 冻结边界）
    QVERIFY(limiter.allow("other", 0)); // 不同 key 独立
}

void TestProtocolValidation::sequence_wrap_and_gaps()
{
    SequenceTracker tr;
    auto s1 = tr.sample("d", 4294967290u);
    QVERIFY(s1.firstSeen);
    auto s2 = tr.sample("d", 4294967293u); // gap = 2（...91, ...92 丢失）
    QCOMPARE(s2.gap, quint32(2));
    // 回绕：...293 → 100。缺失 = {294, 295} ∪ {0..99} = 102 个
    auto s3 = tr.sample("d", 100u);
    QCOMPARE(s3.gap, quint32(102));
    QCOMPARE(tr.totalGaps(), quint64(104));
    auto s4 = tr.sample("d", 100u); // 重复序列
    QVERIFY(s4.duplicate);
    QVERIFY(!s4.firstSeen);
}

void TestProtocolValidation::command_envelope_build_and_mirror()
{
    CommandRequest req;
    req.deviceId = "stm32_001";
    req.commandId = "cmd-001"; // 构建器要求合法 ID（worker 侧空则先生成）
    req.command = "set_sampling_interval";
    QVariantMap p;
    p.insert(QStringLiteral("interval_ms"), 5000);
    req.parameters = p;

    auto env = buildCommandEnvelope(req, 1795750000000LL,
                                    QStringLiteral("command-message-uuid-1"));
    QVERIFY(env.isOk());
    QCOMPARE(env.value().topic, QLatin1String("iot/v1/devices/stm32_001/command"));
    // 发布 envelope 与接收校验互为镜像
    ValidateResult back = validator.validate(env.value().topic, env.value().json);
    QVERIFY2(back.ok, qPrintable(back.failure.detail));
    QCOMPARE(back.message.type, MsgType::Command);
    QCOMPARE(back.message.messageId, QLatin1String("command-message-uuid-1"));

    // 非法参数：越界 1999 → 1003；类型错 "5000" → 1002；未知命令 → 1001；
    // 无参命令携带参数 → 1002；device_id 非法 → 1002
    QVariantMap low;
    low.insert(QStringLiteral("interval_ms"), 1999);
    req.parameters = low;
    QCOMPARE(buildCommandEnvelope(req, 0, QStringLiteral("m")).error().code(), 1003);
    QVariantMap strP;
    strP.insert(QStringLiteral("interval_ms"), QStringLiteral("5000"));
    req.parameters = strP;
    QCOMPARE(buildCommandEnvelope(req, 0, QStringLiteral("m")).error().code(), 1002);
    req.command = "reboot";
    QCOMPARE(buildCommandEnvelope(req, 0, QStringLiteral("m")).error().code(), 1001);
    req.command = "get_device_info";
    req.parameters = QVariantMap{ { QStringLiteral("interval_ms"), 5000 } };
    QCOMPARE(buildCommandEnvelope(req, 0, QStringLiteral("m")).error().code(), 1002);
    req.parameters.clear();
    QVERIFY(buildCommandEnvelope(req, 0, QStringLiteral("m")).isOk());
    req.deviceId = "STM32";
    QCOMPARE(buildCommandEnvelope(req, 0, QStringLiteral("m")).error().code(), 1002);

    // 生成的 envelope：command 不携带 gateway_uptime_ms/data；timestamp 非空
    req.deviceId = "stm32_001";
    req.commandId = "cmd-002";
    req.command = "get_sensor_status";
    auto env2 = buildCommandEnvelope(req, 1795750000123LL, QStringLiteral("mm"));
    QVERIFY(env2.isOk());
    QVERIFY(!QString::fromUtf8(env2.value().json)
                 .contains(QLatin1String("gateway_uptime_ms")));
    QVERIFY(QString::fromUtf8(env2.value().json)
                .contains(QLatin1String("1795750000123")));
}

void TestProtocolValidation::topic_manager_parse_and_filters()
{
    ParsedTopic p;
    QVERIFY(TopicManager::parse(QStringLiteral("iot/v1/devices/stm32_001/telemetry"), &p));
    QCOMPARE(p.deviceId, QLatin1String("stm32_001"));
    QCOMPARE(p.leaf, QLatin1String("telemetry"));
    QVERIFY(!TopicManager::parse(QStringLiteral("other/root/x/y"), nullptr));
    QVERIFY(!TopicManager::parse(QStringLiteral("iot/v1/devices//telemetry"), nullptr));
    QVERIFY(!TopicManager::parse(QStringLiteral("iot/v1/devices/stm32_001/other"), nullptr));
    QVERIFY(TopicManager::deviceTopic(QStringLiteral("stm32_001"),
                                      QStringLiteral("command"))
                == QLatin1String("iot/v1/devices/stm32_001/command"));
    QVERIFY(TopicManager::deviceTopic(QStringLiteral("BAD"), QStringLiteral("command")).isEmpty());
    QCOMPARE(TopicManager::subscriptionFilters().size(), 4);
}

QTEST_MAIN(TestProtocolValidation)
#include "tst_protocol_validation.moc"
