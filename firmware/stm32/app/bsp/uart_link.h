/**
 * uart_link.h — RX ring buffer + frame decoder integration.
 *
 * Structure follows UART_PROTOCOL v1.2 §11: the ISR only pushes bytes into
 * a bounded ring; the parser consumes them in the main loop via a read
 * cursor. On a failed frame whose integrity was never established (CRC
 * error / length overrun) the read cursor rewinds to frame_start+2 — the
 * frozen §2.3 rescan rule — without any second copy. The ring uses a
 * drop-newest policy when full (§6.2 "cannot accept new byte"), so the
 * write cursor never passes the read cursor and rewound data is always
 * intact.
 *
 * Buffers: APP_RX_RING_SIZE (>=1024 B, frozen) and a 512 B payload stage
 * (single-frame staging <= 525 B, §6).
 *
 * Hardware-independent: critical sections go through APP_ENTER/EXIT_CRITIC
 * so the same code runs in host tests (no-op) and on the MCU.
 */
#ifndef UART_LINK_H
#define UART_LINK_H

#include <stdint.h>
#include "../protocol/frame_decoder.h"
#include "../protocol/diag.h"

/* Registered message types the application can dispatch (§3). Frames of
 * registered-but-wrong-direction types still reach the handler, which
 * rejects them as payload failures (delivery report, decision D-1). */
typedef uint8_t (*ulink_handler_t)(const fdec_t *frame, uint32_t at_ms);

typedef struct {
    uint8_t   ring[1024];          /* physical storage; usable size set at init */
    volatile uint32_t wr_abs;      /* absolute write index (ISR side)   */
    uint32_t   rd_abs;             /* absolute read index (parser side) */
    uint32_t   frame_start_abs;    /* SOF position of current candidate */
    uint16_t   capacity;           /* usable ring size, power of two, <= 1024 */
    uint8_t    overflow_active;    /* overflow episode in progress      */
    uint8_t    rx_dropped;         /* bytes dropped while ring was full */
    fdec_t     dec;
    diag_counters_t *cnt;
    ulink_handler_t handler;
} uart_link_t;

extern uart_link_t g_ulink;

/* Product configuration: 1024-byte ring (frozen §2). */
void uart_link_init(diag_counters_t *counters, ulink_handler_t handler);
/* Test configuration: smaller power-of-two ring (>= 64) to model overflow. */
void uart_link_init_ex(diag_counters_t *counters, ulink_handler_t handler,
                       uint16_t capacity);
/* ISR side: push one received byte (drop-newest on full). */
void uart_link_rx_isr_byte(uint8_t b);
/* Main-loop side: run timeout check, drain available bytes, dispatch
 * complete frames, close overflow episodes. Events collected in order
 * (may be NULL); *ev_n receives the number written, capped by ev_cap. */
void uart_link_service(uint32_t now_ms, fdec_event_t *evs, uint16_t ev_cap,
                       uint8_t *ev_n);

/* diagnostics snapshot access for HEARTBEAT stats */
const diag_counters_t *uart_link_counters(void);

/* portable critical-section seam (see app_port.h) */
#include "../app_port.h"

#endif /* UART_LINK_H */
