/**
 * sensor_manager.h — non-blocking sampling orchestration.
 *
 * Drives the registered drivers through one measurement cycle per
 * sampling period (2000..3600000 ms, command-modifiable), enforces a
 * per-cycle deadline, and hands completed samples to the application.
 * A cycle that completes increments the business-layer sequence counter
 * (uint32, wrapping) even when every sensor failed — "每完成一次采样
 * 自增" (UART_PROTOCOL §2.1).
 */
#ifndef SENSOR_MANAGER_H
#define SENSOR_MANAGER_H

#include <stdint.h>
#include "sensor.h"

typedef void (*smgr_cycle_done_t)(uint32_t seq, uint32_t at_ms);
typedef void (*smgr_status_changed_t)(uint32_t at_ms);   /* any sensor */

/* boot: init drivers, fill initial samples (blocking probes allowed) */
void     smgr_boot(void);
/* start periodic sampling; period already validated (2000..3600000) */
void     smgr_start(uint32_t period_ms, uint32_t now);
void     smgr_set_period(uint32_t period_ms, uint32_t now);
uint32_t smgr_period(void);
/* main-loop service; invokes the registered callbacks */
void     smgr_service(uint32_t now);
/* last completed sample of ONE slot — single-element access only.
 * CR-T01-54: this is a SPARSE member address (&ent[idx].last, stride of
 * the whole smgr_entry_t); it must NEVER be passed as the base of a
 * sensor_sample_t[] — egress builders walk that array with
 * sizeof(sensor_sample_t) stride, so sensors[1] lands one stride short
 * (inside ent[0]'s tail bytes): its id reads entry-tail bytes and its
 * type reads ent[1].drv (BH1750 permanently corrupt on target). */
const sensor_sample_t *smgr_sample(uint8_t idx);
/* CR-T01-54: copy the entries into a CONTIGUOUS caller-owned array —
 * the only sanctioned way to feed app_tx/msg_build (array semantics).
 * Returns the number of entries written (<= max). */
uint8_t  smgr_snapshot(sensor_sample_t *out, uint8_t max);
uint8_t  smgr_count(void);
uint32_t smgr_sequence(void);

void     smgr_on_cycle_done(smgr_cycle_done_t cb);
void     smgr_on_status_changed(smgr_status_changed_t cb);

#endif /* SENSOR_MANAGER_H */
