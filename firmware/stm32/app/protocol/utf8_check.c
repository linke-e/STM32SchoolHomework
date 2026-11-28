/**
 * utf8_check.c — strict UTF-8 validation (RFC 3629 subset used by JSON).
 */
#include "utf8_check.h"

uint8_t utf8_valid(const uint8_t *buf, uint16_t len)
{
    uint16_t i = 0;

    while (i < len) {
        uint8_t c = buf[i];

        if (c < 0x80u) {                       /* 1-byte: U+0000..007F */
            i++;
        } else if ((c & 0xE0u) == 0xC0u) {     /* 2-byte: U+0080..07FF */
            if (i + 1u >= len) return 0;
            if ((buf[i + 1u] & 0xC0u) != 0x80u) return 0;
            if (c < 0xC2u) return 0;           /* overlong */
            i += 2u;
        } else if ((c & 0xF0u) == 0xE0u) {     /* 3-byte: U+0800..FFFF */
            if (i + 2u >= len) return 0;
            if ((buf[i + 1u] & 0xC0u) != 0x80u) return 0;
            if ((buf[i + 2u] & 0xC0u) != 0x80u) return 0;
            if (c == 0xE0u && (buf[i + 1u] & 0xE0u) != 0xA0u) return 0;  /* overlong */
            if (c == 0xEDu && (buf[i + 1u] & 0xE0u) == 0xA0u) return 0;  /* surrogate */
            i += 3u;
        } else if ((c & 0xF8u) == 0xF0u) {     /* 4-byte: U+10000..10FFFF */
            if (i + 3u >= len) return 0;
            if ((buf[i + 1u] & 0xC0u) != 0x80u) return 0;
            if ((buf[i + 2u] & 0xC0u) != 0x80u) return 0;
            if ((buf[i + 3u] & 0xC0u) != 0x80u) return 0;
            if (c == 0xF0u && (buf[i + 1u] & 0xF0u) != 0x90u) return 0;  /* overlong */
            if (c == 0xF4u && (buf[i + 1u] & 0xF0u) != 0x80u) return 0;  /* > U+10FFFF */
            if (c > 0xF4u) return 0;
            i += 4u;
        } else {
            return 0;                          /* 0x80..0xBF or 0xF8..0xFF */
        }
    }
    return 1;
}
