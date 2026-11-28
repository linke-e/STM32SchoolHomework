#pragma once
// ============================================================================
// wifi_manager.h — Wi-Fi STA 连接管理（指数退避 1 s→60 s，MQTT §10）。
// 事件（wifi_connected / wifi_disconnected）由 Gateway 经 EventBus 发布。
// ============================================================================
#include <stdint.h>

namespace gw {

class WifiManager {
public:
    enum State : uint8_t { ST_IDLE = 0, ST_CONNECTING, ST_CONNECTED };

    void begin(const char* ssid, const char* pass, uint32_t now_ms);
    // 非阻塞轮询；connected 变迁沿返回 true 一次（建立），disconnected 变迁沿
    // 通过状态查询。返回当前状态。
    State poll(uint32_t now_ms, bool* connected_edge, bool* disconnected_edge);
    bool connected() const { return state_ == ST_CONNECTED; }
    int rssi_dbm() const; // 未连接返回 -9999（null 哨兵）

private:
    char ssid_[33];
    char pass_[65];
    State state_;
    uint32_t next_try_ms_;
    uint32_t backoff_ms_;
};

} // namespace gw
