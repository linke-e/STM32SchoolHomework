/**
 * diag.h — the five frozen diagnostic counters (UART_PROTOCOL v1.2 §6.2).
 *
 * All uint32, wrap-around without error. Attribution rules (§6.1/§6.2):
 *   crc_errors      per frame whose CRC field fails
 *   length_errors   per frame with payload_length > 512 (rejected at header)
 *   unknown_type    per frame, CRC valid but message_type unknown
 *   dropped_frames  per frame: version error; payload validation failure
 *                   (including COMMAND frames with unusable command_id);
 *                   per half-frame dropped by inter-byte timeout
 *   buffer_overflow per overflow episode on the RX ring ("bytes dropped
 *                   because the ring cannot accept" until the parser drains
 *                   and recovers), counted on the ISR side
 * Noise bytes that never form an SOF are not counted.
 */
#ifndef DIAG_H
#define DIAG_H

#include <stdint.h>

typedef struct {
    uint32_t crc_errors;
    uint32_t length_errors;
    uint32_t unknown_type;
    uint32_t dropped_frames;
    uint32_t buffer_overflow;
} diag_counters_t;

#endif /* DIAG_H */
