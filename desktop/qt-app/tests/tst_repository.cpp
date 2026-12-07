// tst_repository.cpp — Repository 写入/查询规则：TV-DB-005~015/017~019（产品实现）。
//
// 依据：DATABASE_SCHEMA v1.2 §4（写入规则）/§2（结构）；DATA_SCHEMA v1.2 §2（指标范围）。
// 覆盖（含 REVIEW_T05-001 §6 新增 015/017/018/019 的 v1.2 语义）：
//   005 message_id 幂等整条跳过；006 UPSERT 自动注册（同事务）+ last_seen 更新；
//   007 仅 ok 入库（错误 sensor 无 values 行、信息留 raw_json）；008 越界逐 metric
//   拒收；009 null 时间戳存 NULL 非 0；010 事务原子性（注入失败整条回滚）；
//   011 强制 LIMIT + has_more；013 命令五态与 completed_at；014 severity 闭枚举；
//   015 两设备同名 sensor_001 各归其主；017 status 不做幂等（二次 offline 仍生效）；
//   018 越界 → sensor_error 事件（60 s 限频）；019 telemetry_values.device_id 与
//   复合外键违反被拒。
#include <QtTest>

#include "TestDb.h"
#include "infrastructure/database/CommandRepository.h"
#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/DeviceRepository.h"
#include "infrastructure/database/EventRepository.h"
#include "infrastructure/database/TelemetryRepository.h"
#include "infrastructure/protocol/Hygiene.h"
#include "infrastructure/protocol/Mappers.h"
#include "infrastructure/protocol/MessageValidator.h"

#include <QTimeZone>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

using namespace sio;

namespace {

constexpr qint64 T0 = 1795750000000LL; // 2026-09 前后的固定基准

QSqlQuery exec(QSqlDatabase db, const QString& sql,
               const QList<QVariant>& binds = {})
{
    // 有返回值的辅助函数：失败经 qFail 记录（不裸 return），后续断言会随之失败
    QSqlQuery q(db);
    if (!q.prepare(sql)) {
        QTest::qFail("exec: prepare failed", __FILE__, __LINE__);
        return q;
    }
    for (const QVariant& v : binds)
        q.addBindValue(v);
    if (!q.exec())
        QTest::qFail("exec: exec failed", __FILE__, __LINE__);
    return q;
}

qint64 scalar(QSqlDatabase db, const QString& sql, const QList<QVariant>& binds = {})
{
    QSqlQuery q = exec(db, sql, binds);
    if (!q.next()) {
        QTest::qFail("scalar: no row", __FILE__, __LINE__);
        return -1;
    }
    return q.value(0).toLongLong();
}

// 构建一条已归一化的 TelemetryData（绕过 MQTT 层，直接测仓储规则）
TelemetryData makeTelemetry(const QString& messageId, const QString& deviceId,
                            quint32 seq, qint64 receivedAt,
                            std::optional<qint64> deviceTs,
                            QList<SensorData> sensors)
{
    TelemetryData d;
    d.deviceId = deviceId;
    d.messageId = messageId;
    d.sequence = seq;
    d.mcuUptimeMs = 1234567;
    if (deviceTs.has_value())
        d.deviceTimestampUtc = QDateTime::fromMSecsSinceEpoch(*deviceTs, QTimeZone::utc());
    d.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(receivedAt, QTimeZone::utc());
    d.sensors = std::move(sensors);
    return d;
}

SensorData okSensor(const QString& id, const QString& type,
                    const QList<MetricValue>& metrics)
{
    SensorData s;
    s.sensorId = id;
    s.sensorType = type;
    s.status = QStringLiteral("ok");
    for (const MetricValue& m : metrics)
        s.metrics.append(m);
    return s;
}

SensorData errSensor(const QString& id, const QString& type, int code,
                     const QString& msg = {})
{
    SensorData s;
    s.sensorId = id;
    s.sensorType = type;
    s.status = QStringLiteral("error");
    s.errorCode = code;
    s.errorMessage = msg;
    return s;
}

MetricValue metric(const QString& key, double v, const QString& unit)
{
    MetricValue m;
    m.key = key;
    m.value = v;
    m.unit = unit;
    return m;
}

// 归一化一条合法 telemetry envelope 的完整产品管线（校验→映射→限频→入库）
// 返回 insertTelemetry 结果；events 参数模拟 worker 的限频后事件。
Result<TelemetryInsertOutcome> pipeline(TelemetryRepository& repo,
                                        const QString& topic,
                                        const QByteArray& envelope,
                                        QList<PlannedEvent>* allEvents = nullptr)
{
    MessageValidator validator;
    ValidateResult v = validator.validate(topic, envelope);
    if (!v.ok)
        return Result<TelemetryInsertOutcome>::fail(AppError::make(
            -1, v.failure.detail, QStringLiteral("test"), false));
    TelemetryMapping m = mapTelemetry(v.message, T0);
    if (allEvents)
        for (const PlannedEvent& ev : m.sensorErrorCandidates)
            allEvents->append(ev);
    return repo.insertTelemetry(m.data, QString::fromUtf8(envelope), {});
}

QString envelopeOf(const QString& messageId, const QString& deviceId,
                   quint32 seq, const QString& sensorsJson,
                   const char* ts = "null")
{
    return QStringLiteral(
               "{\"schema_version\":\"1.0\",\"message_id\":\"%1\","
               "\"timestamp_utc_ms\":%2,\"gateway_uptime_ms\":1000,"
               "\"device_id\":\"%3\",\"type\":\"telemetry\","
               "\"data\":{\"sequence\":%4,\"mcu_uptime_ms\":1234567,"
               "\"sensors\":%5}}")
        .arg(messageId, ts, deviceId, QString::number(quint64(seq)), sensorsJson);
}

} // namespace

class TestRepository : public QObject {
    Q_OBJECT

private slots:
    void tvdb005_message_id_idempotent();
    void tvdb006_upsert_auto_register();
    void tvdb007_only_ok_values();
    void tvdb008_out_of_range_rejected_per_metric();
    void tvdb009_null_timestamp();
    void tvdb010_transaction_atomicity();
    void tvdb011_forced_limit();
    void tvdb013_command_lifecycle();
    void tvdb014_event_severity_closed_enum();
    void tvdb015_two_devices_same_sensor();
    void tvdb017_status_not_deduplicated();
    void tvdb018_sensor_error_event_rate_limited();
    void tvdb019_value_device_fk_enforced();
    void last_seen_updated_by_response_path();
    // CR-T03-5 判据（§5.2②）：null 时间戳入库为 SQL NULL（typeof=null，
    // 非 integer 0）；合法时间戳入库值 == 网关值。
    void device_timestamp_null_and_value();
    // CR-T03-6 判据：入库 unit 必须按 UTF-8 存成 "°C"（hex C2B043），
    // 非 Latin-1 误解码的 "Â°C"（hex C382C2B043）。
    void metric_unit_utf8_in_db();
};

// TV-DB-005：同 message_id 第二次到达 → 整条跳过（不更新任何行）
void TestRepository::tvdb005_message_id_idempotent()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    const QString env = envelopeOf("tel-dup-1", "stm32_001", 100, QStringLiteral(
        "[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
        "\"values\":{\"temperature_c\":25.6,\"humidity_rh\":62.3}}]"));
    auto first = pipeline(repo, "iot/v1/devices/stm32_001/telemetry",
                          env.toUtf8());
    QVERIFY(first.isOk());
    QVERIFY(first.value().inserted);
    auto second = pipeline(repo, "iot/v1/devices/stm32_001/telemetry",
                           env.toUtf8());
    QVERIFY(second.isOk());
    QVERIFY(second.value().duplicate);
    QVERIFY(!second.value().inserted);

    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM telemetry_messages")),
             1);
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM telemetry_values")),
             2);
    // 重复消息不得更新 received_at（整条跳过）
    QCOMPARE(scalar(conn.value(), QStringLiteral(
        "SELECT received_at_utc_ms FROM telemetry_messages")),
        T0);
}

// TV-DB-006：未知 device/sensor 与首条遥测同事务注册；第二条只更新
void TestRepository::tvdb006_upsert_auto_register()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());

    const QString env1 = envelopeOf("tel-new-1", "stm32_042", 1, QStringLiteral(
        "[{\"sensor_id\":\"sensor_099\",\"sensor_type\":\"BH1750\",\"status\":\"ok\","
        "\"values\":{\"illuminance_lux\":420.0}}]"),
        "1795750000000");
    QVERIFY(pipeline(repo, "iot/v1/devices/stm32_042/telemetry",
                     env1.toUtf8())
                .isOk());
    QCOMPARE(scalar(conn.value(), QStringLiteral("SELECT COUNT(*) FROM devices")), 1);
    QCOMPARE(scalar(conn.value(), QStringLiteral("SELECT COUNT(*) FROM sensors")), 1);
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM devices WHERE status='unknown'")),
             1);

    const QString env2 = envelopeOf("tel-new-2", "stm32_042", 2, QStringLiteral(
        "[{\"sensor_id\":\"sensor_099\",\"sensor_type\":\"BH1750\",\"status\":\"ok\","
        "\"values\":{\"illuminance_lux\":415.5}}]"),
        "1795750005000");
    QVERIFY(pipeline(repo, "iot/v1/devices/stm32_042/telemetry",
                     env2.toUtf8())
                .isOk());
    QCOMPARE(scalar(conn.value(), QStringLiteral("SELECT COUNT(*) FROM devices")), 1);
    QCOMPARE(scalar(conn.value(), QStringLiteral("SELECT COUNT(*) FROM sensors")), 1);
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT last_seen_utc_ms FROM devices"
                                   " WHERE device_id='stm32_042'")),
             T0); // pipeline 固定 receivedAt=T0
    // display_name 默认 = id
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM sensors WHERE"
                                   " display_name='sensor_099'")),
             1);
}

// TV-DB-007：error sensor 不产生 values 行；信息保留于 raw_json
void TestRepository::tvdb007_only_ok_values()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    const QString env = envelopeOf("tel-mix-1", "stm32_001", 200, QStringLiteral(
        "[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
        "\"values\":{\"temperature_c\":25.6,\"humidity_rh\":62.3}},"
        "{\"sensor_id\":\"sensor_002\",\"sensor_type\":\"BH1750\",\"status\":\"error\","
        "\"error_code\":2001,\"values\":{}}]"));
    TelemetryMapping m;
    {
        MessageValidator validator;
        ValidateResult v = validator.validate("iot/v1/devices/stm32_001/telemetry",
                                              env.toUtf8());
        QVERIFY(v.ok);
        m = mapTelemetry(v.message, T0);
        QCOMPARE(m.sensorErrorCandidates.size(), 1); // error sensor → sensor_error 候选
        QCOMPARE(m.data.sensors.at(0).metrics.size(), 2);
        QCOMPARE(m.data.sensors.at(1).metrics.size(), 0); // status≠ok → 空
    }
    QVERIFY(repo.insertTelemetry(m.data, env, m.sensorErrorCandidates).isOk());

    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM telemetry_values")),
             2);
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM telemetry_values"
                                   " WHERE sensor_id='sensor_002'")),
             0);
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM telemetry_values"
                                   " WHERE status<>'ok'")),
             0);
    QSqlQuery raw = exec(conn.value(),
                         QStringLiteral("SELECT raw_json FROM telemetry_messages"));
    QVERIFY(raw.next());
    QVERIFY(raw.value(0).toString().contains(QLatin1String("sensor_002")));
    QVERIFY(raw.value(0).toString().contains(QLatin1String("2001")));
    // sensor_error 事件落库
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM device_events WHERE"
                                   " event_type='sensor_error'")),
             1);
}

// TV-DB-008：status=ok 但越界 metric 逐 metric 拒收，同 sensor 其余照常
void TestRepository::tvdb008_out_of_range_rejected_per_metric()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    const QString env = envelopeOf("tel-range-1", "stm32_001", 201, QStringLiteral(
        "[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
        "\"values\":{\"temperature_c\":85.0,\"humidity_rh\":62.3}}]"));
    MessageValidator validator;
    ValidateResult v = validator.validate("iot/v1/devices/stm32_001/telemetry",
                                          env.toUtf8());
    QVERIFY(v.ok); // 传输侧透传（越界不拒绝消息）
    TelemetryMapping m = mapTelemetry(v.message, T0);
    QCOMPARE(m.data.sensors.at(0).metrics.size(), 1); // 仅 humidity_rh
    QCOMPARE(m.data.sensors.at(0).rejectedMetricCount, 1);
    QCOMPARE(m.sensorErrorCandidates.size(), 1); // 越界 → sensor_error 候选
    QVERIFY(repo.insertTelemetry(m.data, env, m.sensorErrorCandidates).isOk());

    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlQuery keys = exec(conn.value(),
                          QStringLiteral("SELECT metric_key FROM telemetry_values"));
    QList<QString> got;
    while (keys.next())
        got << keys.value(0).toString();
    QCOMPARE(got, QList<QString>({ QStringLiteral("humidity_rh") }));
}

// TV-DB-009：timestamp_utc_ms=null 入库为 NULL（非 epoch 0），且领域模型无效 QDateTime
void TestRepository::tvdb009_null_timestamp()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    const QString env = envelopeOf("tel-null-1", "stm32_001", 202, QStringLiteral(
        "[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
        "\"values\":{\"temperature_c\":25.0}}]"),
        "null");
    MessageValidator validator;
    ValidateResult v = validator.validate("iot/v1/devices/stm32_001/telemetry",
                                          env.toUtf8());
    QVERIFY(v.ok);
    QVERIFY(!v.message.hasDeviceTimestamp);
    TelemetryMapping m = mapTelemetry(v.message, T0);
    QVERIFY(!m.data.deviceTimestampUtc.isValid()); // 无效 QDateTime，非 epoch 0
    QVERIFY(repo.insertTelemetry(m.data, env, {}).isOk());

    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlQuery q = exec(conn.value(),
                       QStringLiteral("SELECT device_timestamp_utc_ms,"
                                      " COUNT(*) FROM telemetry_messages"));
    QVERIFY(q.next());
    QVERIFY(q.value(0).isNull());
}

// TV-DB-010：values 写入中途失败 → 整条遥测回滚（无半条消息）
void TestRepository::tvdb010_transaction_atomicity()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());

    // 受控注入（镜像 FixtureRepo inject_failure_at_value 语义）：第 2 个
    // values 行强制失败 → 整条遥测（messages+values+注册）回滚。
    repo.setValuesFailureAtForTest(2);
    TelemetryData d = makeTelemetry("tel-fail-1", "stm32_001", 203, T0, T0,
                                    { okSensor("sensor_001", "DHT22",
                                               { metric("temperature_c", 25.6, "°C"),
                                                 metric("humidity_rh", 62.3, "%RH") }) });
    auto out = repo.insertTelemetry(d, "{}", {});
    QVERIFY(!out.isOk());
    QCOMPARE(out.error().code(), 5002);
    repo.setValuesFailureAtForTest(0);

    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM telemetry_messages")),
             0);
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM telemetry_values")),
             0);
}

// TV-DB-011：默认 LIMIT 1000 + has_more
void TestRepository::tvdb011_forced_limit()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    for (int i = 0; i < 1200; ++i) {
        // raw_json 必须是合法 envelope（queryTelemetry 以重放校验重建领域模型）
        const QString env = QStringLiteral(
            "{\"schema_version\":\"1.0\",\"message_id\":\"bulk-%1\","
            "\"timestamp_utc_ms\":%2,\"gateway_uptime_ms\":1000,"
            "\"device_id\":\"stm32_001\",\"type\":\"telemetry\","
            "\"data\":{\"sequence\":%1,\"mcu_uptime_ms\":1234567,"
            "\"sensors\":[{\"sensor_id\":\"sensor_001\",\"sensor_type\":"
            "\"DHT22\",\"status\":\"ok\",\"values\":{\"temperature_c\":25.0}}]}}")
            .arg(i).arg(T0 + i * 1000);
        TelemetryData d = makeTelemetry(
            QStringLiteral("bulk-%1").arg(i), "stm32_001", quint32(i),
            T0 + i * 1000, T0 + i * 1000,
            { okSensor("sensor_001", "DHT22",
                       { metric("temperature_c", 25.0, "°C") }) });
        QVERIFY(repo.insertTelemetry(d, env, {}).isOk());
    }
    TelemetryQuery q;
    q.deviceId = "stm32_001";
    q.fromUtcMs = T0;
    q.toUtcMs = T0 + 30LL * 86400 * 1000;
    auto page = repo.queryTelemetry(q);
    QVERIFY(page.isOk());
    QCOMPARE(page.value().items.size(), 1000);
    QVERIFY(page.value().hasMore);
    // 翻页至末尾
    int total = int(page.value().items.size());
    auto cursor = page.value();
    while (cursor.hasMore) {
        TelemetryQuery q2 = q;
        q2.cursorUtcMs = cursor.nextCursorUtcMs;
        q2.cursorMessageId = cursor.nextCursorId;
        auto next = repo.queryTelemetry(q2);
        QVERIFY(next.isOk());
        total += int(next.value().items.size());
        cursor = next.value();
    }
    QCOMPARE(total, 1200);
}

// TV-DB-013：command_history 五态 + completed_at 语义（pending ⇔ NULL）
void TestRepository::tvdb013_command_lifecycle()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    CommandRepository repo(t.db, QStringLiteral("test"));
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());

    struct { const char* id; const char* terminal; } cmds[] = {
        { "c-ok", "success" }, { "c-rej", "rejected" }, { "c-err", "error" },
        { "c-to", "timeout" }, { "c-pend", nullptr },
    };
    for (const auto& c : cmds) {
        CommandRequest req;
        req.deviceId = "stm32_001";
        req.commandId = c.id;
        req.command = "set_sampling_interval";
        QVariantMap p;
        p.insert("interval_ms", 5000);
        req.parameters = p;
        QVERIFY(repo.insertPending(req, "{}", T0).isOk());
        if (c.terminal)
            QVERIFY(repo.completePending(c.id, c.terminal, "{}", T0 + 1500).isOk());
    }
    QSqlQuery states = exec(conn.value(),
                            QStringLiteral(
                                "SELECT command_id, status, completed_at_utc_ms"
                                " FROM command_history ORDER BY command_id"));
    QMap<QString, QString> got;
    while (states.next()) {
        const QString status = states.value(1).toString();
        got.insert(states.value(0).toString(), status);
        if (status == QLatin1String("pending"))
            QVERIFY(states.value(2).isNull());
        else
            QVERIFY(!states.value(2).isNull());
    }
    QCOMPARE(got.value("c-ok"), QStringLiteral("success"));
    QCOMPARE(got.value("c-rej"), QStringLiteral("rejected"));
    QCOMPARE(got.value("c-err"), QStringLiteral("error"));
    QCOMPARE(got.value("c-to"), QStringLiteral("timeout"));
    QCOMPARE(got.value("c-pend"), QStringLiteral("pending"));

    // status 闭枚举：非法值被 CHECK 拒绝
    QSqlQuery bad(conn.value());
    QVERIFY(bad.prepare(QStringLiteral(
        "INSERT INTO command_history (command_id, device_id, command,"
        " request_json, status, created_at_utc_ms)"
        " VALUES ('x-bad','stm32_001','set_sampling_interval','{}','won''t-work',?)")));
    bad.addBindValue(T0);
    QVERIFY(!bad.exec());
}

// TV-DB-014：device_events severity 闭枚举 + 合法写入
void TestRepository::tvdb014_event_severity_closed_enum()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    DeviceRepository dev(t.db, QStringLiteral("test"));
    QVERIFY(dev.registerIfMissing(QStringLiteral("stm32_001")).isOk());
    EventRepository repo(t.db, QStringLiteral("test"));
    const char* types[] = { "schema_mismatch", "sensor_error",
                            "device_status_changed", "db_write_failed" };
    const char* sevs[] = { "error", "warning", "info", "error" };
    for (int i = 0; i < 4; ++i) {
        PlannedEvent ev;
        ev.deviceId = "stm32_001";
        ev.eventType = types[i];
        ev.severity = sevs[i];
        ev.message = types[i];
        ev.occurredAtUtcMs = T0 + i;
        QVERIFY(repo.insert(ev).isOk());
    }
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM device_events")),
             4);
    PlannedEvent bad;
    bad.deviceId = "stm32_001";
    bad.eventType = "made_up_event";
    bad.severity = "critical";
    bad.message = "invalid";
    bad.occurredAtUtcMs = T0 + 99;
    QVERIFY(!repo.insert(bad).isOk()); // CHECK(severity IN ...) 拒绝
}

// TV-DB-015（v1.2 新增）：两设备同名 sensor_001 → sensors 两行、values 各归其主
void TestRepository::tvdb015_two_devices_same_sensor()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    for (const char* dev : { "stm32_001", "stm32_002" }) {
        const QString env = envelopeOf(
            QStringLiteral("m-%1").arg(dev), dev, 1, QStringLiteral(
                "[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
                "\"values\":{\"temperature_c\":%1}}]")
                .arg(dev == QLatin1String("stm32_001") ? 25.0 : 30.0));
        QVERIFY(pipeline(repo,
                         QStringLiteral("iot/v1/devices/%1/telemetry").arg(dev),
                         env.toUtf8())
                    .isOk());
    }
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QCOMPARE(scalar(conn.value(), QStringLiteral("SELECT COUNT(*) FROM sensors")), 2);
    QSqlQuery vals = exec(conn.value(), QStringLiteral(
        "SELECT v.device_id, v.value FROM telemetry_values v"
        " WHERE v.sensor_id='sensor_001' ORDER BY v.device_id"));
    QVERIFY(vals.next());
    QCOMPARE(vals.value(0).toString(), QLatin1String("stm32_001"));
    QCOMPARE(vals.value(1).toDouble(), 25.0);
    QVERIFY(vals.next());
    QCOMPARE(vals.value(0).toString(), QLatin1String("stm32_002"));
    QCOMPARE(vals.value(1).toDouble(), 30.0);
}

// TV-DB-017（v1.2 新增）：status 不做 message_id 幂等——两次 offline 都生效
void TestRepository::tvdb017_status_not_deduplicated()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    DeviceRepository repo(t.db, QStringLiteral("test"));
    DeviceStatusApply a;
    a.deviceId = "stm32_001";
    a.state = "online";
    a.firmwareVersion = "1.0.0";
    a.receivedAtUtcMs = T0;
    QVERIFY(repo.applyStatus(a).isOk());
    // 相同 message_id 场景在 worker 层直接跳过去重（此处验证仓储对重复
    // status 消息仍逐条生效——第二次 offline 必须翻转状态）
    a.state = "offline";
    a.firmwareVersion.clear(); // null → 不更新固件
    a.receivedAtUtcMs = T0 + 1000;
    auto out2 = repo.applyStatus(a);
    QVERIFY(out2.isOk());
    QVERIFY(out2.value().stateChanged); // 第二次掉线必须呈现（ADR-0003 J9）

    a.state = "offline";
    a.receivedAtUtcMs = T0 + 2000;
    auto out3 = repo.applyStatus(a);
    QVERIFY(out3.isOk());
    QVERIFY(!out3.value().stateChanged); // 状态未变 → 不再生成事件

    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlQuery st = exec(conn.value(), QStringLiteral(
        "SELECT status FROM devices WHERE device_id='stm32_001'"));
    QVERIFY(st.next());
    QCOMPARE(st.value(0).toString(), QLatin1String("offline"));
    // device_status_changed 事件：unknown→online、online→offline = 2 条
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM device_events WHERE"
                                   " event_type='device_status_changed'")),
             2);
}

// TV-DB-018（v1.2 新增）：越界 metric → sensor_error 事件（60 s 限频）
void TestRepository::tvdb018_sensor_error_event_rate_limited()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    // 模拟 worker 管线：mapper 候选 + RateLimiter(60s) + 入库
    RateLimiter limiter(60000);
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    const QString env = envelopeOf("tel-oob-1", "stm32_001", 300, QStringLiteral(
        "[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
        "\"values\":{\"temperature_c\":85.0}}]"));
    QList<PlannedEvent> candidates;
    QVERIFY(pipeline(repo, "iot/v1/devices/stm32_001/telemetry", env.toUtf8(),
                     &candidates)
                .isOk());
    QCOMPARE(candidates.size(), 1);
    QVERIFY(candidates.front().rateKey == QStringLiteral("stm32_001\x1Fsensor_001"));
    QVERIFY(limiter.allow(candidates.front().rateKey, T0));

    const QString env2 = envelopeOf("tel-oob-2", "stm32_001", 301, QStringLiteral(
        "[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
        "\"values\":{\"temperature_c\":90.0}}]"));
    QList<PlannedEvent> candidates2;
    QVERIFY(pipeline(repo, "iot/v1/devices/stm32_001/telemetry", env2.toUtf8(),
                     &candidates2)
                .isOk());
    QCOMPARE(candidates2.size(), 1);
    QVERIFY(!limiter.allow(candidates2.front().rateKey, T0 + 59999)); // 限频抑制
    QVERIFY(limiter.allow(candidates2.front().rateKey, T0 + 60000)); // 窗口边界放行

    EventRepository events(t.db, QStringLiteral("test"));
    QVERIFY(events.insert(candidates.front()).isOk());
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT COUNT(*) FROM device_events WHERE"
                                   " event_type='sensor_error'")),
             1);
}

// TV-DB-019（v1.2 新增）：telemetry_values.device_id 复合外键违反被拒
void TestRepository::tvdb019_value_device_fk_enforced()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));
    DeviceRepository dev(t.db, QStringLiteral("test"));
    QVERIFY(dev.registerIfMissing(QStringLiteral("stm32_001")).isOk());
    QList<SensorRow> pre;
    SensorRow r;
    r.deviceId = "stm32_001";
    r.sensorId = "sensor_001";
    r.sensorType = "DHT22";
    pre.append(r);
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QVERIFY(dev.upsertSensors(conn.value(), QStringLiteral("stm32_001"), pre).isOk());

    // values 行声明 (device=stm32_002, sensor_001) 但消息注册于 stm32_001 → FK 拒绝
    exec(conn.value(), QStringLiteral(
        "INSERT INTO telemetry_messages (message_id, device_id, sequence,"
        " device_timestamp_utc_ms, received_at_utc_ms, raw_json)"
        " VALUES ('m-x','stm32_001',1,NULL,?, '{}')"),
        { QVariant::fromValue(T0) });
    QSqlQuery bad(conn.value());
    QVERIFY(bad.prepare(QStringLiteral(
        "INSERT INTO telemetry_values (message_id, device_id, sensor_id,"
        " metric_key, value, unit, status)"
        " VALUES ('m-x','stm32_002','sensor_001','temperature_c',25.0,'C','ok')")));
    QVERIFY(!bad.exec()); // PRAGMA foreign_keys=ON → 复合外键强制

    // 各归其主的合法行可写
    exec(conn.value(), QStringLiteral(
        "INSERT INTO telemetry_values (message_id, device_id, sensor_id,"
        " metric_key, value, unit, status)"
        " VALUES ('m-x','stm32_001','sensor_001','temperature_c',25.0,'C','ok')"));
}

// DB §4.1：response 亦可触发 last_seen 更新（此处验证 touchFromGateway）
void TestRepository::last_seen_updated_by_response_path()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    DeviceRepository repo(t.db, QStringLiteral("test"));
    QVERIFY(repo.touchFromGateway(QStringLiteral("stm32_009"), T0).isOk());
    QVERIFY(repo.touchFromGateway(QStringLiteral("stm32_009"), T0 + 500).isOk());
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QCOMPARE(scalar(conn.value(),
                    QStringLiteral("SELECT last_seen_utc_ms FROM devices WHERE"
                                   " device_id='stm32_009'")),
             T0 + 500);
    QSqlQuery st = exec(conn.value(), QStringLiteral(
        "SELECT status FROM devices WHERE device_id='stm32_009'"));
    QVERIFY(st.next());
    QCOMPARE(st.value(0).toString(), QLatin1String("unknown")); // gateway touch 不改状态
}

// CR-T03-5 判据（§5.2②）：入库层的时间戳语义。
// 原缺陷走完整链路：校验层恒 0 → Mappers 得有效 epoch → 仓储存 integer 0
//（HARDWARE 实测 220/220 行 typeof=integer 值 0）。本判据走"校验→映射→入库"
// 产品管线，SQL typeof 双断言锁死。
void TestRepository::device_timestamp_null_and_value()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));

    // ① null 时间戳 → SQL NULL（typeof='null'；TV-DB-009 契约：非 epoch 0）
    {
        const QString env = envelopeOf("tel-cr5-null", "stm32_001", 900,
                                       QStringLiteral(
                                           "[{\"sensor_id\":\"sensor_001\","
                                           "\"sensor_type\":\"DHT22\","
                                           "\"status\":\"ok\",\"values\":{"
                                           "\"temperature_c\":25.0}}]"),
                                       "null");
        MessageValidator validator;
        ValidateResult v = validator.validate(
            QStringLiteral("iot/v1/devices/stm32_001/telemetry"), env.toUtf8());
        QVERIFY2(v.ok, qPrintable(v.failure.detail));
        QVERIFY(!v.message.hasDeviceTimestamp);
        TelemetryMapping m = mapTelemetry(v.message, T0);
        QVERIFY(!m.data.deviceTimestampUtc.isValid()); // 无效 QDateTime
        QVERIFY(repo.insertTelemetry(m.data, env, {}).isOk());

        auto conn = t.db.connection(QStringLiteral("test"));
        QVERIFY(conn.isOk());
        QSqlQuery q = exec(conn.value(), QStringLiteral(
            "SELECT typeof(device_timestamp_utc_ms),"
            " device_timestamp_utc_ms FROM telemetry_messages"
            " WHERE message_id='tel-cr5-null'"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toString(), QLatin1String("null")); // SQL NULL
        QVERIFY(q.value(1).isNull());
    }
    // ② 合法网关时间戳 → 入库值精确等于网关值（非 0 非 NULL）
    {
        const QString env = envelopeOf("tel-cr5-val", "stm32_001", 901,
                                       QStringLiteral(
                                           "[{\"sensor_id\":\"sensor_001\","
                                           "\"sensor_type\":\"DHT22\","
                                           "\"status\":\"ok\",\"values\":{"
                                           "\"temperature_c\":25.0}}]"),
                                       "1796618859196");
        MessageValidator validator;
        ValidateResult v = validator.validate(
            QStringLiteral("iot/v1/devices/stm32_001/telemetry"), env.toUtf8());
        QVERIFY2(v.ok, qPrintable(v.failure.detail));
        // 反证关键断言：修复缺失时此处 deviceTimestampUtcMs 为无效（0 映射前
        // 即被 has=false 拦截的概率为 0——原缺陷 has=true 值 0）→ 精确等值
        QCOMPARE(v.message.deviceTimestampUtcMs, qint64(1796618859196));
        TelemetryMapping m = mapTelemetry(v.message, T0);
        QVERIFY(m.data.deviceTimestampUtc.isValid());
        QCOMPARE(m.data.deviceTimestampUtc.toMSecsSinceEpoch(),
                 qint64(1796618859196));
        QVERIFY(repo.insertTelemetry(m.data, env, {}).isOk());

        auto conn = t.db.connection(QStringLiteral("test"));
        QVERIFY(conn.isOk());
        QSqlQuery q = exec(conn.value(), QStringLiteral(
            "SELECT typeof(device_timestamp_utc_ms),"
            " device_timestamp_utc_ms FROM telemetry_messages"
            " WHERE message_id='tel-cr5-val'"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toString(), QLatin1String("integer"));
        QCOMPARE(q.value(1).toLongLong(), qint64(1796618859196));
    }
}

// CR-T03-6 判据（入库层）：telemetry_values.unit 温度行必须是 UTF-8 "°C"
//（hex C2B043），不能是 Latin-1 误解码的 "Â°C"（hex C382C2B043）。
// 走完整产品管线（校验→映射→入库），与 00 在活链路读到的同一列。
void TestRepository::metric_unit_utf8_in_db()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    TelemetryRepository repo(t.db, QStringLiteral("test"));

    const QString sensors = QStringLiteral(
        "[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\","
        "\"status\":\"ok\",\"values\":{\"temperature_c\":25.0,"
        "\"humidity_rh\":60.0}},"
        "{\"sensor_id\":\"sensor_002\",\"sensor_type\":\"BH1750\","
        "\"status\":\"ok\",\"values\":{\"illuminance_lux\":400.0}}]");
    const QString env = envelopeOf("tel-cr6-unit", "stm32_001", 950, sensors,
                                   "1796618859196");
    const auto r =
        pipeline(repo, QStringLiteral("iot/v1/devices/stm32_001/telemetry"),
                 env.toUtf8());
    QVERIFY(r.isOk());

    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlQuery q = exec(conn.value(), QStringLiteral(
        "SELECT unit, hex(unit) FROM telemetry_values"
        " WHERE sensor_id='sensor_001' AND metric_key='temperature_c'"));
    QVERIFY(q.next());
    // 反证关键断言：误解码态为 "Â°C"（C3 82 C2 B0 43）→ 精确等值与 hex 双 FAIL
    QCOMPARE(q.value(0).toString(), QStringLiteral("°C"));
    QCOMPARE(q.value(1).toString(), QLatin1String("C2B043"));

    // ASCII 单位回归护栏（两种解码等价，不应被"修复"搅动）
    QSqlQuery qh = exec(conn.value(), QStringLiteral(
        "SELECT unit FROM telemetry_values"
        " WHERE sensor_id='sensor_001' AND metric_key='humidity_rh'"));
    QVERIFY(qh.next());
    QCOMPARE(qh.value(0).toString(), QStringLiteral("%RH"));
}

QTEST_MAIN(TestRepository)
#include "tst_repository.moc"
