// tst_migration.cpp — 迁移 001（产品迁移器）：TV-DB-001~004 语义 + v1.2 裁决覆盖。
//
// 依据：DATABASE_SCHEMA v1.2 §2/§3/§6/§8（规范性 DDL）。
// 与向量集 1.0.0 的差异按 REVIEW_T05-001 §6（向量集 1.2.0 预期）执行：
//   TV-DB-001（修）：索引集含 idx_telemetry_values_message、不含
//     idx_telemetry_values_sensor_metric；sensors 复合主键。
//   TV-DB-003（修，OD-10）：实际重放迁移并断言闸门与对象数不变。
//   TV-DB-004：002 失败 → 回滚、user_version 保持 1、无残留表、报 db_write_failed。
#include <QtTest>

#include "TestDb.h"
#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/MigrationRunner.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

using namespace sio;

namespace {

QStringList sqliteObjects(QSqlDatabase db, const char* type)
{
    // 辅助函数有返回值：不得用 QVERIFY（裸 return），失败经 qFail 记录后继续
    QSqlQuery q(db);
    if (!q.prepare(QStringLiteral(
            "SELECT name FROM sqlite_master WHERE type = ? ORDER BY name"))) {
        QTest::qFail("sqliteObjects: prepare failed", __FILE__, __LINE__);
        return {};
    }
    q.addBindValue(type);
    if (!q.exec()) {
        QTest::qFail("sqliteObjects: exec failed", __FILE__, __LINE__);
        return {};
    }
    QStringList out;
    while (q.next())
        out << q.value(0).toString();
    return out;
}

int userVersion(QSqlDatabase db)
{
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA user_version")) || !q.next()) {
        QTest::qFail("userVersion: query failed", __FILE__, __LINE__);
        return -1;
    }
    return q.value(0).toInt();
}

} // namespace

class TestMigration : public QObject {
    Q_OBJECT

private slots:
    // TV-DB-001（v1.2 裁决覆盖）：空库初始化 → user_version=1、六表四索引、复合主键
    void tvdb001_init_from_empty();
    // PRAGMA 决策（TV-DB-002）：WAL/NORMAL/FK/busy_timeout——由 DatabaseManager 施加
    void tvdb002_pragmas();
    // TV-DB-003（OD-10 修正）：重复执行迁移 → 闸门跳过、对象数不变
    void tvdb003_gate_idempotent();
    // TV-DB-004：坏迁移（002）失败 → 回滚、版本保持、报 db_write_failed
    void tvdb004_failing_migration_rolls_back();
    // 迁移前备份（DATABASE_SCHEMA §6）
    void backup_created_before_migration();
    // 空库判定：不存在的文件按空库迁移；已迁移库重启走闸门
    void reopen_with_gate();
};

void TestMigration::tvdb001_init_from_empty()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());

    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlDatabase db = conn.value();

    QCOMPARE(userVersion(db), 1);

    const QStringList tables = sqliteObjects(db, "table");
    for (const char* expect : { "devices", "sensors", "telemetry_messages",
                                "telemetry_values", "device_events",
                                "command_history" }) {
        QVERIFY2(tables.contains(QLatin1String(expect)),
                 QStringLiteral("缺表 %1").arg(expect).toUtf8().constData());
    }
    const QStringList indexes = sqliteObjects(db, "index");
    // v1.2 索引集（REVIEW_T05-001 §6 TV-DB-001 修）：4 个，含
    // idx_telemetry_values_message，不含已废止的 idx_telemetry_values_sensor_metric
    for (const char* expect :
         { "idx_telemetry_messages_dev_recv", "idx_telemetry_values_message",
           "idx_device_events_dev_occurred", "idx_command_history_dev_created" }) {
        QVERIFY2(indexes.contains(QLatin1String(expect)),
                 QStringLiteral("缺索引 %1").arg(expect).toUtf8().constData());
    }
    QVERIFY2(!indexes.contains(QLatin1String("idx_telemetry_values_sensor_metric")),
             "已废止索引不得存在(ADR-0003 J16)");

    // sensors 复合主键（J15）：PK 列序 = [device_id, sensor_id]
    QSqlQuery pk(db);
    QVERIFY(pk.exec(QStringLiteral("PRAGMA table_info(sensors)")));
    QList<QString> pkCols;
    while (pk.next()) {
        if (pk.value("pk").toInt() > 0)
            pkCols << pk.value("name").toString();
    }
    QCOMPARE(pkCols.size(), 2);
    QCOMPARE(pkCols, QList<QString>({ QStringLiteral("device_id"),
                                      QStringLiteral("sensor_id") }));

    // telemetry_values 冗余 device_id + 复合外键（J15）
    QSqlQuery fk(db);
    QVERIFY(fk.exec(QStringLiteral("PRAGMA foreign_key_list(telemetry_values)")));
    bool sawComposite = false;
    while (fk.next()) {
        if (fk.value("table").toString() == QLatin1String("sensors"))
            sawComposite = true; // (device_id, sensor_id) → sensors（复合）
    }
    QVERIFY(sawComposite);
}

void TestMigration::tvdb002_pragmas()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlDatabase db = conn.value();

    QSqlQuery q(db);
    QVERIFY(q.exec(QStringLiteral("PRAGMA journal_mode")));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toString(), QLatin1String("wal"));
    QVERIFY(q.exec(QStringLiteral("PRAGMA synchronous")));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 1); // NORMAL
    QVERIFY(q.exec(QStringLiteral("PRAGMA foreign_keys")));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 1);
    QVERIFY(q.exec(QStringLiteral("PRAGMA busy_timeout")));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 5000);
}

void TestMigration::tvdb003_gate_idempotent()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlDatabase db = conn.value();
    const int objectsBefore = sqliteObjects(db, "table").size()
        + sqliteObjects(db, "index").size();

    // 实际重放（OD-10 修正：不再只读 user_version）
    auto r2 = t.migration.runToLatest();
    QVERIFY(r2.isOk());
    QVERIFY(r2.value().skippedByGate);
    QCOMPARE(r2.value().currentUserVersion, 1);

    const int objectsAfter = sqliteObjects(db, "table").size()
        + sqliteObjects(db, "index").size();
    QCOMPARE(objectsAfter, objectsBefore);
    QCOMPARE(userVersion(db), 1);
}

void TestMigration::tvdb004_failing_migration_rolls_back()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlDatabase db = conn.value();

    // 注入一条必失败的"迁移 002"（与向量 TV-DB-004 相同的坏 SQL），
    // 并把目标版本提到 2 → 产品迁移器必须：事务内执行、失败回滚、
    // user_version 保持 1、无残留表、报 db_write_failed（DATABASE_SCHEMA §6）。
    t.migration.setMigrationForTest(2, QStringLiteral(
        "CREATE TABLE broken_should_not_exist (id INTEGER PRIMARY KEY);"
        " INSERT INTO devices_not_exist VALUES (1);"));
    t.migration.setLatestForTest(2);
    auto r = t.migration.runToLatest();
    QVERIFY(!r.isOk());
    QCOMPARE(r.error().code(), 5002);
    QVERIFY(r.error().detail().contains(QStringLiteral("已回滚")));

    QCOMPARE(userVersion(db), 1);
    QVERIFY(!sqliteObjects(db, "table")
                 .contains(QLatin1String("broken_should_not_exist")));
}

void TestMigration::backup_created_before_migration()
{
    test::TestDb t;
    auto r = t.migration.runToLatest();
    QVERIFY(r.isOk());
    QVERIFY(r.value().migrated);
    QVERIFY(r.value().backupPath.has_value());
    QVERIFY(QFileInfo::exists(*r.value().backupPath));
    // 备份是合法 SQLite 文件（非空）
    QFileInfo info(*r.value().backupPath);
    QVERIFY(info.size() > 0);
}

void TestMigration::reopen_with_gate()
{
    // 同一路径二次构造 DatabaseManager（模拟应用重启）；TestDb 须保持存活，
    // 否则 QTemporaryDir 自动删除后 db2 打开的是新建的空库（语义已变）。
    test::TestDb t;
    QVERIFY(t.initMigrated());
    DatabaseManager db2(t.path("t.db"));
    MigrationRunner mig2(db2);
    auto r = mig2.runToLatest();
    QVERIFY(r.isOk());
    QVERIFY(r.value().skippedByGate);
    QCOMPARE(r.value().currentUserVersion, 1);
    db2.checkpointOnExit();
}

QTEST_MAIN(TestMigration)
#include "tst_migration.moc"
