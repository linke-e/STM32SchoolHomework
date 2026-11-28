/**
 * app_tx.h — frame send helper: bounded payload build + frame encode +
 * TX queue push, with the transport-layer frame sequence auto-increment
 * (uint16, wraps; a resent command still gets a new header sequence,
 * UART_PROTOCOL §2.1).
 */
#ifndef APP_TX_H
#define APP_TX_H

#include <stdint.h>
#include "protocol/messages.h"

/* Build payload via fn into the bounded builder buffer, encode a frame of
 * `type` and queue it. Returns 1 queued, 0 dropped (overflow or queue
 * full; never a partial frame, §5). */
uint8_t app_tx_send(uint8_t msg_type, uint16_t (*build)(char *, uint16_t));

/* convenience wrappers */
uint8_t app_tx_telemetry(uint32_t seq, uint32_t uptime,
                         const sensor_sample_t *s, uint8_t n);
uint8_t app_tx_heartbeat(uint32_t uptime, const diag_counters_t *cnt);
uint8_t app_tx_device_info(void);
uint8_t app_tx_sensor_status(uint32_t uptime, const sensor_sample_t *s, uint8_t n);
uint8_t app_tx_response(const char *cmd_id, resp_result_t res, int32_t code,
                        const char *msg, uint8_t with_applied,
                        uint32_t applied_ms);

#endif /* APP_TX_H */
