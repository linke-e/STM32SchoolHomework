/**
 * utf8_check.h — strict UTF-8 validator (UART_PROTOCOL v1.2 §5).
 *
 * The receiver must decode payloads as UTF-8; an invalid sequence fails
 * the whole frame. Rejects overlong encodings, surrogates (U+D800..DFFF)
 * and code points above U+10FFFF.
 */
#ifndef UTF8_CHECK_H
#define UTF8_CHECK_H

#include <stdint.h>

/* Returns 1 if buf[0..len) is well-formed UTF-8, else 0. */
uint8_t utf8_valid(const uint8_t *buf, uint16_t len);

#endif /* UTF8_CHECK_H */
