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

const sensor_sample_t *smgr_sample(uint8_t idx)
{
    /* contiguous pair: msg_build_* uses s[i] array semantics over the
     * returned base pointer, so both entries live in ONE array */
    static sensor_sample_t pair[2];
    pair[0] = mk_dht(); pair[1] = mk_bh_err();
    if (polluted_mode) {          /* pollute regardless of requested idx */
        /* (the sample BASE is returned; msg_build_* reads s[i] across it) */
        /* simulate a stack-smashed ent[1].last (M3 finding): garbage
         * identity pointers, illegal enum, Flash-address error code —
         * readable memory so the host does not fault */
        static char g_id[7] = {(char)1,(char)7,(char)0xDA,(char)'E',
                               (char)1,(char)0xD1,0};
        static char g_ty[3] = {0x60,0x62,0};
        pair[1].id = g_id;
        pair[1].type = g_ty;
        pair[1].status = (sensor_status_t)3;
        pair[1].error_code = 0x08003664;
        pair[1].error_message = "";
    }
    return &pair[idx];
}
