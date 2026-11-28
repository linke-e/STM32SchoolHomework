/**
 * sensor_manager.c — sampling cycle state machine (see header).
 */
#include "sensor_manager.h"
#include "dht22.h"
#include "bh1750.h"
#include "../app_config.h"

typedef struct {
    const sensor_driver_t *drv;
    sensor_sample_t last;
    uint8_t         pending;      /* in the current cycle */
    uint8_t         ever_done;    /* completed at least one poll=1 */
} smgr_entry_t;

static smgr_entry_t ent[2];
static const uint8_t ENTRIES = 2;

static uint32_t period_ms = APP_SAMPLING_DEFAULT_MS;
static uint32_t seq_u32 = 0;            /* business sampling counter (uint32, wraps) */
static uint32_t t_last_cycle = 0;
static uint8_t  cycle_active = 0;
static uint32_t t_cycle_start = 0;

static smgr_cycle_done_t      cb_cycle_done = 0;
static smgr_status_changed_t  cb_status_chg = 0;

void smgr_boot(void)
{
    static const sensor_driver_t *const drivers[2] = { &dht22_driver, &bh1750_driver };
    uint8_t i;

    for (i = 0; i < ENTRIES; i++) {
        ent[i].drv = drivers[i];
        ent[i].last.id = drivers[i]->id;
        ent[i].last.type = drivers[i]->type;
        ent[i].last.status = SENSOR_ST_UNAVAILABLE;
        ent[i].last.error_code = SENSOR_ERR_UNAVAILABLE;
        ent[i].last.error_message = "not detected";
        ent[i].last.has_temp = 0;
        ent[i].last.has_hum = 0;
        ent[i].last.has_lux = 0;
        ent[i].last.temp_c_t = 0;
        ent[i].last.hum_rh_t = 0;
        ent[i].last.lux_t = 0;
        ent[i].pending = 0;
        ent[i].ever_done = 0;
        if (drivers[i]->init(0) != 0u) {
            /* driver reported absent/undetectable at init */
            ent[i].last.status = SENSOR_ST_UNAVAILABLE;
            ent[i].last.error_code = SENSOR_ERR_UNAVAILABLE;
            ent[i].last.error_message = "not detected";
        } else {
            ent[i].last.status = SENSOR_ST_ERROR;
            ent[i].last.error_code = SENSOR_ERR_READ_FAILED;
            ent[i].last.error_message = "no reading yet";
        }
    }

    /* boot-time blocking probe for DHT22 so the startup SENSOR_STATUS
     * frame carries an honest initial state (blocking before the main
     * loop is acceptable; ~30 ms worst case) */
    {
        sensor_sample_t probe;
        (void)dht22_probe_blocking(&probe);
        ent[0].last = probe;
    }
}

static void finish_cycle(uint32_t now)
{
    uint8_t i;

    for (i = 0; i < ENTRIES; i++) {
        if (ent[i].pending != 0u) {
            ent[i].drv->force_timeout(now, &ent[i].last);
        }
    }
    cycle_active = 0;
    seq_u32++;                          /* wraps naturally (uint32) */
    if (cb_cycle_done != 0) {
        cb_cycle_done(seq_u32, now);
    }
    /* the app deduplicates against its last-sent status snapshot and
     * emits a SENSOR_STATUS frame only on a real transition (§3) */
    if (cb_status_chg != 0) {
        cb_status_chg(now);
    }
}

void smgr_start(uint32_t p_ms, uint32_t now)
{
    period_ms = p_ms;
    t_last_cycle = now;
    cycle_active = 0;
}

void smgr_set_period(uint32_t p_ms, uint32_t now)
{
    smgr_start(p_ms, now);
}

uint32_t smgr_period(void)
{
    return period_ms;
}

void smgr_service(uint32_t now)
{
    uint8_t i;
    uint8_t all_done;

    if (cycle_active == 0u) {
        if ((uint32_t)(now - t_last_cycle) >= period_ms) {
            /* start a new cycle */
            t_last_cycle = now;
            t_cycle_start = now;
            cycle_active = 1;
            for (i = 0; i < ENTRIES; i++) {
                ent[i].pending = 1;
                ent[i].drv->kick(now);
            }
        }
        return;
    }

    /* cycle in progress: poll drivers */
    all_done = 1;
    for (i = 0; i < ENTRIES; i++) {
        if (ent[i].pending != 0u) {
            sensor_sample_t out;
            if (ent[i].drv->poll(now, &out) == 1u) {
                ent[i].last = out;
                ent[i].pending = 0;
                ent[i].ever_done = 1;
            } else {
                all_done = 0;
            }
        }
    }
    if (all_done != 0u) {
        finish_cycle(now);
        return;
    }
    if ((uint32_t)(now - t_cycle_start) > (uint32_t)APP_CYCLE_DEADLINE_MS) {
        finish_cycle(now);
    }
}

const sensor_sample_t *smgr_sample(uint8_t idx)
{
    return (idx < ENTRIES) ? &ent[idx].last : 0;
}

uint8_t smgr_count(void)
{
    return ENTRIES;
}

uint32_t smgr_sequence(void)
{
    return seq_u32;
}

void smgr_on_cycle_done(smgr_cycle_done_t cb)      { cb_cycle_done = cb; }
void smgr_on_status_changed(smgr_status_changed_t cb) { cb_status_chg = cb; }
