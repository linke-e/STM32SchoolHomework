// ============================================================================
// diag_log.cpp — Serial1(GPIO2) 诊断日志实现。
// ============================================================================
#include "diag_log.h"
#include <Arduino.h>
#include <stdarg.h>
#include <stdio.h>

namespace gw {
namespace logport {

static bool inited = false;

void begin(unsigned long baud) {
    Serial1.begin(baud);
    inited = true;
}

void line(const char* s) {
    if (!inited) return;
    Serial1.print('[');
    Serial1.print((unsigned long)millis());
    Serial1.print("] ");
    Serial1.print(s);
    Serial1.print("\r\n");
}

void printf_line(const char* fmt, ...) {
    if (!inited) return;
    static char buf[256]; // CR-T02-7 降栈深（日志嵌在深链路中，单线程）
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    line(buf);
}

} // namespace logport
} // namespace gw
