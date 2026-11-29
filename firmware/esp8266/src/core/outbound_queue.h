#pragma once
// ============================================================================
// outbound_queue.h — 出站队列（ADR-0004，Proposed）。
//
// 深度 8、条目预算 1280 B；三类策略：
//   - status（快照类）：合并——队列中至多 1 条，新值原地替换（新 envelope、
//     新 message_id），计数 tx_dropped_status_replaced；
//   - response/event（关键类）：满载丢新 + 计数；telemetry 至多占
//     GW_TXQ_TELEMETRY_SLOTS(6) 槽，保留 ≥2 槽给关键类；
//   - telemetry（流类）：满且无空槽 → 淘汰最旧 telemetry 后入队；无 telemetry
//     可淘汰 → 丢新 + 计数。
// 发布与放弃（ADR-0004 §3.2）：已连接逐条 FIFO 发布；publish 失败回队首，
// 同一循环不重试；累计失败 ≥GW_PUB_MAX_ATTEMPTS 或年龄 >GW_PUB_MAX_AGE_MS
// → 放弃 + publish_failed 事件（限频）。未连接不尝试、不老化。
// 超预算消息构造即拒（tx_dropped_oversize）。
// ============================================================================
#include "gw_types.h"
#include "gw_config.h"

namespace gw {

enum QClass : uint8_t {
    QC_STATUS = 0,
    QC_RESPONSE,
    QC_EVENT,
    QC_TELEMETRY,
};

// event_meta 哨兵：非 event 条目 / 未携带类型（A1 置换只匹配 QC_EVENT+注册 id）
static const uint8_t EVENT_META_NONE = 0xFF;

struct TxQueueCounters {
    uint32_t tx_dropped_telemetry;
    uint32_t tx_dropped_event;
    uint32_t tx_dropped_response;
    uint32_t tx_dropped_status;            // A2：满载且无既有 status → 真实丢失
    uint32_t tx_dropped_status_replaced;   // 快照类被替换的旧 status 数（非丢失）
    uint32_t tx_recovered_replaces_lost;   // A1：recovered 置换排队中的 lost
    uint32_t tx_dropped_oversize;
    uint32_t tx_publish_failed_exhausted;
    uint32_t tx_published;
    void reset() {
        tx_dropped_telemetry = tx_dropped_event = tx_dropped_response = 0;
        tx_dropped_status = tx_dropped_status_replaced = 0;
        tx_recovered_replaces_lost = tx_dropped_oversize = 0;
        tx_publish_failed_exhausted = tx_published = 0;
    }
};

class OutboundQueue {
public:
    OutboundQueue();

    void reset();

    // 入队（按 ADR-0004 策略）。event_meta 仅 QC_EVENT 有效（事件类型 id，
    // 供 A1 recovered 置换定位）。返回是否入队成功（false=满载丢弃/超预算）。
    bool push(QClass cls, const char* payload, uint16_t len, uint32_t now_ms,
              uint8_t event_meta = EVENT_META_NONE);

    // 槽内直拼装 API（零拷贝路径；单线程主循环专用，begin 与 commit/abort 之间
    // 不得进行其他队列操作）。策略在 begin 时判定（丢弃已计数）。
    // 返回槽缓冲指针（容量 GW_TXQ_ENTRY_CAP）；NULL=被策略丢弃（不得 commit）。
    char* push_begin(QClass cls, uint32_t now_ms, uint8_t event_meta = EVENT_META_NONE);
    bool push_commit(uint16_t total_len); // 返回 false=超预算（槽被回滚）
    void push_abort();                    // 释放已获取槽（构造失败时）

    // A1（ADR-0004 §11）：成对恢复事件置换。定位队列中 event_meta ==
    // lost_event_type 的 QC_EVENT 条目并以新 envelope 原地置换（同类置换、
    // 保留 FIFO 位置、不计丢失、计数 tx_recovered_replaces_lost）。
    // 返回槽缓冲指针；NULL = 无该 lost 条目（调用方回退 push/push_begin）。
    // abort 无损放弃（lost 条目保持原样）。
    char* replace_event_begin(uint8_t lost_event_type);
    bool replace_event_commit(uint16_t total_len, uint8_t recovered_event_type);
    void replace_event_abort();

    // 队首访问（发布循环）；无条目返回 NULL。
    struct Entry {
        QClass cls;
        uint16_t len;
        uint32_t enq_ms;
        uint8_t attempts;
        const char* payload; // 指向内部缓冲
    };
    const Entry* head() const;
    void pop_head();
    void mark_head_attempt();

    uint16_t count() const { return count_; }
    bool empty() const { return count_ == 0; }
    bool full() const { return count_ >= GW_TXQ_DEPTH; }

    // 堆水位闸门（ADR-0004 §3.3）：应急态 telemetry 一律丢新。
    void set_heap_emergency(bool on) { heap_emergency_ = on; }

    TxQueueCounters counters;

private:
    struct Slot {
        uint8_t cls;
        uint8_t event_meta; // QC_EVENT：EventTypeId（A1 置换定位用）
        uint16_t len;
        uint32_t enq_ms;
        uint8_t attempts;
        char buf[GW_TXQ_ENTRY_CAP];
    };
    Slot slots_[GW_TXQ_DEPTH];
    uint8_t head_;   // 最旧条目下标
    uint16_t count_;
    bool heap_emergency_;

    uint8_t next_index(uint8_t i) const { return (uint8_t)((i + 1) % GW_TXQ_DEPTH); }
    Slot* at(uint8_t i) { return &slots_[i]; }
    uint8_t telemetry_count() const;
    int8_t find_oldest_telemetry() const; // 相对 head 的序，返回绝对下标；无则 -1
    bool acquire_slot(QClass cls, uint32_t now_ms, uint8_t event_meta); // 策略判定 + 占位
    bool slot_acquired_;
    bool slot_is_replace_; // 已占位槽 = A1 置换（commit 不加 count）
    uint8_t acquired_index_;
};

} // namespace gw
