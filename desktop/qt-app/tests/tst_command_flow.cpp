// tst_command_flow.cpp — 命令生命周期：CommandBook（超时驱动）+ CommandRepository
// （五态持久化 + 迟到响应追加 + 启动恢复）。
// 依据：INTERFACE_CONTRACTS v1.2「命令生命周期」、DATABASE_SCHEMA §4.4、
// TV-CMD-015~018 语义。
#include <QtTest>

#include <QSqlDatabase>
#include <QSqlQuery>

#include "TestDb.h"
#include "infrastructure/database/CommandRepository.h"
#include "infrastructure/mqtt/CommandBook.h"

using namespace sio;

namespace {
constexpr qint64 T0 = 1795750000000LL;

CommandRequest makeReq(const QString& cmdId, const QString& dev = "stm32_001")
{
    CommandRequest r;
    r.commandId = cmdId;
    r.deviceId = dev;
    r.command = QStringLiteral("set_sampling_interval");
    QVariantMap p;
    p.insert(QStringLiteral("interval_ms"), 5000);
    r.parameters = p;
    return r;
}
} // namespace

class TestCommandFlow : public QObject {
    Q_OBJECT

private slots:
    // TV-CMD-015：publish→pending→response(3000ms)→success
    void normal_success_path();
    // TV-CMD-016：超时后 response 到达 → 终态保持 timeout，迟到记录
    void late_response_keeps_timeout();
    // 本地超时：Book.expire 生成 timeout/1006 合成响应并移出 pending
    void local_timeout_produces_synthetic_response();
    // TV-CMD-018：无法关联的 response 仅记录（不迁移任何状态）
    void orphan_response_recorded_only();
    // 迟到响应追加为 JSON 数组
    void append_late_response_json_array();
    // 启动恢复：遗留 pending 全部置 timeout
    void startup_recovers_stale_pending();
    // completePending 幂等性：首个 response 后第二次返回 false
    void complete_is_one_shot();
};

void TestCommandFlow::normal_success_path()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    CommandRepository repo(t.db, QStringLiteral("test"));
    CommandBook book;

    QVERIFY(repo.insertPending(makeReq("cmd-A"), "{}", T0).isOk());
    book.start(makeReq("cmd-A"), "msg-a", T0);

    auto done = repo.completePending(QStringLiteral("cmd-A"),
                                     QStringLiteral("success"),
                                     QStringLiteral("{\"result\":\"success\"}"),
                                     T0 + 3000);
    QVERIFY(done.isOk());
    QVERIFY(done.value());
    book.remove(QStringLiteral("cmd-A"));

    auto row = repo.find(QStringLiteral("cmd-A"));
    QVERIFY(row.isOk() && row.value().has_value());
    QCOMPARE(row.value()->status, QLatin1String("success"));
    QVERIFY(row.value()->completedAtUtcMs.has_value());
    QCOMPARE(*row.value()->completedAtUtcMs, T0 + 3000);
    QCOMPARE(row.value()->responseJson, QLatin1String("{\"result\":\"success\"}"));
}

void TestCommandFlow::late_response_keeps_timeout()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    CommandRepository repo(t.db, QStringLiteral("test"));
    CommandBook book;

    QVERIFY(repo.insertPending(makeReq("cmd-B"), "{}", T0).isOk());
    book.start(makeReq("cmd-B"), "msg-b", T0);

    // 本地超时（5000ms 后）
    auto hits = book.expire(T0 + 5001, 5000);
    QCOMPARE(hits.size(), size_t(1));
    QCOMPARE(hits.front().response.result, QLatin1String("timeout"));
    QCOMPARE(hits.front().response.errorCode, 1006);
    QVERIFY(repo.markTimeout(QStringLiteral("cmd-B"), T0 + 5001).isOk());

    // 迟到 success（6000ms 到达）
    auto late = repo.completePending(QStringLiteral("cmd-B"),
                                     QStringLiteral("success"), "{}",
                                     T0 + 6000);
    QVERIFY(late.isOk());
    QVERIFY(!late.value()); // 不再是 pending → 拒绝迁移
    QVERIFY(repo.appendLateResponse(QStringLiteral("cmd-B"),
                                    QStringLiteral("{\"result\":\"success\"}"))
                .isOk());

    auto row = repo.find(QStringLiteral("cmd-B"));
    QVERIFY(row.isOk() && row.value().has_value());
    QCOMPARE(row.value()->status, QLatin1String("timeout")); // 终态保持
    // 迟到响应首条直接写入（超时态的 response_json 为 NULL）
    QCOMPARE(row.value()->responseJson,
             QLatin1String("{\"result\":\"success\"}"));
}

void TestCommandFlow::local_timeout_produces_synthetic_response()
{
    CommandBook book;
    book.start(makeReq("cmd-C"), "msg-c", T0);
    book.start(makeReq("cmd-D", "stm32_002"), "msg-d", T0 + 1000);

    // 未到期：无命中
    QVERIFY(book.expire(T0 + 4999, 5000).empty());
    // 到期扫描（> 5000ms 严格大于）
    auto hits = book.expire(T0 + 5001, 5000);
    QCOMPARE(hits.size(), size_t(1));
    QCOMPARE(hits.front().commandId, QLatin1String("cmd-C"));
    QCOMPARE(hits.front().deviceId, QLatin1String("stm32_001"));
    // 第二条尚未到期
    QVERIFY(book.expire(T0 + 5001, 5000).empty());
    auto hits2 = book.expire(T0 + 6001, 5000);
    QCOMPARE(hits2.size(), size_t(1));
    QCOMPARE(hits2.front().commandId, QLatin1String("cmd-D"));
    QVERIFY(book.pendingCount(QStringLiteral("stm32_001")) == 0);
    QVERIFY(book.pendingCount(QStringLiteral("stm32_002")) == 0);
}

void TestCommandFlow::orphan_response_recorded_only()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    CommandRepository repo(t.db, QStringLiteral("test"));
    // 库中无该命令 → find 为空 → worker 只记日志（此处验证仓储层判定依据）
    auto row = repo.find(QStringLiteral("cmd-orphan"));
    QVERIFY(row.isOk());
    QVERIFY(!row.value().has_value());
    // 不应存在任何状态迁移
    auto conn = t.db.connection(QStringLiteral("test"));
    QVERIFY(conn.isOk());
    QSqlQuery q(conn.value());
    QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*) FROM command_history")));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 0);
}

void TestCommandFlow::append_late_response_json_array()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    CommandRepository repo(t.db, QStringLiteral("test"));
    QVERIFY(repo.insertPending(makeReq("cmd-E"), "{}", T0).isOk());
    QVERIFY(repo.completePending(QStringLiteral("cmd-E"),
                                 QStringLiteral("rejected"),
                                 QStringLiteral("{\"result\":\"rejected\"}"),
                                 T0 + 100)
                .isOk());
    QVERIFY(repo.appendLateResponse(QStringLiteral("cmd-E"),
                                    QStringLiteral("{\"result\":\"rejected\"}"))
                .isOk());
    auto row = repo.find(QStringLiteral("cmd-E"));
    QVERIFY(row.isOk() && row.value().has_value());
    QVERIFY(row.value()->responseJson.startsWith(QLatin1String("[")));
    QCOMPARE(row.value()->status, QLatin1String("rejected")); // 不改终态
}

void TestCommandFlow::startup_recovers_stale_pending()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    CommandRepository repo(t.db, QStringLiteral("test"));
    QVERIFY(repo.insertPending(makeReq("cmd-F1"), "{}", T0).isOk());
    QVERIFY(repo.insertPending(makeReq("cmd-F2"), "{}", T0).isOk());
    QVERIFY(repo.insertPending(makeReq("cmd-F3"), "{}", T0).isOk());
    QVERIFY(repo.completePending(QStringLiteral("cmd-F3"),
                                 QStringLiteral("success"), "{}", T0 + 10)
                .isOk());

    auto n = repo.timeoutAllPending(T0 + 9999);
    QVERIFY(n.isOk());
    QCOMPARE(n.value(), 2); // 仅 pending 两条

    auto r1 = repo.find(QStringLiteral("cmd-F1"));
    QCOMPARE(r1.value()->status, QLatin1String("timeout"));
    auto r3 = repo.find(QStringLiteral("cmd-F3"));
    QCOMPARE(r3.value()->status, QLatin1String("success")); // 终态不动
}

void TestCommandFlow::complete_is_one_shot()
{
    test::TestDb t;
    QVERIFY(t.initMigrated());
    CommandRepository repo(t.db, QStringLiteral("test"));
    QVERIFY(repo.insertPending(makeReq("cmd-G"), "{}", T0).isOk());
    auto first = repo.completePending(QStringLiteral("cmd-G"),
                                      QStringLiteral("error"), "{}", T0 + 100);
    QVERIFY(first.value());
    auto second = repo.completePending(QStringLiteral("cmd-G"),
                                       QStringLiteral("success"), "{}", T0 + 200);
    QVERIFY(!second.value());
    auto row = repo.find(QStringLiteral("cmd-G"));
    QCOMPARE(row.value()->status, QLatin1String("error")); // 首个终态保留
}

QTEST_MAIN(TestCommandFlow)
#include "tst_command_flow.moc"
