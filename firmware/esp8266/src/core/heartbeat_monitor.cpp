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
    if ((uint32_t)(now_ms - last_valid_ms_) > timeout_ms_) { // 严格大于
        lost_ = true;
        if (lost_now) *lost_now = true;
    }
}

} // namespace gw
