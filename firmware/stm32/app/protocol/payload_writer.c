/**
 * payload_writer.c — bounded JSON payload writer.
 */
#include "payload_writer.h"

void pwr_begin(pwr_t *w, char *buf, uint16_t cap)
{
    w->buf = buf;
    w->cap = cap;
    w->pos = 0;
    w->overflow = 0;
}

void pwr_ch(pwr_t *w, char c)
{
    if (w->pos < w->cap) {
        w->buf[w->pos++] = c;
    } else {
        w->overflow = 1;
    }
}

void pwr_raw(pwr_t *w, const char *s)
{
    while (*s != 0) {
        pwr_ch(w, *s++);
    }
}

/* Emit one char as a JSON string body byte; escape anything outside the
 * printable ASCII range as \uXXXX (UART_PROTOCOL §5 sender constraint). */
static void put_str_byte(pwr_t *w, char c)
{
    unsigned char u = (unsigned char)c;
    if (u >= 0x20u && u <= 0x7Eu && u != '"' && u != '\\') {
        pwr_ch(w, c);
    } else if (u == '"') {
        pwr_raw(w, "\\\"");
    } else if (u == '\\') {
        pwr_raw(w, "\\\\");
    } else {
        static const char hex[] = "0123456789abcdef";
        char tmp[6];
        tmp[0] = '\\';
        tmp[1] = 'u';
        tmp[2] = '0';
        tmp[3] = '0';
        tmp[4] = hex[(u >> 4) & 0x0Fu];
        tmp[5] = hex[u & 0x0Fu];
        pwr_raw(w, tmp);
    }
}

void pwr_str_n(pwr_t *w, const char *s, uint16_t n)
{
    uint16_t i;
    pwr_ch(w, '"');
    for (i = 0; i < n; i++) {
        put_str_byte(w, s[i]);
    }
    pwr_ch(w, '"');
}

void pwr_str(pwr_t *w, const char *s)
{
    pwr_ch(w, '"');
    while (*s != 0) {
        put_str_byte(w, *s++);
    }
    pwr_ch(w, '"');
}

void pwr_u32(pwr_t *w, uint32_t v)
{
    char tmp[10];
    uint8_t i = 0;

    if (v == 0u) {
        pwr_ch(w, '0');
        return;
    }
    while (v != 0u && i < sizeof(tmp)) {
        tmp[i++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (i > 0u) {
        pwr_ch(w, tmp[--i]);
    }
}

/* Fixed one-decimal number from an integer count of tenths (§2 precision). */
void pwr_fix1(pwr_t *w, int32_t tenths)
{
    uint32_t a;
    if (tenths < 0) {
        pwr_ch(w, '-');
        a = (uint32_t)(-tenths);
    } else {
        a = (uint32_t)tenths;
    }
    pwr_u32(w, a / 10u);
    pwr_ch(w, '.');
    pwr_ch(w, (char)('0' + (a % 10u)));
}

uint16_t pwr_len(const pwr_t *w)
{
    return w->pos;
}

uint8_t pwr_ok(const pwr_t *w)
{
    return (uint8_t)(w->overflow == 0u);
}
