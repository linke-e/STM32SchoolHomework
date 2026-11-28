/**
 * stub_target.c — host-test replacements for target-only translation
 * units (app_port, bsp_dbg, uart_txq capture, sensor manager stub).
 *
 * Owns firmware/stm32/**, Agent 01. SIMULATED tests only.
 */
#include <stdint.h>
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

/* ---- TX queue capture (records queued frames for assertions) ---- */
#define STUB_TX_MAX 16
static uint8_t  tx_store[STUB_TX_MAX][600];
static uint16_t tx_len[STUB_TX_MAX];
static int      tx_n = 0;
static uint8_t  tx_busy_flag = 0;

void utx_init(void) { tx_n = 0; tx_busy_flag = 0; }
uint8_t utx_push(const uint8_t *frame, uint16_t len)
{
    if (tx_n >= STUB_TX_MAX || len > 600u) return 0;
    memcpy(tx_store[tx_n], frame, len);
    tx_len[tx_n] = len;
    tx_n++;
    return 1;
}
void utx_kick(void) {}
void utx_on_tx_complete(void) {}
uint32_t utx_dropped_count(void) { return 0; }
uint8_t bsp_uart_tx_busy(void) { return tx_busy_flag; }
int stub_tx_count(void) { return tx_n; }
const uint8_t *stub_tx_frame(int i) { return tx_store[i]; }
uint16_t stub_tx_len(int i) { return tx_len[i]; }
void stub_tx_clear(void) { tx_n = 0; }

/* ---- sensor manager stubs (hardware-free; used by command_handler) ---- */
#include "../app/sensors/sensor.h"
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
const sensor_sample_t *smgr_sample(uint8_t idx)
{
    static sensor_sample_t a, b;
    a = mk_dht(); b = mk_bh_err();
    return idx ? &b : &a;
}
