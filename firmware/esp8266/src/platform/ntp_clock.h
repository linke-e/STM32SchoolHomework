#pragma once
// ============================================================================
// ntp_clock.h — NTP 时间源（timestamp_utc_ms，MQTT §3.1 / DATA_SCHEMA §4）。
// 未同步必须为 null（TS_NULL 哨兵），不得伪造。
// ============================================================================
#include "gw_types.h"

namespace gw {
namespace ntpclock {

void begin();                 // configTime（UTC）；SNTP 在 Wi-Fi 就绪后工作
int64_t timestamp_utc_ms();   // 已同步 → UTC 毫秒；未同步 → TS_NULL
bool synced();

} // namespace ntpclock
} // namespace gw
