/**
 * stub_target.c — host-test replacements for target-only translation
 * units (app_port, bsp_dbg, uart_txq capture, sensor manager stub).
 *
 * Owns firmware/stm32/**, Agent 01. SIMULATED tests only.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../app/app_port.h"
#include "../app/bsp/uart_txq.h"
#include "../app/bsp/bsp_dbg.h"

/* ---- time source driven by the vector runner ---- */
static uint32_t g_now_ms = 0;
uint32_t bsp_dbg_now(void) { return g_now_ms; }
void stub_set_now(uint32_t ms) { g_now_ms = ms; }

/* ---- app_port no-ops (single-threaded host) ---- */
void app_port_enter(void) {}
void app_port_exit(void) {}

/* ---- debug no-ops ---- */
void bsp_dbg_line(const char *s) { (void)s; }
void bsp_dbg_u32(const char *l, uint32_t v) { (void)l; (void)v; }

/* ---- TX capture -------------------------------------------------------
 * The PRODUCT uart_txq.c is compiled into the host build (CR-T01-4 judge);
 * this stub replaces only its hardware dependency (bsp_uart):
 * bsp_uart_start_tx captures every DMA hand-off for assertions.        ---- */
#define STUB_TX_MAX 16
static uint8_t  tx_store[STUB_TX_MAX][600];
static uint16_t tx_len[STUB_TX_MAX];
static int      tx_n = 0;
static uint8_t  cap_buf[600];
static uint16_t cap_len = 0;

/* product uart_txq.c provides utx_init/utx_push/utx_kick/utx_on_tx_complete;
 * the host has no DMA ISR — TX completion is driven by the harness. */
uint8_t bsp_uart_tx_busy(void) { return 0; }   /* DMA always idle on host */
void bsp_uart_start_tx(const uint8_t *buf, uint16_t len)
{
    if (len <= sizeof(cap_buf)) {
        memcpy(cap_buf, buf, len);
        cap_len = len;
    } else {
        cap_len = 0;
    }
    if (tx_n < STUB_TX_MAX && len <= 600u) {
        memcpy(tx_store[tx_n], buf, len);
        tx_len[tx_n] = len;
        tx_n++;
    }
}
int stub_tx_count(void) { return tx_n; }
const uint8_t *stub_tx_frame(int i) { return tx_store[i]; }
uint16_t stub_tx_len(int i) { return tx_len[i]; }
void stub_tx_clear(void)
{
    tx_n = 0;
    cap_len = 0;
}
const uint8_t *stub_cap_buf(void) { return cap_buf; }
uint16_t stub_cap_len(void) { return cap_len; }

/* ---- sensor manager stubs (hardware-free; used by command_handler) ---- */
#include "../app/sensors/sensor.h"
#include "../app/sensors/sensor_manager.h"
#include "../app/app_config.h"

static uint32_t g_period = APP_SAMPLING_DEFAULT_MS;
void smgr_set_period(uint32_t p, uint32_t now) { (void)now; g_period = p; }
uint32_t smgr_period(void) { return g_period; }
uint32_t stub_mgr_period(void) { return g_period; }
uint8_t smgr_count(void) { return 2; }

static sensor_sample_t mk_dht(void)
{
    sensor_sample_t s;
    memset(&s, 0, sizeof(s));
    s.id = "sensor_001"; s.type = "DHT22";
    s.status = SENSOR_ST_OK; s.error_code = 0;
    s.has_temp = 1; s.temp_c_t = 256;   /* 25.6 */
    s.has_hum = 1; s.hum_rh_t = 623;    /* 62.3 */
    return s;
}
static sensor_sample_t mk_bh_err(void)
{
    sensor_sample_t s;
    memset(&s, 0, sizeof(s));
    s.id = "sensor_002"; s.type = "BH1750";
    s.status = SENSOR_ST_ERROR; s.error_code = 2001;
    s.error_message = "i2c nack";
    return s;
}
static uint8_t polluted_mode = 0;
void stub_set_polluted(uint8_t on)
{
    polluted_mode = on;
    fprintf(stderr, "STUB: polluted_mode=%u\n", (unsigned)polluted_mode); fflush(stderr);
}

/* CR-T01-54-A: mirror the TARGET storage layout — each sensor's sample
 * lives INSIDE a per-sensor entry (driver pointer in front, cycle state
 * bytes behind), so consecutive samples are NOT adjacent. On target
 * sizeof(smgr_entry_t)=52 vs sizeof(sensor_sample_t)=44; here the entry
 * stride is likewise != sizeof(sensor_sample_t). Any egress caller that
 * reintroduces the CR-T01-54 bug (passing smgr_sample(0) as an array
 * base) reads out-of-entry bytes for slot 1 — id/type become NULL and
 * the egress gate downgrades to sensor_corrupt, which the runner case
 * cmd_egress_identity_crt0154a asserts as failure. drv stays NULL: the
 * correct path never dereferences it, and the buggy path trips the
 * gate's NULL checks BEFORE any strcmp (no host fault). */
typedef struct {
    const sensor_driver_t *drv;
    sensor_sample_t       last;
    uint8_t               pending;
    uint8_t               ever_done;
} host_smgr_entry_t;

static host_smgr_entry_t g_slots[2];

const sensor_sample_t *smgr_sample(uint8_t idx)
{
    g_slots[0].last = mk_dht();
    g_slots[1].last = mk_bh_err();
    if (polluted_mode) {          /* pollute regardless of requested idx */
        /* simulate a stack-smashed ent[1].last (M3 finding): garbage
         * identity pointers, illegal enum, Flash-address error code —
         * readable memory so the host does not fault */
        static char g_id[7] = {(char)1,(char)7,(char)0xDA,(char)'E',
                               (char)1,(char)0xD1,0};
        static char g_ty[3] = {0x60,0x62,0};
        g_slots[1].last.id = g_id;
        g_slots[1].last.type = g_ty;
        g_slots[1].last.status = (sensor_status_t)3;
        g_slots[1].last.error_code = 0x08003664;
        g_slots[1].last.error_message = "";
    }
    return &g_slots[idx].last;
}

/* CR-T01-54: product call sites feed egress builders via the snapshot
 * copy; stub mirrors the product contract (copy out of internal storage,
 * pollution included). */
uint8_t smgr_snapshot(sensor_sample_t *out, uint8_t max)
{
    uint8_t i;
    uint8_t n = smgr_count();

    if (n > max) {
        n = max;
    }
    for (i = 0; i < n; i++) {
        out[i] = *smgr_sample(i);
    }
    return n;
}

/* ---- CR-T01-54-A-2: app_main.c is compiled into the harness TU; these
 * product entry points need host stubs. The smgr_on_* registrations are
 * no-ops because the harness drives the app_main statics directly
 * (EGTEL/EGSTA); smgr_boot is a no-op because smgr_sample() rebuilds
 * both slots on every call. ---- */
void bsp_dbg_init(void) { }
void bsp_uart_init(void) { }
uint8_t app_selftest_run(void) { return 0u; }   /* boot gate passes */
void smgr_boot(void) { }
void smgr_start(uint32_t period_ms, uint32_t now) { (void)period_ms; (void)now; }
void smgr_service(uint32_t now) { (void)now; }
void smgr_on_cycle_done(smgr_cycle_done_t cb) { (void)cb; }
void smgr_on_status_changed(smgr_status_changed_t cb) { (void)cb; }
