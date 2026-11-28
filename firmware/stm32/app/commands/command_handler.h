/**
 * command_handler.h — COMMAND payload validation and execution.
 *
 * Basis: UART_PROTOCOL v1.2 §4.4/§4.5, MQTT_PROTOCOL v1.2 §8 (frozen
 * whitelist), DATA_SCHEMA v1.2 §1/§5.
 *
 * Frozen dispatch rules (§4.5):
 *  - payload not valid JSON/UTF-8, or command_id missing/not a string/
 *    not matching the ID format: frame is DROPPED and counted in
 *    dropped_frames; NO response (nothing to correlate);
 *  - command_id valid but other content invalid (unknown command,
 *    missing/wrong-typed parameters, key-set mismatch, out of range):
 *    `rejected` RESPONSE with 1001/1002/1003;
 *  - set_sampling_interval success applies the new period immediately
 *    and the RESPONSE carries applied.interval_ms;
 *  - get_device_info / get_sensor_status cause the corresponding message
 *    frame to be sent (they are snapshots, not RESPONSE payloads);
 *  - duplicate command_ids are re-executed (whitelist is idempotent);
 *  - the 1000 ms execution budget (§7) is a hard backstop: if exceeded,
 *    the response becomes error/1005 (defensive; the synchronous path
 *    completes in well under a millisecond).
 */
#ifndef COMMAND_HANDLER_H
#define COMMAND_HANDLER_H

#include <stdint.h>
#include "../protocol/diag.h"

/* Called from the UART link dispatcher for COMMAND frames.
 * Returns 1 = frame consumed (response/info frames may have been queued),
 * 0 = payload rejected (caller counts dropped_frames). */
uint8_t cmd_handle_command(const uint8_t *payload, uint16_t len,
                           uint32_t frame_completed_ms,
                           const diag_counters_t *diag);

#endif /* COMMAND_HANDLER_H */
