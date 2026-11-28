#pragma once
// ============================================================================
// diag_log.h — 诊断日志（Serial1 = UART1 TX-only，GPIO2）。
//
// UART0 与 STM32 帧流/烧录共用，**严禁**输出日志（开工记录 O6）。
// GPIO2 为 ESP-01S 启动绑带脚，boot 后可安全用作 UART1 TX；转接底板若未引出
// GPIO2，日志仅不可见，功能不受影响（见 docs/FLASHING.md 可选跳线）。
// ============================================================================
#include <stdint.h>

namespace gw {
namespace logport {

void begin(unsigned long baud);
void line(const char* s);            // 整行输出（自动加 [millis] 前缀 + CRLF）
void printf_line(const char* fmt, ...);

} // namespace logport
} // namespace gw
