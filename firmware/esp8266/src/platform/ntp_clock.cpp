// ============================================================================
// ntp_clock.cpp — SNTP 时间源。局域网无外网时保持 TS_NULL（协议允许 null）。
// ============================================================================
#include "ntp_clock.h"
#include "gw_config.h"
#include <Arduino.h>
#ifdef ESP8266
#include <time.h>
#include <sys/time.h>
#endif

namespace gw {
namespace ntpclock {

// 同步下限：2023-11-01 前视为未同步（防止 epoch 附近的小值误判）
static const uint64_t MIN_VALID_EPOCH_S = 1698800000ULL;

void begin() {
#ifdef ESP8266
    configTime(0, 0, GW_NTP_SERVER_1, GW_NTP_SERVER_2);
#endif
}

bool synced() {
#ifdef ESP8266
    time_t now_s = time(nullptr);
    if ((uint64_t)now_s < MIN_VALID_EPOCH_S) return false;
    return true;
#else
    return false;
#endif
}

int64_t timestamp_utc_ms() {
#ifdef ESP8266
    if (!synced()) return TS_NULL;
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (int64_t)((uint64_t)tv.tv_sec * 1000ULL + (uint64_t)(tv.tv_usec / 1000));
#else
    return TS_NULL;
#endif
}

} // namespace ntpclock
} // namespace gw
