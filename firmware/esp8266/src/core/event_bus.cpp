// ============================================================================
// event_bus.cpp
// ============================================================================
#include "event_bus.h"
#include <string.h>
#include <stdio.h>

namespace gw {

void EventBus::begin(PublishFn fn, void* ctx) {
    fn_ = fn;
    ctx_ = ctx;
    for (int i = 0; i < EV_TYPE_COUNT; ++i) {
        last_pub_ms_[i] = 0;
        has_last_[i] = false;
    }
    memset(buckets_, 0, sizeof(buckets_));
    bucket_idx_ = 0;
    last_total_ = 0;
    last_eval_ms_ = 0;
    eval_armed_ = false;
    was_high_ = false;
}

bool EventBus::rate_limit_allow(EventTypeId type, uint32_t now_ms) {
    const EventRegEntry& reg = event_registry(type);
    // 成对 recovered：不受限频，并复位对应 lost 的限频状态
    if (reg.is_recovered) {
        EventTypeId resets;
        if (event_recovery_reset(type, &resets))
            has_last_[resets] = false;
        return true;
    }
    if (!reg.rate_limited) return true;
    if (has_last_[type]) {
        uint32_t dt = now_ms - last_pub_ms_[type];
        if (dt < GW_EVENT_RATELIMIT_MS) // 严格 <：60000 恰好允许（TV-MQTT-035）
            return false;
    }
    last_pub_ms_[type] = now_ms;
    has_last_[type] = true;
    return true;
}

bool EventBus::publish(EventTypeId type, const char* message, uint32_t now_ms) {
    if (!fn_) return false;
    if (type >= EV_TYPE_COUNT) return false;
    if (!rate_limit_allow(type, now_ms)) return false;
    fn_(ctx_, type, message);
    return true;
}

uint32_t EventBus::window_errors() const {
    uint32_t sum = 0;
    for (int i = 0; i < GW_ERR_WINDOW_BUCKETS; ++i) sum += buckets_[i];
    return sum;
}

void EventBus::on_second_tick(uint32_t frame_errors_total_now, uint32_t now_ms) {
    // 回绕容忍（uint32 计数器回绕不报错；差值按模运算自然成立）
    uint32_t delta = frame_errors_total_now - last_total_;
    last_total_ = frame_errors_total_now;
    buckets_[bucket_idx_] = delta;
    bucket_idx_ = (uint8_t)((bucket_idx_ + 1) % GW_ERR_WINDOW_BUCKETS);
    (void)now_ms;
}

void EventBus::eval_error_rate(uint32_t now_ms) {
    if (!eval_armed_) {
        eval_armed_ = true;
        last_eval_ms_ = now_ms;
        return; // 首个对齐点不评估（窗口未满）
    }
    if ((uint32_t)(now_ms - last_eval_ms_) < GW_ERR_WINDOW_BUCKETS * 1000UL) return;
    last_eval_ms_ = now_ms;
    uint32_t sum = window_errors();
    char msg[96];
    if (sum >= GW_ERR_RATE_THRESHOLD) {
        if (!was_high_) {
            was_high_ = true;
            snprintf(msg, sizeof(msg), "uart frame errors in 60s window: %lu",
                     (unsigned long)sum);
            publish(EV_TYPE_UART_ERROR_RATE_HIGH, msg, now_ms);
        } else {
            // 持续 high：每窗口一条（限频恰好 60 s 放行）
            snprintf(msg, sizeof(msg), "uart frame errors in 60s window: %lu (persistent)",
                     (unsigned long)sum);
            publish(EV_TYPE_UART_ERROR_RATE_HIGH, msg, now_ms);
        }
    } else if (was_high_) {
        was_high_ = false;
        snprintf(msg, sizeof(msg), "uart frame errors in 60s window: %lu", (unsigned long)sum);
        publish(EV_TYPE_UART_ERROR_RATE_RECOVERED, msg, now_ms); // 复位限频状态
    }
}

} // namespace gw
