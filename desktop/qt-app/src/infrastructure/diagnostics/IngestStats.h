// IngestStats.h — 接收→入库计数探针（CR-T03-7，「看起来在线、实际不存数据」可见化）。
//
// 背景：2026-12-07 21:27 一次运行中，程序与 Broker 均显示在线、订阅正常，
// 但 26 分钟零入库；当时既没有「收到多少」也没有「丢了多少/入库失败多少」的
// 观测点，无法区分「没收到 / 收到了被丢弃 / 写库失败」。本探针在接收管线与
// 持久化结果处累加计数，供界面显示与日志取证（进程级单例，零配置）。
//
// 语义（每次快照均为独立原子读，允许并发更新下的近似一致）：
//   received             —— 进入 onMessage 的 MQTT 消息条数（订阅主题命中）
//   receivedTelemetry    —— 其中 type=telemetry 的条数
//   droppedValidation    —— 八步校验未通过而丢弃的条数
//   droppedDuplicate     —— message_id 幂等跳过（QoS1 重投/重复发布）条数
//   ingestedMessages     —— 完整持久化成功的消息条数
//   ingestedRows         —— 成功写入的数据行数（遥测指标行；status/event/response 计 1）
//   ingestFailed         —— 持久化失败（整条事务回滚）次数
//   consecutiveIngestFailures —— 连续失败次数（任一成功清零）
//   lastReceiveUtcMs / lastIngestOkUtcMs / lastIngestFailUtcMs / firstReceiveUtcMs
//
// 线程约束：可从任意线程调用（内部 std::atomic）；snapshot() 不做加锁。
#ifndef SIO_INFRA_DIAGNOSTICS_INGESTSTATS_H
#define SIO_INFRA_DIAGNOSTICS_INGESTSTATS_H

#include <QString>
#include <QtGlobal>

#include <atomic>

namespace sio {

struct IngestStatsSnapshot {
    quint64 received = 0;
    quint64 receivedTelemetry = 0;
    quint64 droppedValidation = 0;
    quint64 droppedDuplicate = 0;
    quint64 ingestedMessages = 0;
    quint64 ingestedRows = 0;
    quint64 ingestFailed = 0;
    quint64 consecutiveIngestFailures = 0;
    qint64 firstReceiveUtcMs = 0;
    qint64 lastReceiveUtcMs = 0;
    qint64 lastIngestOkUtcMs = 0;
    qint64 lastIngestFailUtcMs = 0;
};

class IngestStats {
public:
    static IngestStats& instance();

    // 收到一条消息（进 onMessage 即计，先于校验）。
    void onReceived(qint64 nowMs, bool telemetry);
    void onDroppedValidation();
    void onDroppedDuplicate();
    // 一条消息成功入库；rows = 该消息写入的数据行数。
    void onIngestOk(qint64 nowMs, quint64 rows = 1);
    void onIngestFailed(qint64 nowMs);

    IngestStatsSnapshot snapshot() const;

    // 「收到过消息，但超过 thresholdMs 没有一次成功入库」——入库停滞。
    // 从未成功时以首条消息时刻起算；从未收到消息则不算停滞（另判「无投递」）。
    bool ingestStalled(qint64 nowMs, qint64 thresholdMs) const;
    // 「已连接但超过 thresholdMs 没有收到任何消息」——订阅/路由侧可疑。
    bool receiveStarved(qint64 nowMs, qint64 thresholdMs) const;

    // 供日志/界面使用的一行摘要（不含时间语义，纯计数）。
    QString summary() const;

    // 测试用：清零。
    void reset();

    IngestStats(const IngestStats&) = delete;
    IngestStats& operator=(const IngestStats&) = delete;

private:
    IngestStats() = default;

    std::atomic<quint64> m_received{ 0 };
    std::atomic<quint64> m_receivedTelemetry{ 0 };
    std::atomic<quint64> m_droppedValidation{ 0 };
    std::atomic<quint64> m_droppedDuplicate{ 0 };
    std::atomic<quint64> m_ingestedMessages{ 0 };
    std::atomic<quint64> m_ingestedRows{ 0 };
    std::atomic<quint64> m_ingestFailed{ 0 };
    std::atomic<quint64> m_consecutiveFailures{ 0 };
    std::atomic<qint64> m_firstReceiveUtcMs{ 0 };
    std::atomic<qint64> m_lastReceiveUtcMs{ 0 };
    std::atomic<qint64> m_lastIngestOkUtcMs{ 0 };
    std::atomic<qint64> m_lastIngestFailUtcMs{ 0 };
};

} // namespace sio

#endif // SIO_INFRA_DIAGNOSTICS_INGESTSTATS_H
