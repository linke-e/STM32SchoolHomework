// ============================================================================
// outbound_queue.cpp — ADR-0004 策略实现（Accepted 有修正 A1–A3，见 §11；
// 策略为单点模块）。
//
// A1：成对恢复事件置换——*_recovered 入队时若其成对 *_lost 正在队列中，原地
//     置换该条目（同类置换、保留 FIFO 位置、不计丢失、计
//     tx_recovered_replaces_lost）；不在队列时按现行关键类丢新。
// A2：满载且无既有 status 条目时，新 status 被丢弃计入 tx_dropped_status
//     （真实丢失）；tx_dropped_status_replaced 仅计真正的合并替换。
// A3：M3 硬件实测门（H-12），无代码改动。
// ============================================================================
#include "outbound_queue.h"

namespace gw {

OutboundQueue::OutboundQueue() {
    head_ = 0;
    count_ = 0;
    heap_emergency_ = false;
    slot_acquired_ = false;
    slot_is_replace_ = false;
    acquired_index_ = 0;
    counters.reset();
}

void OutboundQueue::reset() {
    head_ = 0;
    count_ = 0;
    heap_emergency_ = false;
    slot_acquired_ = false;
    slot_is_replace_ = false;
    counters.reset();
}

uint8_t OutboundQueue::telemetry_count() const {
    uint8_t n = 0;
    uint8_t i = head_;
    for (uint8_t k = 0; k < count_; ++k) {
        if (slots_[i].cls == QC_TELEMETRY) ++n;
        i = (uint8_t)((i + 1) % GW_TXQ_DEPTH);
    }
    return n;
}

int8_t OutboundQueue::find_oldest_telemetry() const {
    // 队列按 head..head+count 序，首个命中的 telemetry 即最旧
    uint8_t i = head_;
    for (uint8_t k = 0; k < count_; ++k) {
        if (slots_[i].cls == QC_TELEMETRY) return (int8_t)i;
        i = (uint8_t)((i + 1) % GW_TXQ_DEPTH);
    }
    return -1;
}

// ---- 策略判定 + 尾部槽占位（push 与 push_begin 共用）-----------------------
bool OutboundQueue::acquire_slot(QClass cls, uint32_t now_ms, uint8_t event_meta) {
    slot_acquired_ = false;
    slot_is_replace_ = false;
    bool full = (count_ >= GW_TXQ_DEPTH);
    if (cls == QC_TELEMETRY) {
        // 流类（ADR-0004 §3.1）：满载或达 telemetry 槽上限 → 淘汰最旧 telemetry；
        // 无可淘汰 → 丢新；堆应急态 → 一律丢新（不再淘汰任何条目）。
        bool needs_evict = full || telemetry_count() >= GW_TXQ_TELEMETRY_SLOTS;
        if (heap_emergency_ && needs_evict) {
            counters.tx_dropped_telemetry++;
            return false;
        }
        if (needs_evict) {
            int8_t victim = find_oldest_telemetry();
            if (victim < 0) {
                // 队列被关键类占满：丢新，不挤占关键类
                counters.tx_dropped_telemetry++;
                return false;
            }
            uint8_t prev = (uint8_t)victim;
            uint8_t cur = (uint8_t)((victim + 1) % GW_TXQ_DEPTH);
            uint8_t tail = (uint8_t)((head_ + count_) % GW_TXQ_DEPTH);
            while (cur != tail) {
                slots_[prev] = slots_[cur];
                prev = cur;
                cur = (uint8_t)((cur + 1) % GW_TXQ_DEPTH);
            }
            count_--;
            counters.tx_dropped_telemetry++;
        }
    } else {
        // 关键类（response/event）与快照类：满载丢新（A2：status 丢失计
        // tx_dropped_status；替换语义的计数只在 push 合并分支）
        if (full) {
            if (cls == QC_RESPONSE)
                counters.tx_dropped_response++;
            else if (cls == QC_EVENT)
                counters.tx_dropped_event++;
            else
                counters.tx_dropped_status++; // A2：无既有条目可替换 → 真实丢失
            return false;
        }
    }
    acquired_index_ = (uint8_t)((head_ + count_) % GW_TXQ_DEPTH);
    Slot& s = slots_[acquired_index_];
    s.cls = (uint8_t)cls;
    s.event_meta = (cls == QC_EVENT) ? event_meta : EVENT_META_NONE;
    s.enq_ms = now_ms;
    s.attempts = 0;
    s.len = 0;
    slot_acquired_ = true;
    slot_is_replace_ = false;
    return true;
}

char* OutboundQueue::push_begin(QClass cls, uint32_t now_ms, uint8_t event_meta) {
    if (!acquire_slot(cls, now_ms, event_meta)) return 0;
    return slots_[acquired_index_].buf;
}

bool OutboundQueue::push_commit(uint16_t total_len) {
    if (!slot_acquired_ || slot_is_replace_) return false;
    Slot& s = slots_[acquired_index_];
    if (total_len == 0 || total_len > GW_TXQ_ENTRY_CAP) {
        s.len = 0;
        slot_acquired_ = false;
        counters.tx_dropped_oversize++;
        return false;
    }
    s.len = total_len;
    s.buf[total_len] = 0;
    count_++;
    slot_acquired_ = false;
    return true;
}

void OutboundQueue::push_abort() {
    if (!slot_acquired_ || slot_is_replace_) return;
    slots_[acquired_index_].len = 0;
    slot_acquired_ = false;
}

// ---- A1：recovered 置换排队中的 lost --------------------------------------
char* OutboundQueue::replace_event_begin(uint8_t lost_event_type) {
    if (slot_acquired_) return 0; // 单线程约定防御：不得嵌套
    uint8_t i = head_;
    for (uint8_t k = 0; k < count_; ++k) {
        if (slots_[i].cls == QC_EVENT && slots_[i].event_meta == lost_event_type) {
            acquired_index_ = i;
            slot_acquired_ = true;
            slot_is_replace_ = true; // commit 原地写、不增 count、计置换
            // 不改动槽内容：abort 必须能无损放弃（lost 条目原样保留）
            return slots_[i].buf;
        }
        i = (uint8_t)((i + 1) % GW_TXQ_DEPTH);
    }
    return 0; // 无该 lost 条目 → 调用方按现行丢新路径
}

bool OutboundQueue::replace_event_commit(uint16_t total_len, uint8_t recovered_event_type) {
    if (!slot_acquired_ || !slot_is_replace_) return false;
    Slot& s = slots_[acquired_index_];
    if (total_len == 0 || total_len > GW_TXQ_ENTRY_CAP) {
        // 超预算：放弃置换，lost 条目保持原样（不产生丢失/置换计数）
        slot_acquired_ = false;
        slot_is_replace_ = false;
        return false;
    }
    s.len = total_len;
    s.buf[total_len] = 0;
    s.event_meta = recovered_event_type; // 置换后携带 recovered 类型
    s.attempts = 0;                      // 新 envelope，重置发布尝试
    counters.tx_recovered_replaces_lost++; // A1：同类置换，不计丢失
    slot_acquired_ = false;
    slot_is_replace_ = false;
    return true;
}

void OutboundQueue::replace_event_abort() {
    if (!slot_acquired_ || !slot_is_replace_) return;
    // 无损放弃：lost 条目保持原样（begin 未改动槽）
    slot_acquired_ = false;
    slot_is_replace_ = false;
}

// ---- 常规 push（快照合并 / 关键类 / 流类）----------------------------------
bool OutboundQueue::push(QClass cls, const char* payload, uint16_t len, uint32_t now_ms,
                         uint8_t event_meta) {
    if (len == 0 || len > GW_TXQ_ENTRY_CAP) {
        counters.tx_dropped_oversize++;
        return false;
    }
    // 快照类：合并（找既有 status 条目，原地替换——不进入 FIFO 尾部）
    if (cls == QC_STATUS) {
        uint8_t i = head_;
        for (uint8_t k = 0; k < count_; ++k) {
            if (slots_[i].cls == QC_STATUS) {
                memcpy(slots_[i].buf, payload, len);
                slots_[i].buf[len] = 0;
                slots_[i].len = len;
                slots_[i].enq_ms = now_ms;
                slots_[i].attempts = 0;
                counters.tx_dropped_status_replaced++; // 被替换（非丢失）
                return true;
            }
            i = (uint8_t)((i + 1) % GW_TXQ_DEPTH);
        }
    }
    if (!acquire_slot(cls, now_ms, event_meta)) return false;
    Slot& s = slots_[acquired_index_];
    memcpy(s.buf, payload, len);
    s.len = len;
    s.buf[len] = 0;
    slot_acquired_ = false;
    slot_is_replace_ = false;
    count_++;
    return true;
}

const OutboundQueue::Entry* OutboundQueue::head() const {
    if (count_ == 0) return 0;
    static Entry e; // 单消费者（主循环），静态单例安全
    const Slot& s = slots_[head_];
    e.cls = (QClass)s.cls;
    e.len = s.len;
    e.enq_ms = s.enq_ms;
    e.attempts = s.attempts;
    e.payload = s.buf;
    return &e;
}

void OutboundQueue::pop_head() {
    if (count_ == 0) return;
    head_ = next_index(head_);
    count_--;
}

void OutboundQueue::mark_head_attempt() {
    if (count_ == 0) return;
    if (slots_[head_].attempts < 255) ++slots_[head_].attempts;
}

} // namespace gw
