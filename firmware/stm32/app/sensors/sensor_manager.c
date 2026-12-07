/**
 * sensor_manager.c — sampling cycle state machine (see header).
 */
#include "sensor_manager.h"
#include "dht22.h"
#include "bh1750.h"
#include "entry_integrity.h"
#include "../bsp/bsp_dbg.h"
#include "../app_config.h"

/* ADR-0007 canonical identity: flash constants, never trusted from RAM
 * copies that a stack overflow may have smashed (M3 finding). */
static const entry_canon_t CANON[2] = {
    { APP_SENSOR_ID_DHT22,  APP_SENSOR_TYPE_DHT22  },
    { APP_SENSOR_ID_BH1750, APP_SENSOR_TYPE_BH1750 },
};

static void smgr_log(const char *line) { bsp_dbg_line(line); }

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
    /* CR-T01-51: verify boot-populated entries as well */
    for (i = 0; i < ENTRIES; i++) {
        (void)entry_integrity_check(&ent[i].last, &CANON[i], i, smgr_log);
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
            /* CR(缺席路径) 防御：预置一个合法条目再交驱动。任何驱动
             * return 1 却未完整填写 out 的路径（或运行期内存破坏残留）
             * 都只会输出合法的 unavailable/2003 条目，绝不产生垃圾
             * sensor_id/type/error_code（否则 ESP 按 §4.1 整帧拒收，
             * 同帧内其他传感器的有效数据一同丢失）。 */
            out.id = ent[i].drv->id;
            out.type = ent[i].drv->type;
            out.status = SENSOR_ST_UNAVAILABLE;
            out.error_code = SENSOR_ERR_UNAVAILABLE;
            out.error_message = "not detected";
            out.has_temp = 0;
            out.has_hum = 0;
            out.has_lux = 0;
            out.temp_c_t = 0;
            out.hum_rh_t = 0;
            out.lux_t = 0;
            if (ent[i].drv->poll(now, &out) == 1u) {
                ent[i].last = out;
                /* ADR-0007 canonical attribution (CR-T01-51): violations
                 * are rewritten in place BEFORE anything can read them
                 * (STATUS command path reads ent[].last at any time). */
                (void)entry_integrity_check(&ent[i].last, &CANON[i], i,
                                            smgr_log);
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

/* CR-T01-54: egress builders require a contiguous sensor_sample_t[];
 * smgr_sample() is a sparse member address (sizeof(smgr_entry_t) stride
 * on target, != sizeof(sensor_sample_t)) — the only sanctioned array
 * feed is this copy. See header. */
uint8_t smgr_snapshot(sensor_sample_t *out, uint8_t max)
{
    uint8_t i;
    uint8_t n = ENTRIES;

    if (n > max) {
        n = max;
    }
    for (i = 0; i < n; i++) {
        out[i] = ent[i].last;
    }
    return n;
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
