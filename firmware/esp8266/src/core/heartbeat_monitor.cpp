// ============================================================================
// heartbeat_monitor.cpp
// ============================================================================
#include "heartbeat_monitor.h"

namespace gw {

void HeartbeatMonitor::begin(uint32_t now_ms, uint32_t timeout_ms) {
    timeout_ms_ = timeout_ms;
    last_valid_ms_ = now_ms; // 基线：启动时刻（见头注释）
    lost_ = false;
    ever_seen_ = false;
}

void HeartbeatMonitor::on_valid_heartbeat(uint32_t now_ms, bool* recovered_now) {
    last_valid_ms_ = now_ms;
    ever_seen_ = true;
    if (recovered_now) *recovered_now = lost_;
    lost_ = false;
}

void HeartbeatMonitor::tick(uint32_t now_ms, bool* lost_now) {
    if (lost_now) *lost_now = false;
    if (lost_) return; // 已处于 lost，无新边沿
    // CR-T02-8（2026-12-07）：调用方可能传入比 last_valid_ms_ 更旧的 now 快照
    // （主循环在同一迭代内先 poll UART 分发 HEARTBEAT、再巡检看门狗——分发时
    // 取的 millis() 已前进 1..N ms），无符号相减回绕出 ~4.29e9 的巨值会把"刚
    // 收到心跳"判成超时。此处把"now 早于 last_valid"视为尚未经过时间。
    // 真·millis 回绕需连续上电 49.7 天，此时同样返回（代价可忽略、方向安全）。
    if ((int32_t)(now_ms - last_valid_ms_) <= 0) return;
    if ((uint32_t)(now_ms - last_valid_ms_) > timeout_ms_) { // 严格大于
        lost_ = true;
        if (lost_now) *lost_now = true;
    }
}

} // namespace gw
