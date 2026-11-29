// Hygiene.h — 接收侧幂等去重、限频与序列间隙跟踪（均有界内存）。
//
// 幂等范围（MQTT_PROTOCOL v1.2 §10，冻结）：
//   - telemetry / event / response 按 message_id 幂等；
//   - status 不做 message_id 去重（遗嘱 message_id 会话内固定；最后到达者为准）。
//
// 存储边界：CleanSession=true 保证不跨会话重投（MQTT §1），因此去重状态只需
// 会话内存活即可；device_events 表结构冻结无 message_id 列，故 event/response
// 的去重为进程内存态（有界 LRU），telemetry 另有数据库主键兜底（持久幂等）。
#ifndef SIO_INFRA_PROTOCOL_HYGIENE_H
#define SIO_INFRA_PROTOCOL_HYGIENE_H

#include <QHash>
#include <QSet>
#include <QString>
#include <QtGlobal>

#include <deque>

namespace sio {

// message_id 幂等（device 内作用域；同 device 同 id 再次到达 = 重复）。
class MessageIdDedup {
public:
    explicit MessageIdDedup(int capacity = 8192)
        : m_capacity(qMax(64, capacity))
    {}
    // 返回 true = 首次到达（应处理）；false = 重复（跳过并计数）。
    bool firstTime(const QString& deviceId, const QString& messageId)
    {
        const QString k = deviceId + QLatin1Char('\x1F') + messageId;
        if (m_set.contains(k)) {
            ++m_duplicates;
            touch(k);
            return false;
        }
        m_order.push_back(k);
        m_set.insert(k);
        if (m_order.size() > m_capacity) {
            m_set.remove(m_order.front());
            m_order.pop_front();
        }
        return true;
    }
    quint64 duplicates() const { return m_duplicates; }
    // 容量有界（构造参数钳制 ≥64），size_t→int 显式窄化安全（C4267 告警清理）
    int size() const { return static_cast<int>(m_order.size()); }

private:
    void touch(const QString& k)
    {
        // 命中移到队尾（LRU）
        for (auto it = m_order.begin(); it != m_order.end(); ++it) {
            if (*it == k) {
                m_order.erase(it);
                m_order.push_back(k);
                return;
            }
        }
    }
    int m_capacity;
    QSet<QString> m_set;
    std::deque<QString> m_order;
    quint64 m_duplicates = 0;
};

// 通用滑窗限频：同一 key 距上次放行不足 windowMs 的新触发被抑制。
// 用途：Qt 自建 sensor_error 事件（同一 device+sensor 60 秒最多 1 条，DB §4.3）。
class RateLimiter {
public:
    explicit RateLimiter(qint64 windowMs = 60000) : m_windowMs(windowMs) {}
    bool allow(const QString& key, qint64 nowMs)
    {
        auto it = m_last.find(key);
        if (it != m_last.end() && nowMs - it.value() < m_windowMs)
            return false; // 距上次不足窗口，抑制
        m_last.insert(key, nowMs);
        return true;
    }
    void reset(const QString& key) { m_last.remove(key); }
    qint64 windowMs() const { return m_windowMs; }

private:
    qint64 m_windowMs;
    QHash<QString, qint64> m_last;
};

// 遥测业务序列（uint32 回绕）丢失检测统计（UART §2.1 / DB §4.2：只统计，不插补）。
class SequenceTracker {
public:
    struct SampleOutcome {
        bool firstSeen = false;
        quint32 gap = 0;        // 相对上一序列的跳号数（0 = 连续）
        bool duplicate = false; // 与上一序列相同（不同 message_id 的同序列）
    };
    SampleOutcome sample(const QString& deviceId, quint32 seq)
    {
        SampleOutcome out;
        auto it = m_last.find(deviceId);
        if (it == m_last.end()) {
            out.firstSeen = true;
            m_last.insert(deviceId, seq);
            return out;
        }
        if (seq == it.value()) {
            out.duplicate = true;
            ++m_duplicates;
            return out;
        }
        // uint32 回绕安全差值
        const quint32 diff = seq - it.value();
        out.gap = diff - 1;
        m_gaps += out.gap;
        it.value() = seq;
        return out;
    }
    quint64 totalGaps() const { return m_gaps; }
    quint64 duplicates() const { return m_duplicates; }

private:
    QHash<QString, quint32> m_last;
    quint64 m_gaps = 0;
    quint64 m_duplicates = 0;
};

} // namespace sio

#endif // SIO_INFRA_PROTOCOL_HYGIENE_H
