// IngestStats.cpp — 见头文件。
#include "infrastructure/diagnostics/IngestStats.h"

namespace sio {

IngestStats& IngestStats::instance()
{
    static IngestStats stats;
    return stats;
}

void IngestStats::onReceived(qint64 nowMs, bool telemetry)
{
    if (m_firstReceiveUtcMs.load(std::memory_order_relaxed) == 0)
        m_firstReceiveUtcMs.store(nowMs, std::memory_order_relaxed);
    m_lastReceiveUtcMs.store(nowMs, std::memory_order_relaxed);
    m_received.fetch_add(1, std::memory_order_relaxed);
    if (telemetry)
        m_receivedTelemetry.fetch_add(1, std::memory_order_relaxed);
}

void IngestStats::onDroppedValidation()
{
    m_droppedValidation.fetch_add(1, std::memory_order_relaxed);
}

void IngestStats::onDroppedDuplicate()
{
    m_droppedDuplicate.fetch_add(1, std::memory_order_relaxed);
}

void IngestStats::onIngestOk(qint64 nowMs, quint64 rows)
{
    m_ingestedMessages.fetch_add(1, std::memory_order_relaxed);
    m_ingestedRows.fetch_add(rows, std::memory_order_relaxed);
    m_lastIngestOkUtcMs.store(nowMs, std::memory_order_relaxed);
    m_consecutiveFailures.store(0, std::memory_order_relaxed);
}

void IngestStats::onIngestFailed(qint64 nowMs)
{
    m_ingestFailed.fetch_add(1, std::memory_order_relaxed);
    m_consecutiveFailures.fetch_add(1, std::memory_order_relaxed);
    m_lastIngestFailUtcMs.store(nowMs, std::memory_order_relaxed);
}

IngestStatsSnapshot IngestStats::snapshot() const
{
    IngestStatsSnapshot s;
    s.received = m_received.load(std::memory_order_relaxed);
    s.receivedTelemetry = m_receivedTelemetry.load(std::memory_order_relaxed);
    s.droppedValidation = m_droppedValidation.load(std::memory_order_relaxed);
    s.droppedDuplicate = m_droppedDuplicate.load(std::memory_order_relaxed);
    s.ingestedMessages = m_ingestedMessages.load(std::memory_order_relaxed);
    s.ingestedRows = m_ingestedRows.load(std::memory_order_relaxed);
    s.ingestFailed = m_ingestFailed.load(std::memory_order_relaxed);
    s.consecutiveIngestFailures =
        m_consecutiveFailures.load(std::memory_order_relaxed);
    s.firstReceiveUtcMs = m_firstReceiveUtcMs.load(std::memory_order_relaxed);
    s.lastReceiveUtcMs = m_lastReceiveUtcMs.load(std::memory_order_relaxed);
    s.lastIngestOkUtcMs = m_lastIngestOkUtcMs.load(std::memory_order_relaxed);
    s.lastIngestFailUtcMs = m_lastIngestFailUtcMs.load(std::memory_order_relaxed);
    return s;
}

bool IngestStats::ingestStalled(qint64 nowMs, qint64 thresholdMs) const
{
    const IngestStatsSnapshot s = snapshot();
    if (s.received == 0 || thresholdMs <= 0)
        return false;
    const qint64 base = s.lastIngestOkUtcMs > 0 ? s.lastIngestOkUtcMs
                                                : s.firstReceiveUtcMs;
    return base > 0 && nowMs - base > thresholdMs;
}

bool IngestStats::receiveStarved(qint64 nowMs, qint64 thresholdMs) const
{
    const IngestStatsSnapshot s = snapshot();
    if (thresholdMs <= 0)
        return false;
    // 本进程从未收到消息：以「连接建立」判断由调用方负责（本探针不知道连接时刻），
    // 这里仅回答「最后一条消息距今是否超过阈值」。
    if (s.lastReceiveUtcMs == 0)
        return false;
    return nowMs - s.lastReceiveUtcMs > thresholdMs;
}

QString IngestStats::summary() const
{
    const IngestStatsSnapshot s = snapshot();
    return QStringLiteral("收 %1（遥测 %2）· 丢弃 %3（校验 %4 / 重复 %5）· 入库 %6 条/%7 行 · 失败 %8（连续 %9）")
        .arg(s.received)
        .arg(s.receivedTelemetry)
        .arg(s.droppedValidation + s.droppedDuplicate)
        .arg(s.droppedValidation)
        .arg(s.droppedDuplicate)
        .arg(s.ingestedMessages)
        .arg(s.ingestedRows)
        .arg(s.ingestFailed)
        .arg(s.consecutiveIngestFailures);
}

void IngestStats::reset()
{
    m_received.store(0);
    m_receivedTelemetry.store(0);
    m_droppedValidation.store(0);
    m_droppedDuplicate.store(0);
    m_ingestedMessages.store(0);
    m_ingestedRows.store(0);
    m_ingestFailed.store(0);
    m_consecutiveFailures.store(0);
    m_firstReceiveUtcMs.store(0);
    m_lastReceiveUtcMs.store(0);
    m_lastIngestOkUtcMs.store(0);
    m_lastIngestFailUtcMs.store(0);
}

} // namespace sio
