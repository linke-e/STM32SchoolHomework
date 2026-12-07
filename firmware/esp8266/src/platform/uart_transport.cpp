// ============================================================================
// uart_transport.cpp — UART0 收发 + 有界环形缓冲。
// ============================================================================
#include "uart_transport.h"
#include <Arduino.h>
#include <string.h>

#include "gw_config.h"

namespace gw {

void UartTransport::begin(unsigned long baud, FrameEventRoute route,
                          void* route_ctx, FrameParser* parser) {
    route_ = route;
    route_ctx_ = route_ctx;
    parser_ = parser;
    head_ = 0;
    tail_ = 0;
    ring_overflow_events_ = 0;
    ring_overflowing_ = false;
    // UART0：GPIO1/3，8N1（UART §1）；核心层 RX 缓冲须在 begin 前设置
    Serial.setRxBufferSize(256);
    Serial.begin(baud, SERIAL_8N1);
}

void UartTransport::poll(uint32_t now_ms) {
    // 1) Serial → ring（溢出按"溢出事件"计数：丢字节→恢复期间计 1，§6.2）
    while (Serial.available() > 0) {
        uint16_t next = (uint16_t)((head_ + 1) % GW_RING_SIZE);
        if (next == tail_) {
            // 溢出：丢弃本字节（环形缓冲满）
            if (!ring_overflowing_) {
                ring_overflowing_ = true;
                ring_overflow_events_++;
            }
            Serial.read(); // 腾出硬件 FIFO
            continue;
        }
        ring_[head_] = (uint8_t)Serial.read();
        head_ = next;
    }
    // 2) ring → parser（≤GW_FEED_CHUNK_MAX 字节/次）
    static uint8_t chunk[GW_FEED_CHUNK_MAX]; // CR-T02-7 降栈深（单线程主循环）
    while (tail_ != head_) {
        uint16_t n = 0;
        while (tail_ != head_ && n < GW_FEED_CHUNK_MAX) {
            chunk[n++] = ring_[tail_];
            tail_ = (uint16_t)((tail_ + 1) % GW_RING_SIZE);
        }
        parser_->feed(chunk, n, now_ms);
    }
    // 溢出恢复：环已不满 → 结束一次"溢出事件"周期
    if (ring_overflowing_) {
        uint16_t used = (uint16_t)((head_ + GW_RING_SIZE - tail_) % GW_RING_SIZE);
        if (used < GW_RING_SIZE / 2) ring_overflowing_ = false;
    }
}

void UartTransport::send(const uint8_t* data, uint16_t len) {
    Serial.write(data, len);
    Serial.flush(); // COMMAND 帧发送完毕再起算 1200 ms 等待（UART §7）
}

} // namespace gw
