/**
 * uart_link.c — RX ring + decoder + frozen resync semantics.
 * Basis: UART_PROTOCOL.md v1.2 §2.3, §6, §6.1, §6.2, §11.
 */
#include "uart_link.h"
#include "../app_config.h"

uart_link_t g_ulink;

static uint16_t ring_mask(void)
{
    return (uint16_t)(g_ulink.capacity - 1u);
}

void uart_link_init_ex(diag_counters_t *counters, ulink_handler_t handler,
                       uint16_t capacity)
{
    static uint8_t payload_stage[512];

    g_ulink.rd_abs = 0;
    g_ulink.wr_abs = 0;
    g_ulink.frame_start_abs = 0;
    g_ulink.capacity = capacity;
    g_ulink.overflow_active = 0;
    g_ulink.rx_dropped = 0;
    g_ulink.cnt = counters;
    g_ulink.handler = handler;
    fdec_init(&g_ulink.dec, payload_stage,
              (uint16_t)(sizeof(payload_stage) < (1u * APP_RX_PAYLOAD_MAX)
                             ? (uint16_t)sizeof(payload_stage)
                             : (uint16_t)APP_RX_PAYLOAD_MAX));
}

void uart_link_init(diag_counters_t *counters, ulink_handler_t handler)
{
    uart_link_init_ex(counters, handler, 1024u);
}

void uart_link_rx_isr_byte(uint8_t b)
{
    uint32_t wr = g_ulink.wr_abs;
    uint32_t next = wr + 1u;
    uint16_t mask = ring_mask();

    APP_ENTER_CRITIC;
    if ((next - g_ulink.rd_abs) > (uint32_t)g_ulink.capacity) {
        /* ring cannot accept a new byte: drop newest (§6.2) and open an
         * overflow episode (closed when the parser drains back to empty) */
        g_ulink.rx_dropped++;
        g_ulink.overflow_active = 1;
        APP_EXIT_CRITIC;
        return;
    }
    g_ulink.ring[(uint16_t)(wr & (uint32_t)mask)] = b;
    g_ulink.wr_abs = next;
    APP_EXIT_CRITIC;
}

static void record_event(fdec_event_t *evs, uint16_t ev_cap, uint8_t *ev_n,
                         fdec_event_t e)
{
    if (evs != 0 && *ev_n < ev_cap) {
        evs[*ev_n] = e;
    }
    (*ev_n)++;
}

/* optional diagnostic hook (host tests); NULL on target by default */
void (*ulink_trace_cb)(uint32_t rd_abs, uint32_t wr_abs, uint8_t state,
                       uint8_t event) = 0;

void uart_link_service(uint32_t now_ms, fdec_event_t *evs, uint16_t ev_cap,
                       uint8_t *ev_n)
{
    uint8_t local_n = 0;
    diag_counters_t *cnt = g_ulink.cnt;

    if (ev_n != 0) {
        *ev_n = 0;
    }

    /* inter-byte timeout: strictly greater than 100 ms (§6) */
    if (fdec_tick(&g_ulink.dec, now_ms) == FDEC_EV_TIMEOUT_DROP) {
        cnt->dropped_frames++;
        record_event(evs, ev_cap, &local_n, FDEC_EV_TIMEOUT_DROP);
    }

    /* drain whatever the ISR side has staged */
    for (;;) {
        uint32_t wr;
        uint8_t b;
        fdec_event_t e;

        APP_ENTER_CRITIC;
        wr = g_ulink.wr_abs;
        APP_EXIT_CRITIC;
        if (g_ulink.rd_abs == wr) {
            break;
        }

        b = g_ulink.ring[(uint16_t)(g_ulink.rd_abs & (uint32_t)ring_mask())];

        /* remember frame start: the byte completing the SOF (0x55) sits at
         * rd_abs, so the 0xAA of the pair is at rd_abs-1 */
        {
            uint8_t prev_state = g_ulink.dec.state;
            e = fdec_feed_byte(&g_ulink.dec, b, now_ms);
            if (prev_state == FDEC_ST_SOF2 && g_ulink.dec.state == FDEC_ST_HDR) {
                g_ulink.frame_start_abs = g_ulink.rd_abs - 1u;
            }
        }

        if (e == FDEC_EV_CRC_ERROR || e == FDEC_EV_LENGTH_ERROR) {
            /* §6.2 attribution: one failed frame counts exactly once */
            if (e == FDEC_EV_CRC_ERROR) {
                cnt->crc_errors++;
            } else {
                cnt->length_errors++;
            }
            /* §2.3: integrity not established -> rescan from SOF+2. The
             * bytes are still in the ring (drop-newest guarantees the
             * writer never laps the reader), so a cursor rewind is the
             * entire resynchronisation — no re-copy, bounded iteration. */
            g_ulink.rd_abs = g_ulink.frame_start_abs + 2u;
            /* advance the rescan origin so a repeated failure inside the
             * same candidate (e.g. an isolated overlong header re-fed from
             * SOF+2) moves strictly forward — the bounded-iteration
             * guarantee of §2.3, equivalent to the reference's buffer
             * chopping (REVIEW_T05-001 appendix A.5) */
            g_ulink.frame_start_abs = g_ulink.rd_abs;
            fdec_reset(&g_ulink.dec);
            if (ulink_trace_cb != 0) {
                ulink_trace_cb(g_ulink.rd_abs, g_ulink.wr_abs, 0, (uint8_t)e);
            }
            record_event(evs, ev_cap, &local_n, e);
            continue;
        }

        if (e == FDEC_EV_VERSION_ERROR) {
            cnt->dropped_frames++;      /* §6.2: version error */
            record_event(evs, ev_cap, &local_n, e);
        } else if (e == FDEC_EV_UNKNOWN_TYPE) {
            cnt->unknown_type++;        /* CRC valid but type unknown */
            record_event(evs, ev_cap, &local_n, e);
        } else if (e == FDEC_EV_FRAME) {
            uint8_t ok = 1;
            if (g_ulink.handler != 0) {
                ok = g_ulink.handler(&g_ulink.dec, now_ms);
            }
            if (ok == 0u) {
                /* payload validation failure incl. unusable COMMAND (§6.2) */
                cnt->dropped_frames++;
                record_event(evs, ev_cap, &local_n, FDEC_EV_PAYLOAD_BAD);
            } else {
                record_event(evs, ev_cap, &local_n, FDEC_EV_FRAME);
            }
        }
        g_ulink.rd_abs++;
    }

    /* close the overflow episode once the parser has caught up (§6.2) */
    if (g_ulink.overflow_active) {
        uint32_t wr;
        APP_ENTER_CRITIC;
        wr = g_ulink.wr_abs;
        APP_EXIT_CRITIC;
        if (g_ulink.rd_abs == wr) {
            cnt->buffer_overflow++;
            g_ulink.overflow_active = 0;
        }
    }

    if (ev_n != 0) {
        *ev_n = local_n;
    }
}

const diag_counters_t *uart_link_counters(void)
{
    return g_ulink.cnt;
}
