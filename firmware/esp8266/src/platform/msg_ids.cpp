// ============================================================================
// msg_ids.cpp — UUIDv4 生成。
// ============================================================================
#include "msg_ids.h"
#include <Arduino.h>
#include <stdio.h>

namespace gw {
namespace msgid {

static uint32_t rng() {
#ifdef ESP8266
    return ESP.random();
#else
    return (uint32_t)micros() ^ (uint32_t)random(0x7FFFFFFF);
#endif
}

static void put_hex(char** p, uint32_t v, int nibbles) {
    static const char HEX_CHARS[] = "0123456789abcdef"; // 注意：Arduino 定义 HEX 宏
    for (int i = nibbles - 1; i >= 0; --i) {
        *(*p)++ = HEX_CHARS[(v >> (4 * i)) & 0xF];
    }
}

void generate(char* out) {
    uint32_t w[4];
    w[0] = rng();
    w[1] = rng();
    w[2] = rng();
    w[3] = rng();
    uint8_t b[16];
    for (int i = 0; i < 4; ++i) {
        b[i * 4 + 0] = (uint8_t)(w[i] >> 24);
        b[i * 4 + 1] = (uint8_t)(w[i] >> 16);
        b[i * 4 + 2] = (uint8_t)(w[i] >> 8);
        b[i * 4 + 3] = (uint8_t)(w[i]);
    }
    b[6] = (uint8_t)((b[6] & 0x0F) | 0x40); // version 4
    b[8] = (uint8_t)((b[8] & 0x3F) | 0x80); // variant 10
    char* p = out;
    put_hex(&p, (uint32_t)((b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3]), 8);
    *p++ = '-';
    put_hex(&p, (uint32_t)((b[4] << 8) | b[5]), 4);
    *p++ = '-';
    put_hex(&p, (uint32_t)((b[6] << 8) | b[7]), 4);
    *p++ = '-';
    put_hex(&p, (uint32_t)((b[8] << 8) | b[9]), 4);
    *p++ = '-';
    put_hex(&p, (uint32_t)((b[10] << 24) | (b[11] << 16) | (b[12] << 8) | b[13]), 8);
    put_hex(&p, (uint32_t)((b[14] << 8) | b[15]), 4);
    *p = 0;
}

} // namespace msgid
} // namespace gw
