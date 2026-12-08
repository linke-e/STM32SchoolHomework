// tst_ingest_stats.cpp — CR-T03-7 判据：接收/丢弃/入库计数与「入库停滞」判定。
//
// 背景：2026-12-07 21:27 一次运行中程序「在线、已订阅、26 分钟零入库」，当时
// 无法区分「没收到 / 收到被丢弃 / 写库失败」。本测试锁定探针的计数与停滞语义，
// 使同类状态可在界面与日志中被识别：
//   - 计数单调累加、分类互不串扰（校验丢弃 / 幂等丢弃 / 入库失败 / 入库成功行数）；
//   - 从未收到消息 → 不判停滞（另有「已连接但收不到」告警，属连接层）；
//   - 收到消息但从未成功入库 → 以首条消息起算，超阈值判停滞（正是事故形态）；
//   - 任一次成功入库即清零连续失败；
//   - receiveStarved 需要本进程收到过消息才成立。
#include <QtTest>

#include "infrastructure/diagnostics/IngestStats.h"

using namespace sio;

namespace {
constexpr qint64 T0 = 1796647000000LL; // 2026-12-07T21:56 前后固定基准
}

class TestIngestStats : public QObject {
    Q_OBJECT
private slots:
    void init() { IngestStats::instance().reset(); }

    void counters_are_classified()
    {
        IngestStats& s = IngestStats::instance();
        s.onReceived(T0, true);
        s.onReceived(T0 + 1000, false);
        s.onDroppedValidation();
        s.onDroppedDuplicate();
        s.onIngestOk(T0 + 2000, 3); // 一条遥测 = 3 个指标行
        s.onIngestFailed(T0 + 3000);

        const IngestStatsSnapshot snap = s.snapshot();
        QCOMPARE(snap.received, quint64(2));
        QCOMPARE(snap.receivedTelemetry, quint64(1));
        QCOMPARE(snap.droppedValidation, quint64(1));
        QCOMPARE(snap.droppedDuplicate, quint64(1));
        QCOMPARE(snap.ingestedMessages, quint64(1));
        QCOMPARE(snap.ingestedRows, quint64(3));
        QCOMPARE(snap.ingestFailed, quint64(1));
        QCOMPARE(snap.consecutiveIngestFailures, quint64(1));
        QCOMPARE(snap.firstReceiveUtcMs, T0);
        QCOMPARE(snap.lastIngestOkUtcMs, T0 + 2000);
        QCOMPARE(snap.lastIngestFailUtcMs, T0 + 3000);
    }

    void stall_needs_received_messages()
    {
        IngestStats& s = IngestStats::instance();
        // 一条都没收到 → 不判「入库停滞」（该状态由连接层「无投递」告警覆盖）
        QVERIFY(!s.ingestStalled(T0 + 3600000, 120000));
        QVERIFY(!s.receiveStarved(T0 + 3600000, 180000));
    }

    void stall_detected_when_received_but_never_ingested()
    {
        IngestStats& s = IngestStats::instance();
        // 事故形态：消息持续到达，但一条也没入库（写入失败/全部被丢）
        s.onReceived(T0, true);
        s.onReceived(T0 + 30000, true);
        QVERIFY(!s.ingestStalled(T0 + 60000, 120000)); // 阈值内不告警
        QVERIFY(s.ingestStalled(T0 + 130000, 120000));  // 超过 2 分钟 → 停滞
    }

    void success_clears_stall_and_failures()
    {
        IngestStats& s = IngestStats::instance();
        s.onReceived(T0, true);
        s.onIngestFailed(T0 + 1000);
        s.onIngestFailed(T0 + 2000);
        QVERIFY(s.ingestStalled(T0 + 200000, 120000));
        s.onIngestOk(T0 + 200000, 2);
        QVERIFY(!s.ingestStalled(T0 + 210000, 120000));
        QCOMPARE(s.snapshot().consecutiveIngestFailures, quint64(0));
        QCOMPARE(s.snapshot().ingestFailed, quint64(2)); // 累计值不清零
    }

    void receive_starved_after_quiet_period()
    {
        IngestStats& s = IngestStats::instance();
        s.onReceived(T0, true);
        QVERIFY(!s.receiveStarved(T0 + 60000, 180000));
        QVERIFY(s.receiveStarved(T0 + 181000, 180000));
    }

    void summary_reports_all_classes()
    {
        IngestStats& s = IngestStats::instance();
        s.onReceived(T0, true);
        s.onDroppedValidation();
        s.onIngestOk(T0, 1);
        const QString text = s.summary();
        QVERIFY2(text.contains(QStringLiteral("收 1")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("入库 1 条/1 行")), qPrintable(text));
    }
};

QTEST_MAIN(TestIngestStats)
#include "tst_ingest_stats.moc"
