#pragma once
// ============================================================================
// heartbeat_monitor.h — STM32 心跳看门狗（MQTT_PROTOCOL v1.2 §9）。
//
// 触发条件：距最近一次合法 HEARTBEAT 已过去的时间**严格大于** heartbeat_timeout_ms
// （默认 30000）→ stm32_heartbeat_lost（error）；再次收到合法 HEARTBEAT →
// stm32_heartbeat_recovered（info）。恰等于阈值不触发（TV-MQTT-037 边界）。
// 心跳超时不改变 status 的 online/offline（在线指 ESP↔Broker 链路）。
//
// 基线解释（开工记录第 2 节，如 Agent 00 裁决不同再调整）：看门狗自网关启动
// （begin 时刻）起臂——"最近一次合法 HEARTBEAT"无值时以启动时刻为基线，使
// "STM32 自始未发心跳"也能被检出。代价：STM32 晚于网关 30 s 以上启动时会
// 产生一对 lost/recovered（如实呈现"曾无心跳"，语义无误）。
// ============================================================================
#include "gw_types.h"

namespace gw {

class HeartbeatMonitor {
public:
    void begin(uint32_t now_ms, uint32_t timeout_ms);

    // 合法 HEARTBEAT 到达（帧层校验通过后调用）；recovered_now 返回是否产生
    // lost→recovered 边沿（供发布 stm32_heartbeat_recovered）。
    void on_valid_heartbeat(uint32_t now_ms, bool* recovered_now);

    // 周期巡检；lost_now 返回是否产生 ok→lost 边沿。
    void tick(uint32_t now_ms, bool* lost_now);

    bool is_lost() const { return lost_; }
    bool ever_seen() const { return ever_seen_; }
    uint32_t last_valid_ms() const { return last_valid_ms_; }

private:
    uint32_t timeout_ms_;
    uint32_t last_valid_ms_; // 无心跳时 = begin 时刻（基线）
    bool lost_;
    bool ever_seen_;
};

} // namespace gw
