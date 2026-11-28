/**
 * frame_encoder.h — UART frame builder (UART_PROTOCOL v1.2 §2/§2.2).
 *
 * Frame: SOF AA 55 | version 0x01 | type | flags 0x00 | seq u16 LE |
 *        payload_length u16 LE | payload | crc16 LSB-first.
 * The header `sequence` is the transport-layer counter: the application
 * passes the value it wants (auto-increment wrapper lives in the app);
 * resending the same command still uses a new header sequence.
 */
#ifndef FRAME_ENCODER_H
#define FRAME_ENCODER_H

#include <stdint.h>

#define FRAME_VERSION     0x01u   /* frozen wire identity */
#define FRAME_MAX_PAYLOAD 512u    /* frozen */
#define FRAME_MIN_LEN     11u     /* 2 SOF + 7 header + 2 CRC, empty payload */
#define FRAME_MAX_LEN     523u    /* frozen: 2+1+1+1+2+2+512+2 */

/* Encode one frame into `out`. Returns total frame length (>0) or 0 on
 * error (payload too large / output buffer too small). */
uint16_t frame_encode_ex(uint8_t type, uint16_t seq, uint8_t flags,
                         const uint8_t *payload, uint16_t payload_len,
                         uint8_t *out, uint16_t out_cap);

#endif /* FRAME_ENCODER_H */
