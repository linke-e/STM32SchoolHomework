// ============================================================================
// wifi_manager.cpp — Wi-Fi STA 状态机（非阻塞轮询 WL 状态；变迁沿上报）。
// ============================================================================
#include "wifi_manager.h"
#include <Arduino.h>
#ifdef ESP8266
#include <ESP8266WiFi.h>
#endif
#include "gw_config.h"

namespace gw {

void WifiManager::begin(const char* ssid, const char* pass, uint32_t now_ms) {
    strncpy(ssid_, ssid, sizeof(ssid_) - 1);
    ssid_[sizeof(ssid_) - 1] = 0;
    strncpy(pass_, pass, sizeof(pass_) - 1);
    pass_[sizeof(pass_) - 1] = 0;
    state_ = ST_IDLE;
    backoff_ms_ = GW_BACKOFF_INITIAL_MS;
    next_try_ms_ = now_ms;
#ifdef ESP8266
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false); // 重连策略由本状态机管理（退避一致）
    WiFi.persistent(false);
    WiFi.hostname("gw-esp8266");
#endif
}

WifiManager::State WifiManager::poll(uint32_t now_ms, bool* connected_edge,
                                     bool* disconnected_edge) {
    if (connected_edge) *connected_edge = false;
    if (disconnected_edge) *disconnected_edge = false;
#ifdef ESP8266
    wl_status_t wl = WiFi.status();
    switch (state_) {
        case ST_IDLE:
        case ST_CONNECTING:
            if (wl == WL_CONNECTED) {
                state_ = ST_CONNECTED;
                backoff_ms_ = GW_BACKOFF_INITIAL_MS; // 成功后重置退避
                if (connected_edge) *connected_edge = true;
            } else if ((int32_t)(now_ms - next_try_ms_) >= 0) {
                WiFi.begin(ssid_, pass_);
                state_ = ST_CONNECTING;
                next_try_ms_ = now_ms + backoff_ms_;
                backoff_ms_ = backoff_ms_ >= GW_BACKOFF_MAX_MS
                                  ? GW_BACKOFF_MAX_MS
                                  : backoff_ms_ * 2; // 倍增，上限 60 s（§10）
            }
            break;
        case ST_CONNECTED:
            if (wl != WL_CONNECTED) {
                state_ = ST_CONNECTING;
                backoff_ms_ = GW_BACKOFF_INITIAL_MS;
                next_try_ms_ = now_ms + backoff_ms_;
                backoff_ms_ = backoff_ms_ * 2;
                if (disconnected_edge) *disconnected_edge = true;
            }
            break;
    }
#endif
    return state_;
}

int WifiManager::rssi_dbm() const {
#ifdef ESP8266
    if (state_ != ST_CONNECTED) return -9999;
    int r = WiFi.RSSI();
    if (r > 0) r = 0;
    if (r < -128) r = -128; // DATA_SCHEMA：wifi_rssi_dbm ∈ [-128,0]
    return r;
#else
    return -9999;
#endif
}

} // namespace gw
