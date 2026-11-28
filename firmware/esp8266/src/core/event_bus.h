#pragma once
// ============================================================================
// event_bus.h — 事件发布（11 项冻结注册表 + 60 s 限频 + UART 错帧率窗口）。
//
// 限频（MQTT §6.2 冻结）：
//   - 适用集：stm32_heartbeat_lost / uart_error_rate_high / publish_failed；
//     同一类型距上次发布不足 60000 ms 的新触发被抑制（≥60000 可再发布；
//     TV-MQTT-035：59999 抑制、60000 允许——边界为严格 <）。
//   - 成对 recovered 不受限频，并复位对应 lost 类型的限频状态。
//
// UART 错帧率（§6.2）：60 秒**滚动**窗口（60×1 秒增量桶，240 B），错帧数 =
// crc_errors+length_errors+unknown_type+dropped_frames 的窗口增量（不含
// buffer_overflow）。≥10 → uart_error_rate_high；此前 high 且 <10 →
// uart_error_rate_recovered。每 60 秒评估一次。
// ============================================================================
#include "gw_types.h"
#include "gw_config.h"

namespace gw {

class EventBus {
public:
    // 发布回调：构造 envelope 并入出站队列（实现方保证非阻塞）。
    typedef void (*PublishFn)(void* ctx, EventTypeId type, const char* message);

    void begin(PublishFn fn, void* ctx);

    // 发布事件（限频 + 注册表 severity）；返回是否实际发布（false=被抑制）。
    bool publish(EventTypeId type, const char* message, uint32_t now_ms);

    // 每秒滚动：传入解析器五计数器中前四项的当前累计值。
    void on_second_tick(uint32_t frame_errors_total_now, uint32_t now_ms);

    // 每 60 秒评估滚动窗口并发布 high/recovered（内部经限频）。
    void eval_error_rate(uint32_t now_ms);

    bool uart_error_high() const { return was_high_; }
    uint32_t window_errors() const;

private:
    bool rate_limit_allow(EventTypeId type, uint32_t now_ms);

    PublishFn fn_;
    void* ctx_;
    uint32_t last_pub_ms_[EV_TYPE_COUNT];
    bool has_last_[EV_TYPE_COUNT];

    // 错帧率窗口
    uint32_t buckets_[GW_ERR_WINDOW_BUCKETS];
    uint8_t bucket_idx_;
    uint32_t last_total_;
    uint32_t last_eval_ms_;
    bool eval_armed_;
    bool was_high_;
};

} // namespace gw
