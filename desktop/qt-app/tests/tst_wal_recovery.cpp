// tst_wal_recovery.cpp — WAL + 异常退出恢复（风险 R5 / TEST_PLAN SQLite 场景）。
//
// 方法（进程级 SIMULATED）：
//   子进程模式（--wal-child）：打开 WAL 库、循环"事务提交 + stdout 打点"；
//   父进程：QProcess 启动子进程，等提交打点达到阈值后 kill()（模拟异常退出），
//   重开库断言：integrity_check ok、foreign_key_check 空、已提交前缀完好
//   （行数 ≥ 最后打点）、journal_mode 仍为 wal、库可继续写。
// OS 崩溃/断电级场景仍属 HARDWARE/Soak（NOT_RUN，见交付报告 R5 状态）。
#include <QtTest>

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/MigrationRunner.h"

#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QCoreApplication>
#include <QSqlError>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QVariant>

using namespace sio;

namespace {
int childMain(const QString& dbPath)
{
    DatabaseManager db(dbPath);
    MigrationRunner mig(db);
    auto r = mig.runToLatest();
    if (!r.isOk())
        return 3;
    auto conn = db.connection(QStringLiteral("child"));
    if (!conn.isOk())
        return 3;
    QSqlDatabase c = conn.value();
    { // FK 前置：注册设备 d
        QSqlQuery dev(c);
        if (!dev.exec(QStringLiteral(
                "INSERT OR IGNORE INTO devices (device_id, display_name, status,"
                " created_at_utc_ms, updated_at_utc_ms)"
                " VALUES ('d','d','unknown',0,0)")))
            return 3;
    }
    QSqlQuery q(c);
    if (!q.prepare(QStringLiteral(
            "INSERT INTO device_events (device_id, event_type, severity, message,"
            " occurred_at_utc_ms) VALUES ('d','mqtt_connected','info','m',?)")))
        return 3;
    for (int i = 0; i < 1000000; ++i) {
        DbTxn txn(c);
        if (!txn.begin())
            return 3;
        q.addBindValue(QVariant::fromValue(qint64(i)));
        if (!q.exec())
            return 3;
        if (!txn.commit())
            return 3;
        // 打点：每行提交后输出（无缓冲）
        fprintf(stdout, "COMMIT %d\n", i);
        fflush(stdout);
        QThread::msleep(5);
    }
    return 0;
}

QSqlDatabase freshOpen(const QString& path)
{
    QSqlDatabase db = QSqlDatabase::addDatabase(
        QStringLiteral("QSQLITE"),
        QStringLiteral("parent-%1").arg(quintptr(QThread::currentThreadId())));
    db.setDatabaseName(path);
    if (!db.open())
        QTest::qFail(db.lastError().databaseText().toUtf8().constData(),
                     __FILE__, __LINE__);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA foreign_keys=ON")))
        QTest::qFail("foreign_keys pragma failed", __FILE__, __LINE__);
    if (!q.exec(QStringLiteral("PRAGMA busy_timeout=5000")))
        QTest::qFail("busy_timeout pragma failed", __FILE__, __LINE__);
    return db;
}
} // namespace

class TestWalRecovery : public QObject {
    Q_OBJECT

private slots:
    void kill_during_write_recovers();
};

void TestWalRecovery::kill_during_write_recovers()
{
    QTemporaryDir dir;
    const QString dbPath = dir.filePath(QStringLiteral("wal.db"));

    QProcess child;
    child.setProgram(QCoreApplication::applicationFilePath());
    child.setArguments({ QStringLiteral("--wal-child"), dbPath });
    child.setProcessChannelMode(QProcess::SeparateChannels);
    child.start();
    QVERIFY2(child.waitForStarted(5000), "cannot start child");

    // 等待子进程提交 ≥ 30 条（每条约 5ms）
    int lastCommit = -1;
    QElapsedTimer timer;
    timer.start();
    while (lastCommit < 30 && timer.elapsed() < 30000) {
        child.waitForReadyRead(200);
        while (child.canReadLine()) {
            const QString line = QString::fromUtf8(child.readLine()).trimmed();
            if (line.startsWith(QLatin1String("COMMIT ")))
                lastCommit = line.mid(7).toInt();
        }
    }
    child.kill();
    QVERIFY(child.waitForFinished(5000));
    QVERIFY2(lastCommit >= 5, qPrintable(QStringLiteral(
        "子进程未积累足够提交（lastCommit=%1）").arg(lastCommit)));
    qDebug() << "killed child after" << lastCommit << "commits";

    // ---- 恢复验证 ----
    QSqlDatabase db = freshOpen(dbPath);
    QSqlQuery integ(db);
    QVERIFY(integ.exec(QStringLiteral("PRAGMA integrity_check")));
    QVERIFY(integ.next());
    QCOMPARE(integ.value(0).toString(), QLatin1String("ok"));
    QSqlQuery fk(db);
    QVERIFY(fk.exec(QStringLiteral("PRAGMA foreign_key_check")));
    QVERIFY(!fk.next()); // 空 = 无违反
    QSqlQuery jm(db);
    QVERIFY(jm.exec(QStringLiteral("PRAGMA journal_mode")));
    QVERIFY(jm.next());
    QCOMPARE(jm.value(0).toString(), QLatin1String("wal"));

    // 已提交前缀完好：行数 ≥ 最后打点（子进程打点后可能有未flush的多提交）
    QSqlQuery count(db);
    QVERIFY(count.exec(QStringLiteral("SELECT COUNT(*) FROM device_events")));
    QVERIFY(count.next());
    const int rows = count.value(0).toInt();
    QVERIFY2(rows >= lastCommit,
             qPrintable(QStringLiteral("rows=%1 < lastCommit=%2").arg(rows).arg(lastCommit)));
    qDebug() << "rows after recovery:" << rows;

    // 恢复后可继续写
    QSqlQuery ins(db);
    QVERIFY(ins.prepare(QStringLiteral(
        "INSERT INTO device_events (device_id, event_type, severity, message,"
        " occurred_at_utc_ms) VALUES ('d','mqtt_connected','info','post-recovery',1)")));
    QVERIFY(ins.exec());
    db.close();
    QSqlDatabase::removeDatabase(db.connectionName());
}

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv); // applicationFilePath 需要事件类对象
    // 子进程模式
    if (argc >= 3 && QByteArray(argv[1]) == QByteArrayLiteral("--wal-child"))
        return childMain(QString::fromUtf8(argv[2]));
    TestWalRecovery test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_wal_recovery.moc"
