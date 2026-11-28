/**
 * frame_encoder.c — UART frame builder.
 * Basis: UART_PROTOCOL.md v1.2 §2 (frame layout), §2.2 (CRC scope and
 * byte order). All multi-byte integers little-endian; CRC low byte first.
 */
#include "frame_encoder.h"
#include "crc16.h"

uint16_t frame_encode_ex(uint8_t type, uint16_t seq, uint8_t flags,
                         const uint8_t *payload, uint16_t payload_len,
                         uint8_t *out, uint16_t out_cap)
{
    uint16_t total = (uint16_t)(FRAME_MIN_LEN + payload_len);
    uint16_t crc;
    uint16_t i;
    uint16_t p = 0;

    if (payload_len > FRAME_MAX_PAYLOAD || total > out_cap) {
        return 0;
    }

    out[p++] = 0xAAu;                       /* SOF */
    out[p++] = 0x55u;
    out[p++] = FRAME_VERSION;
    out[p++] = type;
    out[p++] = flags;                       /* V1.0 reserved, send 0x00 */
    out[p++] = (uint8_t)(seq & 0xFFu);      /* sequence, LE */
    out[p++] = (uint8_t)((seq >> 8) & 0xFFu);
    out[p++] = (uint8_t)(payload_len & 0xFFu); /* payload_length, LE */
    out[p++] = (uint8_t)((payload_len >> 8) & 0xFFu);

    for (i = 0; i < payload_len; i++) {
        out[p++] = payload[i];
    }

    /* CRC over version .. last payload byte (§2.2), LSB on wire */
    crc = crc16_modbus(&out[2], (uint16_t)(total - 4u));
    out[p++] = (uint8_t)(crc & 0xFFu);
    out[p++] = (uint8_t)((crc >> 8) & 0xFFu);

    return total;
}
