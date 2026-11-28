// tst_queryplans.cpp — TV-DB-016（v1.2 新增）：分页/曲线查询的 EXPLAIN QUERY PLAN
// 不得包含 SCAN（全表扫描）；计时记录进测试输出（不作硬断言，REVIEW_T05-001 §6）。
//
// 批量规模：每设备 SIO_TVDB_BULK_N 条消息 × 3 值（默认 60000，约对齐 E2 量级）。
// 依据（DATABASE_SCHEMA §3 v1.2）：仅 idx_telemetry_values_message 外键子键索引；
// 查询以 telemetry_messages 时间范围驱动、按 message_id 连接。
#include <QtTest>

#include "TestDb.h"
#include "infrastructure/database/CommandRepository.h"
#include "infrastructure/database/EventRepository.h"
#include "infrastructure/database/TelemetryRepository.h"

#include <QElapsedTimer>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

using namespace sio;

namespace {
constexpr qint64 T0 = 1795750000000LL;
constexpr int kBulkN = SIO_TVDB_BULK_N;

// Qt SQLite 驱动对带绑定参数的 EXPLAIN QUERY PLAN 存在 exec 失败且无错误
// 文本的怪癖（实测）；EQP 门禁改为把绑定值内联为字面量后执行——计划形态
// 与绑定方式无关（等价语义）。values 顺序与 SQL 中 :named 出现顺序一致。
QString inlineBinds(QString sql, const QList<QVariant>& binds)
{
    // 命名占位符按名字去重后逐个替换（:cTs 出现两次由 QString::arg 按序号
    // 处理不可靠——这里用显式循环按名字全量替换）。
    const QStringList names = {
        ":dev", ":from", ":to", ":sensor", ":metric",
        ":cTs", ":cId", ":status", ":lim",
    };
    int next = 0;
    for (const QString& n : names) {
        if (!sql.contains(n))
            continue;
        Q_ASSERT(next < binds.size());
        const QVariant v = binds.at(next++);
        QString lit;
        if (v.isNull())
            lit = QStringLiteral("NULL");
        else if (v.typeId() == QMetaType::Int
                 || v.typeId() == QMetaType::LongLong
                 || v.typeId() == QMetaType::UInt)
            lit = v.toString();
        else
            lit = QStringLiteral("'%1'")
                      .arg(v.toString().replace(QLatin1Char(u'\''),
                                                QStringLiteral("''")));
        sql.replace(n, lit);
    }
    return sql;
}

// 返回 true = 计划出现 SCAN（断言失败）；空计划/执行失败亦按失败计，
// 防止"门禁空转"（prepare/exec 错误被误判为无 SCAN）。
bool planHasScan(QSqlDatabase db, const QString& sql,
                 const QList<QVariant>& binds, QStringList* planOut)
{
    const QString inlined = inlineBinds(sql, binds);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("EXPLAIN QUERY PLAN ") + inlined)) {
        *planOut << QStringLiteral("EQP exec failed: %1")
                        .arg(q.lastError().databaseText());
        return true;
    }
    while (q.next()) {
        const QString detail = q.value(3).toString();
        planOut->append(detail);
        if (detail.contains(QLatin1String("SCAN"), Qt::CaseInsensitive))
            return true; // 出现 SCAN（含 SCAN + 子查询扫描）
    }
    if (planOut->isEmpty()) {
        *planOut << QStringLiteral("EQP 返回空计划（门禁空转防护）");
        return true;
    }
    return false;
}

void bulkLoad(QSqlDatabase db, const QString& device, int n)
{
    DbTxn txn(db);
    QVERIFY(txn.begin());
    {
        QSqlQuery dev(db);
        QVERIFY(dev.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO devices (device_id, display_name, status,"
            " created_at_utc_ms, updated_at_utc_ms) VALUES (?,?, 'unknown', ?, ?)")));
        dev.addBindValue(device);
        dev.addBindValue(device);
        dev.addBindValue(QVariant::fromValue(T0));
        dev.addBindValue(QVariant::fromValue(T0));
        QVERIFY(dev.exec());
    }
    {
        QSqlQuery sen(db);
        QVERIFY(sen.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO sensors (device_id, sensor_id, sensor_type,"
            " display_name) VALUES (?,?,?,?)")));
        sen.addBindValue(device);
        sen.addBindValue(QStringLiteral("sensor_001"));
        sen.addBindValue(QStringLiteral("DHT22"));
        sen.addBindValue(QStringLiteral("sensor_001"));
        QVERIFY(sen.exec());
        sen.addBindValue(device);
        sen.addBindValue(QStringLiteral("sensor_002"));
        sen.addBindValue(QStringLiteral("BH1750"));
        sen.addBindValue(QStringLiteral("sensor_002"));
        QVERIFY(sen.exec());
    }
    {
        QSqlQuery msg(db);
        QVERIFY(msg.prepare(QStringLiteral(
            "INSERT INTO telemetry_messages (message_id, device_id, sequence,"
            " device_timestamp_utc_ms, received_at_utc_ms, raw_json)"
            " VALUES (?,?,?,?,?, '{}')")));
        for (int i = 0; i < n; ++i) {
            msg.addBindValue(QStringLiteral("qp-%1-%2").arg(device, QString::number(i)));
            msg.addBindValue(device);
            msg.addBindValue(i);
            msg.addBindValue(QVariant::fromValue(T0 + i * 1000));
            msg.addBindValue(QVariant::fromValue(T0 + i * 1000));
            QVERIFY(msg.exec());
        }
    }
    {
        QSqlQuery val(db);
        QVERIFY(val.prepare(QStringLiteral(
            "INSERT INTO telemetry_values (message_id, device_id, sensor_id,"
            " metric_key, value, unit, status) VALUES (?,?,?,?,?,?,'ok')")));
        const char* keys[] = { "temperature_c", "humidity_rh", "illuminance_lux" };
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 3; ++k) {
                val.addBindValue(
                    QStringLiteral("qp-%1-%2").arg(device, QString::number(i)));
                val.addBindValue(device);
                val.addBindValue(k < 2 ? QStringLiteral("sensor_001")
                                       : QStringLiteral("sensor_002"));
                val.addBindValue(QLatin1String(keys[k]));
                val.addBindValue(25.0 + i);
                val.addBindValue(k < 2 ? QStringLiteral("°C") : QStringLiteral("lx"));
                QVERIFY(val.exec());
            }
        }
    }
    QVERIFY(txn.commit());
}
} // namespace

class TestQueryPlans : public QObject {
    Q_OBJECT

private slots:
    void no_scan_on_pagination_and_series();
    void no_scan_on_event_and_command_pages();
};

void TestQueryPlans::no_scan_on_pagination_and_series()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlDatabase db = conn.value();

    bulkLoad(db, QStringLiteral("stm32_001"), kBulkN); // 批量装载（60000×3 值）

    const qint64 last = T0 + qint64(kBulkN - 1) * 1000;

    // ---- 分页查询（与 TelemetryRepository::telemetryPageSql 同形）----
    {
        const QString page = QStringLiteral(
            "SELECT m.message_id, m.received_at_utc_ms, m.raw_json"
            " FROM telemetry_messages m"
            " WHERE m.device_id = :dev"
            "   AND m.received_at_utc_ms >= :from"
            "   AND m.received_at_utc_ms <= :to"
            "   AND (:cTs IS NULL OR m.received_at_utc_ms < :cTs"
            "        OR (m.received_at_utc_ms = :cTs AND m.message_id < :cId))"
            " ORDER BY m.received_at_utc_ms DESC, m.message_id DESC LIMIT :lim");
        QStringList plan;
        const bool pageScan = planHasScan(db, page,
                             { QStringLiteral("stm32_001"),
                               QVariant::fromValue(last - 3600 * 1000),
                               QVariant::fromValue(last), QVariant(), QVariant(),
                               1000 },
                             &plan);
        qDebug() << "PAGE plan:" << plan;
        QVERIFY(!pageScan);

        QElapsedTimer timer;
        timer.start();
        QSqlQuery q(db);
        QVERIFY(q.prepare(page));
        q.bindValue(QStringLiteral(":dev"), QStringLiteral("stm32_001"));
        q.bindValue(QStringLiteral(":from"), last - 3600 * 1000);
        q.bindValue(QStringLiteral(":to"), last);
        q.bindValue(QStringLiteral(":cTs"), QVariant());
        q.bindValue(QStringLiteral(":cId"), QVariant());
        q.bindValue(QStringLiteral(":lim"), 1000);
        QVERIFY(q.exec());
        int rows = 0;
        while (q.next())
            ++rows;
        const qint64 ms = timer.elapsed();
        QCOMPARE(rows, 1000);
        qDebug() << "PAGE 1000 rows in" << ms << "ms（仅记录，不作硬断言）";
    }

    // ---- 曲线查询（1 小时 / sensor_001 / temperature_c）----
    {
        const QString series = QStringLiteral(
            "SELECT m.received_at_utc_ms, v.value, m.message_id"
            " FROM telemetry_messages m"
            " JOIN telemetry_values v ON v.message_id = m.message_id"
            " WHERE m.device_id = :dev"
            "   AND m.received_at_utc_ms >= :from"
            "   AND m.received_at_utc_ms <= :to"
            "   AND v.sensor_id = :sensor"
            "   AND v.metric_key = :metric"
            "   AND (:cTs IS NULL OR m.received_at_utc_ms < :cTs"
            "        OR (m.received_at_utc_ms = :cTs AND m.message_id < :cId))"
            " ORDER BY m.received_at_utc_ms DESC, m.message_id DESC LIMIT :lim");
        QStringList plan;
        const bool seriesScan = planHasScan(db, series,
                             { QStringLiteral("stm32_001"),
                               QVariant::fromValue(last - 3600 * 1000),
                               QVariant::fromValue(last),
                               QStringLiteral("sensor_001"),
                               QStringLiteral("temperature_c"), QVariant(),
                               QVariant(), 1000 },
                             &plan);
        qDebug() << "SERIES plan:" << plan;
        QVERIFY(!seriesScan);

        QElapsedTimer timer;
        timer.start();
        QSqlQuery q(db);
        QVERIFY(q.prepare(series));
        q.bindValue(QStringLiteral(":dev"), QStringLiteral("stm32_001"));
        q.bindValue(QStringLiteral(":from"), last - 3600 * 1000);
        q.bindValue(QStringLiteral(":to"), last);
        q.bindValue(QStringLiteral(":sensor"), QStringLiteral("sensor_001"));
        q.bindValue(QStringLiteral(":metric"), QStringLiteral("temperature_c"));
        q.bindValue(QStringLiteral(":cTs"), QVariant());
        q.bindValue(QStringLiteral(":cId"), QVariant());
        q.bindValue(QStringLiteral(":lim"), 10000);
        QVERIFY(q.exec());
        int rows = 0;
        while (q.next())
            ++rows;
        qDebug() << "SERIES 1h rows=" << rows << "in" << timer.elapsed()
                 << "ms（仅记录）";

        // Repository 侧同形查询（走产品代码路径）
        TelemetryRepository repo(t.db, QStringLiteral("test"));
        SeriesQuery sq;
        sq.deviceId = "stm32_001";
        sq.sensorId = "sensor_001";
        sq.metricKey = "temperature_c";
        sq.fromUtcMs = last - 3600 * 1000;
        sq.toUtcMs = last;
        sq.limit = kMaxPageLimit;
        auto page = repo.querySeries(sq);
        QVERIFY(page.isOk());
        QVERIFY(!page.value().items.isEmpty());
    }
}

void TestQueryPlans::no_scan_on_event_and_command_pages()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlDatabase db = conn.value();

    {
        QSqlQuery dev(db);
        QVERIFY(dev.exec(QStringLiteral(
            "INSERT OR IGNORE INTO devices (device_id, display_name, status,"
            " created_at_utc_ms, updated_at_utc_ms)"
            " VALUES ('stm32_001','stm32_001','unknown',1,1)")));
        QSqlQuery ev(db);
        QVERIFY(ev.prepare(QStringLiteral(
            "INSERT INTO device_events (device_id, event_type, severity, message,"
            " occurred_at_utc_ms) VALUES ('stm32_001','mqtt_connected','info','m',?)")));
        for (int i = 0; i < 5000; ++i) {
            ev.addBindValue(QVariant::fromValue(T0 + i));
            QVERIFY(ev.exec());
        }
        QSqlQuery cmd(db);
        QVERIFY(cmd.prepare(QStringLiteral(
            "INSERT INTO command_history (command_id, device_id, command,"
            " request_json, status, created_at_utc_ms)"
            " VALUES (?, 'stm32_001','get_device_info','{}','success',?)")));
        for (int i = 0; i < 5000; ++i) {
            cmd.addBindValue(QStringLiteral("qp-cmd-%1").arg(i));
            cmd.addBindValue(QVariant::fromValue(T0 + i));
            QVERIFY(cmd.exec());
        }
    }

    QStringList plan;
    QVERIFY(!planHasScan(db, QStringLiteral(
        "SELECT id FROM device_events WHERE device_id = :dev"
        " AND occurred_at_utc_ms >= :from AND occurred_at_utc_ms <= :to"
        " AND (:cTs IS NULL OR occurred_at_utc_ms < :cTs"
        "      OR (occurred_at_utc_ms = :cTs AND id < :cId))"
        " ORDER BY occurred_at_utc_ms DESC, id DESC LIMIT :lim"),
        { QStringLiteral("stm32_001"), QVariant::fromValue(T0),
          QVariant::fromValue(T0 + 100000), QVariant(), QVariant(), 1000 },
        &plan));
    qDebug() << "EVENTS plan:" << plan;

    QVERIFY(!planHasScan(db, QStringLiteral(
        "SELECT command_id FROM command_history WHERE device_id = :dev"
        " AND created_at_utc_ms >= :from AND created_at_utc_ms <= :to"
        " AND (:cTs IS NULL OR created_at_utc_ms < :cTs"
        "      OR (created_at_utc_ms = :cTs AND command_id < :cId))"
        " ORDER BY created_at_utc_ms DESC, command_id DESC LIMIT :lim"),
        { QStringLiteral("stm32_001"), QVariant::fromValue(T0),
          QVariant::fromValue(T0 + 100000), QVariant(), QVariant(), 1000 },
        &plan));
    qDebug() << "COMMANDS plan:" << plan;
}

QTEST_MAIN(TestQueryPlans)
#include "tst_queryplans.moc"
