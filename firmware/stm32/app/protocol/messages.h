/**
 * messages.h — UART payload builders for the five STM32-sent message
 * types (UART_PROTOCOL v1.2 §4.1–§4.3, §4.5, §4.6).
 *
 * Each builder writes into the caller's buffer and returns the payload
 * length, or 0 when the bounded write would overflow (§5: a truncated
 * payload is never sent). All strings emitted are printable ASCII.
 */
#ifndef MESSAGES_H
#define MESSAGES_H

#include <stdint.h>
#include "../sensors/sensor.h"
#include "diag.h"

/* message type IDs (§3, frozen) */
#define MSG_TYPE_TELEMETRY      0x01u
#define MSG_TYPE_DEVICE_INFO    0x02u
#define MSG_TYPE_HEARTBEAT      0x03u
#define MSG_TYPE_COMMAND        0x10u   /* ESP -> STM32 */
#define MSG_TYPE_RESPONSE       0x11u
#define MSG_TYPE_SENSOR_STATUS  0x12u

/* RESPONSE result enum (§4.5): success|rejected|error only; `accepted`
 * is deprecated and `timeout` never appears on the UART layer. */
typedef enum {
    RESP_SUCCESS = 0,
    RESP_REJECTED,
    RESP_ERROR,
} resp_result_t;

uint16_t msg_build_telemetry(char *buf, uint16_t cap, uint32_t seq,
                             uint32_t uptime_ms, const sensor_sample_t *sensors,
                             uint8_t n);

uint16_t msg_build_device_info(char *buf, uint16_t cap);

uint16_t msg_build_heartbeat(char *buf, uint16_t cap, uint32_t uptime_ms,
                             const diag_counters_t *cnt);

uint16_t msg_build_sensor_status(char *buf, uint16_t cap, uint32_t uptime_ms,
                                 const sensor_sample_t *sensors, uint8_t n);

/* `applied_interval_ms` is only honoured (and required by §4.5) for
 * RESP_SUCCESS of set_sampling_interval. */
uint16_t msg_build_response(char *buf, uint16_t cap,
                            const char *command_id,
                            resp_result_t result, int32_t error_code,
                            const char *message,
                            uint8_t with_applied, uint32_t applied_interval_ms);

#endif /* MESSAGES_H */
