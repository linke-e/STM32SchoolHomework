/**
 * frame_decoder.h — incremental UART frame decoder (UART_PROTOCOL v1.2 §2/§6).
 *
 * Pure C, hardware-independent. The caller feeds one byte at a time and a
 * timestamp in ms; the decoder never blocks and never allocates.
 *
 * Frozen behaviours implemented here:
 *  - Check order (§6.1): payload_length <= 512 -> CRC -> version == 0x01
 *    -> message_type known -> payload validation (the last step is delegated
 *    to the application dispatcher; this module emits FDEC_EV_FRAME).
 *    One failure is attributed to exactly one counter.
 *  - Resync (§2.3): on CRC failure / length overrun the STREAM OWNER rewinds
 *    its read cursor to (frame_start + 2) — i.e. rescan begins right after
 *    the failed frame's SOF — and resets this decoder. Version error,
 *    unknown type and payload failure skip the whole frame (the bytes are
 *    already consumed; no rewind). Inter-byte timeout (> 100 ms, strictly)
 *    drops the half-frame with no rescan. This module only signals the
 *    event; cursor handling lives in the stream owner (bsp/uart_link.c).
 *  - Registered message types (§3): 0x01,0x02,0x03,0x10,0x11,0x12. A type
 *    outside the registry is FDEC_EV_UNKNOWN_TYPE. A registered type in the
 *    "wrong direction" still yields FDEC_EV_FRAME; the dispatcher decides
 *    (see app delivery report, decision D-1).
 *  - flags byte is ignored (§2); header sequence is captured for observation
 *    only (§2.1).
 */
#ifndef FRAME_DECODER_H
#define FRAME_DECODER_H

#include <stdint.h>
#include "diag.h"

#define FDEC_HEADER_LEN   7u   /* version,type,flags,seq(2),len(2) */
#define FDEC_SOF_LEN      2u

/* decoder states (exposed so the stream owner can detect SOF completion) */
#define FDEC_ST_SOF1      0u   /* hunting for 0xAA                      */
#define FDEC_ST_SOF2      1u   /* got 0xAA, expecting 0x55              */
#define FDEC_ST_HDR       2u   /* got 0x55, collecting header bytes     */

typedef enum {
    FDEC_EV_NONE = 0,
    FDEC_EV_FRAME,          /* complete frame accepted up to type check */
    FDEC_EV_CRC_ERROR,      /* stream owner must rewind to frame_start+2 */
    FDEC_EV_LENGTH_ERROR,   /* stream owner must rewind to frame_start+2 */
    FDEC_EV_VERSION_ERROR,  /* whole frame skipped, dropped_frames++ */
    FDEC_EV_UNKNOWN_TYPE,   /* whole frame skipped, unknown_type++ */
    FDEC_EV_PAYLOAD_BAD,    /* dispatcher verdict on a delivered frame */
    FDEC_EV_TIMEOUT_DROP,   /* half-frame dropped, dropped_frames++ */
} fdec_event_t;

typedef struct {
    uint8_t   state;
    uint8_t   hdr_pos;
    uint8_t   hdr[FDEC_HEADER_LEN];
    uint16_t  payload_got;
    uint8_t   crc_lo_seen;
    uint16_t  crc_rx;
    uint16_t  crc_calc;
    uint32_t  last_byte_ms;
    uint8_t   in_frame;
    /* payload sink, caller-owned; sized >= 512 (APP_RX_PAYLOAD_MAX) */
    uint8_t  *payload_buf;
    uint16_t  payload_cap;
    /* valid when FDEC_EV_FRAME is returned */
    uint8_t   msg_type;
    uint8_t   msg_version;
    uint16_t  frame_seq;
    uint16_t  payload_len;
} fdec_t;

void         fdec_init(fdec_t *d, uint8_t *payload_buf, uint16_t payload_cap);
void         fdec_reset(fdec_t *d);
/* Feed one byte; returns the event attributed to this byte (or NONE).
 * `now_ms` stamps the byte for the inter-byte timeout. */
fdec_event_t fdec_feed_byte(fdec_t *d, uint8_t b, uint32_t now_ms);
/* Inter-byte timeout check (§6): call periodically; strictly greater than
 * 100 ms between adjacent bytes of a frame drops the half-frame. */
fdec_event_t fdec_tick(fdec_t *d, uint32_t now_ms);
uint8_t      fdec_in_frame(const fdec_t *d);

#endif /* FRAME_DECODER_H */
