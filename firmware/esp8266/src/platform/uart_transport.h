#pragma once
// ============================================================================
// uart_transport.h — STM32 链路传输（UART0）+ 接收环形缓冲 + 解析器接线。
//
// 收：Serial → RxRing(2048, 溢出按 §6.2"溢出事件"计数) → FrameParser.feed
//     （≤256 B/次，保证回扫 pending 上界）→ 事件回调（Gateway 分发）。
// 发：UART COMMAND 帧（CommandRouter 生成）→ Serial。
// 诊断日志**绝不**走本口（见 diag_log）。
// ============================================================================
#include "frame_parser.h"
#include "gw_config.h"
#include <stdint.h>

namespace gw {

class UartTransport {
public:
    typedef void (*FrameEventRoute)(void* ctx, const FrameEvent& ev);

    void begin(unsigned long baud, FrameEventRoute route, void* route_ctx,
               FrameParser* parser);
    // 每循环调用：Serial→ring→parser；now_ms 单调毫秒
    void poll(uint32_t now_ms);
    void send(const uint8_t* data, uint16_t len);
    uint32_t ring_overflow_events() const { return ring_overflow_events_; }
    bool ring_overflowing() const { return ring_overflowing_; }

private:
    FrameEventRoute route_;
    void* route_ctx_;
    FrameParser* parser_;
    uint8_t ring_[GW_RING_SIZE];
    volatile uint16_t head_; // 写
    volatile uint16_t tail_; // 读
    uint32_t ring_overflow_events_;
    bool ring_overflowing_;
};

} // namespace gw
