/**
 * entry_integrity.c — canonical-attribution self-check (see header).
 * Basis: ADR-0007 (REVIEW_T01-005 §4); DATA_SCHEMA v1.2.1 §1/§3/§5.
 */
#include "entry_integrity.h"
#include "../app_config.h"
#include <string.h>
#include <stdio.h>

/* sensor-layer registered codes (DATA_SCHEMA §5, Agent 01 range) */
static int code_registered(int32_t code)
{
    return (code == 0 || code == 2001 || code == 2002 || code == 2003);
}

uint8_t entry_integrity_check(sensor_sample_t *s, const entry_canon_t *canon,
                              uint8_t slot, entry_log_fn log)
{
    uint8_t bad = 0;

    if (s->id == 0 || s->type == 0 ||
        strcmp(s->id, canon->id) != 0 || strcmp(s->type, canon->type) != 0) {
        bad = 1;
    }
    if (s->status != SENSOR_ST_OK && s->status != SENSOR_ST_ERROR &&
        s->status != SENSOR_ST_UNAVAILABLE) {
        bad = 1;
    }
    /* status==ok ⇔ error_code==0 (DATA_SCHEMA §5, frozen) */
    if ((s->status == SENSOR_ST_OK) != (s->error_code == 0)) {
        bad = 1;
    }
    /* unavailable ⇒ 2003 */
    if (s->status == SENSOR_ST_UNAVAILABLE && s->error_code != 2003) {
        bad = 1;
    }
    /* unregistered codes must not leak to the wire (§8.2 blind spot) */
    if (!code_registered(s->error_code)) {
        bad = 1;
    }
    if (bad == 0u) {
        return 0;
    }

    /* canonical attribution: rewrite to the slot's flash-constant identity */
    s->id = canon->id;
    s->type = canon->type;
    s->status = SENSOR_ST_ERROR;
    s->error_code = SENSOR_ERR_READ_FAILED;         /* 2001 */
    s->error_message = "corrupt entry";
    s->has_temp = 0;
    s->has_hum = 0;
    s->has_lux = 0;
    s->temp_c_t = 0;
    s->hum_rh_t = 0;
    s->lux_t = 0;
    if (log != 0) {
        char line[80];
        /* slot-tagged, ASCII only; PA2 debug console (firmware-internal
         * observability — MUST NOT touch the UART §6.2 five counters) */
        (void)snprintf(line, sizeof(line),
                       "smgr: ent[%u] corrupt entry rewritten (canonical %s)",
                       (unsigned)slot, canon->id);
        log(line);
    }
    return 1;
}
