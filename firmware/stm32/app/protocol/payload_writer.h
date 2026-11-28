/**
 * payload_writer.h — bounded JSON payload writer (UART_PROTOCOL v1.2 §5).
 *
 * All strings produced by the firmware are printable ASCII constants or
 * escaped as \uXXXX, so payload bytes never contain 0xAA/0x55 (the §2.3
 * rescan safety precondition). Integer fields are emitted as JSON integer
 * literals; metric values use fixed 1-decimal form (DATA_SCHEMA §2).
 *
 * Every append is bounds-checked. On overflow the writer sets a sticky
 * flag and the caller MUST drop the frame (never send a truncated
 * payload, §5). The writer never reallocates and never blocks.
 */
#ifndef PAYLOAD_WRITER_H
#define PAYLOAD_WRITER_H

#include <stdint.h>

typedef struct {
    char    *buf;
    uint16_t cap;
    uint16_t pos;
    uint8_t  overflow;   /* sticky: 1 = some append did not fit */
} pwr_t;

void    pwr_begin(pwr_t *w, char *buf, uint16_t cap);
void    pwr_ch(pwr_t *w, char c);
void    pwr_raw(pwr_t *w, const char *s);           /* trusted literal */
void    pwr_str(pwr_t *w, const char *s);           /* JSON string, escaped */
void    pwr_str_n(pwr_t *w, const char *s, uint16_t n); /* JSON string, len-bounded */
void    pwr_u32(pwr_t *w, uint32_t v);              /* integer literal */
void    pwr_fix1(pwr_t *w, int32_t tenths);         /* "-12.3" style number */
uint16_t pwr_len(const pwr_t *w);                   /* current byte count */
uint8_t  pwr_ok(const pwr_t *w);                    /* 0 if overflowed */

#endif /* PAYLOAD_WRITER_H */
