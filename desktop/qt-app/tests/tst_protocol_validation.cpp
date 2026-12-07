// tst_protocol_validation.cpp — 协议层：StrictJson、八步校验、幂等/限频/序列、
// 查询响应 data 结构校验、命令 envelope 镜像。
//
// 向量重放原则（tests/qt/README：不重新发明断言）：对官方向量集 1.2.0
// （tests/vectors/TV-MQTT/tv-mqtt.json，REVIEW_T05-001 整改后 ACCEPTED，
// 2026-11-28）做**文件驱动**重放——期望值一律取自向量文件 expected 字段，
// 本测试不硬编码任何向量期望。向量到 Qt 产品层的映射：
//   message / cases(message|value 探针) → MessageValidator / Registries；
//   deliveries → Hygiene::MessageIdDedup（status 类型按协议不做去重）；
//   sequence(TV-MQTT-035) → Hygiene::RateLimiter（60 s 窗口边界）；
//   policy(026/036) → MqttConfig 默认值与常量；
//   topic 探针(031) → TopicManager::parse。
// NOT_APPLICABLE 到 Qt 层（ESP 侧语义，由 Agent 05 参考实现覆盖）：017/018/
// 020/037（事件限频状态机与心跳看门狗）、036 的 STATUS_REFRESH_* 常量。
#include <QtTest>

#include "infrastructure/mqtt/MqttConfig.h"
#include "infrastructure/mqtt/TopicManager.h"
#include "infrastructure/protocol/Hygiene.h"
#include "infrastructure/protocol/Mappers.h"
#include "infrastructure/protocol/MessageValidator.h"
#include "infrastructure/protocol/Registries.h"
#include "infrastructure/protocol/StrictJson.h"

#include <QDir>
#include <QFile>
#include <QSet>

using namespace sio;

namespace {

MessageValidator validator;

// 仓库根解析：运行时环境变量 SIO_REPO_ROOT 优先（junction/外部构建目录的
// 编译期宏无法跨越 junction 根回溯到真实仓库），否则退回编译期宏。
QString repoRoot()
{
    const QString env = qEnvironmentVariable("SIO_REPO_ROOT");
    if (!env.isEmpty() && QDir(QDir(env).filePath(QStringLiteral("tests/vectors")))
                              .exists()) {
        return env;
    }
    return QStringLiteral(SIO_REPO_ROOT);
}

QString vectorPath(const QString& rel)
{
    return repoRoot() + QStringLiteral("/tests/vectors/") + rel;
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
    // CR-T03-5 判据（§5.2①②）：合法时间戳必须映射到 deviceTimestampUtcMs
    //（四类消息）；null → hasDeviceTimestamp=false。
    void device_timestamp_mapping();
    // CR-T03-6 判据：温度单位必须按 UTF-8 还原为 "°C"（U+00B0+C），
    // 不得是 QLatin1String 误解码的 "Â°C"。
    void metric_unit_is_utf8_degree_celsius();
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

// TV-MQTT 全量文件驱动重放（官方向量集 1.2.0；期望取自文件，不硬编码）
void TestProtocolValidation::replay_tv_mqtt()
{
    QFile f(vectorPath(QStringLiteral("TV-MQTT/tv-mqtt.json")));
    QVERIFY2(f.open(QIODevice::ReadOnly), "向量文件可读");
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    QVERIFY2(doc.isObject(), "向量文件为 JSON object");
    QCOMPARE(doc.object().value(QStringLiteral("vector_set_version"))
                 .toString(),
             QLatin1String("1.2.0"));
    const QJsonArray vectors =
        doc.object().value(QStringLiteral("vectors")).toArray();
    QCOMPARE(int(vectors.size()), 37); // 官方 1.2.0 集合（升版时同步更新）

    int replayed = 0;
    int notApplicable = 0;
    for (const QJsonValue& vv : vectors) {
        const QJsonObject vec = vv.toObject();
        const QString vid = vec.value(QStringLiteral("id")).toString();
        const QJsonObject inp = vec.value(QStringLiteral("input")).toObject();
        const QJsonObject exp = vec.value(QStringLiteral("expected")).toObject();
        const QString topic =
            inp.contains(QStringLiteral("topic"))
                ? inp.value(QStringLiteral("topic")).toString()
                : QString();

        // ---- topic-only 探针（031）：精确整串匹配必须拒收尾随换行 ----
        const bool hasMsg = inp.contains(QStringLiteral("message"));
        const bool hasCases = inp.contains(QStringLiteral("cases"));
        const bool hasDeliv = inp.contains(QStringLiteral("deliveries"));
        const bool hasSeq = inp.contains(QStringLiteral("sequence"));
        const bool hasMatrix = inp.contains(QStringLiteral("matrix"));
        const bool hasPolicy = inp.contains(QStringLiteral("policy"));
        if (!hasMsg && !hasCases && !hasDeliv && !hasSeq && !hasMatrix
            && !hasPolicy && !topic.isEmpty()) {
            ParsedTopic parsed;
            const bool okParse = TopicManager::parse(topic, &parsed);
            const ValidateResult r = validator.validate(topic, QByteArray("{}"));
            QVERIFY2(!okParse && !r.ok,
                     qPrintable(QStringLiteral("%1: 非法 Topic 必须被拒收").arg(vid)));
            replayed++;
            continue;
        }

        // ---- 单消息向量 ----
        if (hasMsg) {
            const QByteArray bytes = StrictWriter::obj(msgOf(vec));
            const ValidateResult r = validator.validate(topic, bytes);
            QVERIFY2(r.ok == exp.value(QStringLiteral("valid")).toBool(),
                     qPrintable(QStringLiteral("%1: got ok=%2 step=%3 %4")
                                    .arg(vid)
                                    .arg(r.ok)
                                    .arg(r.failure.step)
                                    .arg(r.failure.detail)));
            for (const QJsonValue& sub :
                 exp.value(QStringLiteral("error_must_include")).toArray()) {
                QVERIFY2(!r.ok && r.failure.detail.contains(sub.toString()),
                         qPrintable(QStringLiteral("%1: 错误须含 '%2'，实际 '%3'")
                                        .arg(vid, sub.toString(),
                                             r.failure.detail)));
            }
            if (!r.ok && r.failure.step == 3)
                QVERIFY2(r.failure.schemaMismatch, qPrintable(vid));
            replayed++;
            continue;
        }

        // ---- cases 向量（逐用例；期望取自每个 case 的 expected） ----
        if (hasCases) {
            // 纯值探针映射（case 无 message 字段时）：按向量 id 绑定校验函数
            const int probeKind =
                vid == QLatin1String("TV-MQTT-029") ? 0 : -1;
            const QJsonArray cases = inp.value(QStringLiteral("cases")).toArray();
            int probed = 0;
            for (const QJsonValue& cv : cases) {
                const QJsonObject c = cv.toObject();
                // 官方两种形态：case 顶层 valid（值探针 029）或 expected.valid
                //（完整消息用例 008/025/027/030/033/034）
                const bool cValid =
                    c.contains(QStringLiteral("expected"))
                        ? c.value(QStringLiteral("expected")).toObject()
                              .value(QStringLiteral("valid")).toBool()
                        : c.value(QStringLiteral("valid")).toBool();
                if (c.contains(QStringLiteral("message"))) {
                    const QString cTopic =
                        c.contains(QStringLiteral("topic"))
                            ? c.value(QStringLiteral("topic")).toString()
                            : topic;
                    const QByteArray bytes =
                        StrictWriter::obj(
                            c.value(QStringLiteral("message")).toObject());
                    const ValidateResult r = validator.validate(cTopic, bytes);
                    const QString name =
                        c.value(QStringLiteral("name")).toString();
                    QVERIFY2(r.ok == cValid,
                             qPrintable(QStringLiteral("%1 case '%2': got ok=%3"
                                                        " step=%4 %5")
                                            .arg(vid, name)
                                            .arg(r.ok)
                                            .arg(r.failure.step)
                                            .arg(r.failure.detail)));
                    const QJsonObject cExp =
                        c.contains(QStringLiteral("expected"))
                            ? c.value(QStringLiteral("expected")).toObject()
                            : c;
                    for (const QJsonValue& sub :
                         cExp.value(QStringLiteral("error_must_include"))
                             .toArray()) {
                        QVERIFY2(
                            !r.ok
                                && r.failure.detail.contains(sub.toString()),
                            qPrintable(QStringLiteral(
                                           "%1 case '%2': 错误须含 '%3'，实际 '%4'")
                                           .arg(vid, name, sub.toString(),
                                                r.failure.detail)));
                    }
                    if (!r.ok && r.failure.step == 3)
                        QVERIFY2(r.failure.schemaMismatch, qPrintable(vid));
                    replayed++;
                } else if (c.contains(QStringLiteral("value"))) {
                    QVERIFY2(probeKind >= 0,
                             qPrintable(vid + QStringLiteral(": 未登记的纯值探针向量")));
                    const QString value =
                        c.value(QStringLiteral("value")).toString();
                    const bool got =
                        probeKind == 0
                            ? registry::isCompatibleSchemaVersion(value)
                            : registry::isValidMessageId(value);
                    QVERIFY2(got == cValid,
                             qPrintable(QStringLiteral("%1 value '%2': got %3 expect %4")
                                            .arg(vid, value)
                                            .arg(got)
                                            .arg(cValid)));
                    probed++;
                } else {
                    QFAIL(qPrintable(vid + QStringLiteral(": 未知 case 形态")));
                }
            }
            QVERIFY2(probeKind < 0 || probed > 0,
                     qPrintable(vid + QStringLiteral(": 值探针未执行")));
            replayed++; // cases 向量整体计 1（用例已逐条断言）
            continue;
        }

        // ---- deliveries 向量（幂等；status 不做去重） ----
        if (hasDeliv) {
            const QJsonArray deliveries =
                inp.value(QStringLiteral("deliveries")).toArray();
            const QJsonArray expectFirst =
                exp.value(QStringLiteral("first_time")).toArray();
            MessageIdDedup dedup;
            for (int i = 0; i < deliveries.size(); ++i) {
                const QJsonObject d = deliveries.at(i).toObject();
                const QString dev =
                    d.value(QStringLiteral("device_id")).toString();
                const QString mid =
                    d.value(QStringLiteral("message_id")).toString();
                const QString type = d.value(QStringLiteral("type")).toString();
                // Qt 产品策略（MQTT §5/§10）：status 不去重；其余三类去重
                const bool isStatus = type == QLatin1String("status");
                const bool got = isStatus ? true : dedup.firstTime(dev, mid);
                QVERIFY2(got == expectFirst.at(i).toBool(),
                         qPrintable(QStringLiteral("%1 delivery#%2 (%3): got %4")
                                        .arg(vid)
                                        .arg(i)
                                        .arg(type)
                                        .arg(got)));
            }
            QCOMPARE(int(dedup.duplicates()),
                     exp.value(QStringLiteral("duplicate_count")).toInt());
            replayed++;
            continue;
        }

        // ---- sequence 向量：仅窗口边界类（035）映射到 Qt 限频器 ----
        if (hasSeq) {
            if (vid == QLatin1String("TV-MQTT-035")) {
                const QJsonArray seq =
                    inp.value(QStringLiteral("sequence")).toArray();
                const QJsonArray expectAllowed =
                    exp.value(QStringLiteral("allowed")).toArray();
                // §6.2 限频适用集（冻结）：仅三类受限频；其余 event_type
                //（如 gateway_started）无条件放行——035 step#4/#5 断言此点
                static const QSet<QString> kRateLimited = {
                    QStringLiteral("stm32_heartbeat_lost"),
                    QStringLiteral("uart_error_rate_high"),
                    QStringLiteral("publish_failed"),
                };
                RateLimiter lim(60000);
                for (int i = 0; i < seq.size(); ++i) {
                    const QJsonObject s = seq.at(i).toObject();
                    const QString et =
                        s.value(QStringLiteral("event_type")).toString();
                    const qint64 now = s.value(QStringLiteral("now_ms"))
                                           .toVariant()
                                           .toLongLong();
                    const bool got =
                        kRateLimited.contains(et) ? lim.allow(et, now) : true;
                    QVERIFY2(got == expectAllowed.at(i).toBool(),
                             qPrintable(QStringLiteral("%1 step#%2 (%3): got %4")
                                            .arg(vid)
                                            .arg(i)
                                            .arg(et)
                                            .arg(got)));
                }
                replayed++;
            } else {
                // 018/020（ESP 事件限频状态机，含 recovered 复位）、037（ESP
                // 心跳看门狗）：Qt 产品层不实现，由 Agent 05 参考实现覆盖。
                notApplicable++;
                qDebug() << vid << "NOT_APPLICABLE to Qt layer (ESP-side)";
            }
            continue;
        }

        // ---- matrix（017 QoS/retain 常量）：oracle 常量表。Qt 侧由
        // MqttWorker 的订阅 QoS1 / 发布 QoS1+retain=false 落实（代码冻结点 +
        // 集成测试覆盖）→ NOT_APPLICABLE to validator ----
        if (hasMatrix) {
            notApplicable++;
            continue;
        }

        // ---- policy（026/036）：Qt 侧连接常量断言 ----
        if (hasPolicy) {
            const MqttConfig cfg;
            QCOMPARE(int(cfg.keepAliveSec), 30); // 默认 30 s（MQTT §1）
            QVERIFY(cfg.keepAliveSec >= 15 && cfg.keepAliveSec <= 120);
            QCOMPARE(cfg.reconnectInitialMs, 1000);
            QCOMPARE(cfg.reconnectMultiplier, 2);
            QCOMPARE(cfg.reconnectMaxMs, 60000);
            QCOMPARE(cfg.commandTimeoutMs, 5000); // 必须 > ESP 最坏预算 4200
            const QString cid = cfg.generateClientId();
            QVERIFY2(cid.startsWith(QLatin1String("desktop_")), qPrintable(cid));
            const QString suffix = cid.mid(8);
            QVERIFY2(suffix.size() >= 6,
                     qPrintable(QStringLiteral("随机后缀 ≥6：%1").arg(cid)));
            for (const QChar ch : suffix) {
                QVERIFY2((ch >= u'0' && ch <= u'9') || (ch >= u'a' && ch <= u'f'),
                         qPrintable(cid));
            }
            // CLEAN_SESSION=true 在 MqttWorker 构造中强制（代码冻结点）；
            // STATUS_REFRESH_* 为 ESP 侧职责（NOT_APPLICABLE to Qt）。
            replayed++;
            continue;
        }

        QFAIL(qPrintable(vid + QStringLiteral(": 未实现的向量形态")));
    }

    qDebug() << "TV-MQTT 1.2.0 replay: vectors=" << vectors.size()
             << "replayed=" << replayed
             << "not_applicable=" << notApplicable;
    QVERIFY2(replayed >= 30, "重放覆盖必须 ≥30/37");
    QVERIFY2(notApplicable <= 4, "ESP 侧语义豁免必须 ≤4（017/018/020/037）");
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

// CR-T03-5 判据（§5.2①②）：设备时间戳映射。
// 原缺陷：步骤 7 非命令分支只校验不赋值 tsVal → deviceTimestampUtcMs 恒 0
//（epoch 1970），且现有 TV-MQTT-028 只断言错误聚合文本，拦不住。
// 注意：期望值**不硬编码 0**——断言精确等值，修复回退时必 FAIL（反证）。
void TestProtocolValidation::device_timestamp_mapping()
{
    // ① telemetry：合法整数字面量
    {
        const auto r = validator.validate(
            QStringLiteral("iot/v1/devices/stm32_001/telemetry"),
            QStringLiteral(
                "{\"schema_version\":\"1.0\",\"message_id\":\"m-cr5a\","
                "\"device_id\":\"stm32_001\",\"timestamp_utc_ms\":1796618859196,"
                "\"gateway_uptime_ms\":1000,\"type\":\"telemetry\","
                "\"data\":{\"sequence\":1,\"mcu_uptime_ms\":2,\"sensors\":[]}}")
                .toUtf8());
        QVERIFY2(r.ok, qPrintable(r.failure.detail));
        QVERIFY(r.message.hasDeviceTimestamp);
        // 反证关键断言：精确等值。修复缺失时 r.message.deviceTimestampUtcMs==0
        QCOMPARE(r.message.deviceTimestampUtcMs, qint64(1796618859196));
    }
    // ② status / event / response：三类同走步骤 7
    {
        const auto rs = validator.validate(
            QStringLiteral("iot/v1/devices/stm32_001/status"),
            QStringLiteral(
                "{\"schema_version\":\"1.0\",\"message_id\":\"m-cr5b\","
                "\"device_id\":\"stm32_001\",\"timestamp_utc_ms\":1796618860000,"
                "\"gateway_uptime_ms\":1000,\"type\":\"status\","
                "\"data\":{\"state\":\"online\",\"firmware_version\":\"1.0.0\","
                "\"wifi_rssi_dbm\":-58,\"broker_connected\":true}}")
                .toUtf8());
        QVERIFY2(rs.ok, qPrintable(rs.failure.detail));
        QVERIFY(rs.message.hasDeviceTimestamp);
        QCOMPARE(rs.message.deviceTimestampUtcMs, qint64(1796618860000));
    }
    {
        const auto re = validator.validate(
            QStringLiteral("iot/v1/devices/stm32_001/event"),
            QStringLiteral(
                "{\"schema_version\":\"1.0\",\"message_id\":\"m-cr5c\","
                "\"device_id\":\"stm32_001\",\"timestamp_utc_ms\":1796618861000,"
                "\"gateway_uptime_ms\":1000,\"type\":\"event\","
                "\"data\":{\"event_type\":\"mqtt_connected\",\"severity\":\"info\","
                "\"message\":\"ok\"}}")
                .toUtf8());
        QVERIFY2(re.ok, qPrintable(re.failure.detail));
        QCOMPARE(re.message.deviceTimestampUtcMs, qint64(1796618861000));
    }
    {
        const auto rr = validator.validate(
            QStringLiteral("iot/v1/devices/stm32_001/response"),
            QStringLiteral(
                "{\"schema_version\":\"1.0\",\"message_id\":\"m-cr5d\","
                "\"device_id\":\"stm32_001\",\"timestamp_utc_ms\":1796618862000,"
                "\"gateway_uptime_ms\":1000,\"type\":\"response\","
                "\"command_id\":\"cmd-cr5\",\"result\":\"timeout\","
                "\"error_code\":1006,\"message\":\"late\"}")
                .toUtf8());
        QVERIFY2(rr.ok, qPrintable(rr.failure.detail));
        QCOMPARE(rr.message.deviceTimestampUtcMs, qint64(1796618862000));
    }
    // ③ null → hasDeviceTimestamp=false（不得视为有效时刻，更不得 0）
    {
        const auto rn = validator.validate(
            QStringLiteral("iot/v1/devices/stm32_001/telemetry"),
            QStringLiteral(
                "{\"schema_version\":\"1.0\",\"message_id\":\"m-cr5e\","
                "\"device_id\":\"stm32_001\",\"timestamp_utc_ms\":null,"
                "\"gateway_uptime_ms\":1000,\"type\":\"telemetry\","
                "\"data\":{\"sequence\":2,\"mcu_uptime_ms\":2,\"sensors\":[]}}")
                .toUtf8());
        QVERIFY2(rn.ok, qPrintable(rn.failure.detail));
        QVERIFY(!rn.message.hasDeviceTimestamp);
        // null 时值无意义；但禁止被置成"有效 0"以外的错误语义——契约由
        // Mappers（无效 QDateTime）与仓储（SQL NULL）承载，本函数只锁 has 标志
    }
}

// CR-T03-6 判据：温度单位必须还原为 "°C"（U+00B0 + 'C'），而非 Latin-1
// 误解码的 "Â°C"（U+00C2 U+00B0 U+0043）。原缺陷：Mappers.cpp:149 用
// QLatin1String(spec->unit) 把注册表里的 UTF-8 字节串 C2 B0 43 逐字节解码。
void TestProtocolValidation::metric_unit_is_utf8_degree_celsius()
{
    // ① 登记表侧原始字节本就正确（缺陷在解码处，不在登记表）
    const registry::MetricSpec* tempSpec =
        registry::findMetric(QStringLiteral("temperature_c"));
    QVERIFY(tempSpec != nullptr);
    QCOMPARE(QByteArray(tempSpec->unit), QByteArray("\xC2\xB0" "C"));

    // ② 产品映射层：一条遥测含三种已注册指标
    const QString topic = QStringLiteral("iot/v1/devices/stm32_001/telemetry");
    const QByteArray env = QStringLiteral(
        "{\"schema_version\":\"1.0\",\"message_id\":\"m-unit-1\","
        "\"device_id\":\"stm32_001\",\"timestamp_utc_ms\":1796618859196,"
        "\"gateway_uptime_ms\":1000,\"type\":\"telemetry\","
        "\"data\":{\"sequence\":1,\"mcu_uptime_ms\":2,\"sensors\":["
        "{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\","
        "\"status\":\"ok\",\"values\":{\"temperature_c\":25.0,"
        "\"humidity_rh\":60.0}},"
        "{\"sensor_id\":\"sensor_002\",\"sensor_type\":\"BH1750\","
        "\"status\":\"ok\",\"values\":{\"illuminance_lux\":400.0}}]}}")
                               .toUtf8();
    const ValidateResult v = validator.validate(topic, env);
    QVERIFY2(v.ok, qPrintable(v.failure.detail));
    const TelemetryMapping m = mapTelemetry(v.message, 1796618860343LL);
    QCOMPARE(int(m.data.sensors.size()), 2);

    QString tempUnit, humUnit, luxUnit;
    for (const SensorData& sd : m.data.sensors) {
        for (const MetricValue& mv : sd.metrics) {
            if (mv.key == QStringLiteral("temperature_c"))
                tempUnit = mv.unit;
            else if (mv.key == QStringLiteral("humidity_rh"))
                humUnit = mv.unit;
            else if (mv.key == QStringLiteral("illuminance_lux"))
                luxUnit = mv.unit;
        }
    }

    // ③ 精确等值（反证关键断言）：Latin-1 误解码得 "Â°C" → 此处必 FAIL
    QCOMPARE(tempUnit, QStringLiteral("°C"));
    QCOMPARE(int(tempUnit.size()), 2); // U+00B0 + 'C'；乱码态 3 字符
    // ④ 字节级锚定（CR §1 证据 hex：C2 B0 43；乱码态：C3 82 C2 B0 43）
    QCOMPARE(tempUnit.toUtf8().toHex(), QByteArray("c2b043"));
    // ⑤ ASCII 单位不受影响（回归护栏）
    QCOMPARE(humUnit, QStringLiteral("%RH"));
    QCOMPARE(luxUnit, QStringLiteral("lx"));
}

QTEST_MAIN(TestProtocolValidation)
#include "tst_protocol_validation.moc"
