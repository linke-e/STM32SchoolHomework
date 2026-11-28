/**
 * frame_decoder.c — incremental frame decoder.
 * Basis: UART_PROTOCOL.md v1.2 §2 (frame), §2.2 (CRC), §2.3 (resync),
 * §3 (message types), §6 (parser requirements). See header for contract.
 */
#include "frame_decoder.h"
#include "crc16.h"
#include "../app_config.h"

#define ST_SOF1     0u  /* hunting for 0xAA                      */
#define ST_SOF2     1u  /* got 0xAA, expecting 0x55              */
#define ST_HDR      2u  /* got 0x55, collecting 7 header bytes   */
#define ST_PAYLOAD  3u
#define ST_CRC1     4u
#define ST_CRC2     5u

static uint8_t type_is_registered(uint8_t t)
{
    return (t == 0x01u) || (t == 0x02u) || (t == 0x03u) ||
           (t == 0x10u) || (t == 0x11u) || (t == 0x12u);
}

void fdec_reset(fdec_t *d)
{
    d->state      = ST_SOF1;
    d->hdr_pos    = 0;
    d->payload_got = 0;
    d->crc_lo_seen = 0;
    d->crc_rx     = 0;
    d->crc_calc   = 0xFFFFu;
    d->in_frame   = 0;
}

void fdec_init(fdec_t *d, uint8_t *payload_buf, uint16_t payload_cap)
{
    d->payload_buf = payload_buf;
    d->payload_cap = payload_cap;
    d->last_byte_ms = 0;
    d->msg_type = 0;
    d->msg_version = 0;
    d->frame_seq = 0;
    d->payload_len = 0;
    fdec_reset(d);
}

uint8_t fdec_in_frame(const fdec_t *d)
{
    return d->in_frame;
}

fdec_event_t fdec_tick(fdec_t *d, uint32_t now_ms)
{
    if (d->in_frame &&
        (uint32_t)(now_ms - d->last_byte_ms) > (uint32_t)APP_INTERBYTE_TIMEOUT_MS) {
        /* §6: strictly greater than 100 ms; half-frame dropped, no rescan.
         * The stream owner attributes dropped_frames++ on this event. */
        fdec_reset(d);
        return FDEC_EV_TIMEOUT_DROP;
    }
    return FDEC_EV_NONE;
}

fdec_event_t fdec_feed_byte(fdec_t *d, uint8_t b, uint32_t now_ms)
{
    fdec_event_t ev = FDEC_EV_NONE;

    d->last_byte_ms = now_ms;

    switch (d->state) {
    case ST_SOF1:
        if (b == 0xAAu) {
            d->state = ST_SOF2;
        }
        /* non-SOF noise is not counted (§6.2) */
        break;

    case ST_SOF2:
        if (b == 0x55u) {
            d->state = ST_HDR;
            d->hdr_pos = 0;
            d->crc_calc = 0xFFFFu;
            d->in_frame = 1;
            d->payload_got = 0;
            d->crc_lo_seen = 0;
        } else {
            /* not a complete SOF: back to hunting (documented behaviour,
             * consistent with the frozen reference semantics in
             * REVIEW_T05-001 appendix A.5) */
            d->state = ST_SOF1;
        }
        break;

    case ST_HDR:
        d->hdr[d->hdr_pos++] = b;
        d->crc_calc = crc16_update(d->crc_calc, b);
        if (d->hdr_pos == FDEC_HEADER_LEN) {
            uint16_t len = (uint16_t)((uint16_t)d->hdr[5] | ((uint16_t)d->hdr[6] << 8));
            d->msg_version = d->hdr[0];
            d->msg_type    = d->hdr[1];
            d->frame_seq   = (uint16_t)((uint16_t)d->hdr[3] | ((uint16_t)d->hdr[4] << 8));
            /* §6.1 first gate: length, decided with no payload buffering */
            if (len > (uint16_t)APP_RX_PAYLOAD_MAX) {
                ev = FDEC_EV_LENGTH_ERROR;  /* owner rewinds to frame_start+2 */
                return ev;
            }
            d->payload_len = len;
            d->payload_got = 0;
            d->state = (len == 0u) ? ST_CRC1 : ST_PAYLOAD;
        }
        break;

    case ST_PAYLOAD:
        if (d->payload_got < d->payload_cap) {
            d->payload_buf[d->payload_got] = b;
        }
        d->payload_got++;
        d->crc_calc = crc16_update(d->crc_calc, b);
        if (d->payload_got >= d->payload_len) {
            d->state = ST_CRC1;
        }
        break;

    case ST_CRC1:
        d->crc_rx = b;              /* low byte first (§2.2) */
        d->crc_lo_seen = 1;
        d->state = ST_CRC2;
        break;

    case ST_CRC2:
        d->crc_rx |= (uint16_t)((uint16_t)b << 8);
        if (d->crc_rx == d->crc_calc) {
            /* §6.1 order: CRC passed -> version -> type -> payload.
             * Whole-frame rejection (§2.3 "skip entire frame"): the bytes
             * are consumed, the decoder MUST return to the hunting state
             * so the next byte is not misread as a continuation. */
            if (d->msg_version != 0x01u) {
                fdec_reset(d);
                return FDEC_EV_VERSION_ERROR;
            }
            if (!type_is_registered(d->msg_type)) {
                fdec_reset(d);
                return FDEC_EV_UNKNOWN_TYPE;
            }
            d->in_frame = 0;
            d->state = ST_SOF1;
            return FDEC_EV_FRAME;           /* payload validation is app-level */
        }
        return FDEC_EV_CRC_ERROR;           /* owner rewinds to frame_start+2 */

    default:
        d->state = ST_SOF1;
        break;
    }
    return ev;
}
