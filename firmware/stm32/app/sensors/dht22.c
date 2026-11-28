/**
 * dht22.c — DHT22 driver: timing read, checksum, registry range check.
 *
 * Range duty (DATA_SCHEMA §2, driver side is the enforcement point): an
 * out-of-range reading marks the sensor status=error/2002 and the sample
 * carries no values — never 0, never a stale value.
 *
 * The driver enforces the >= 2000 ms read interval (UART_PROTOCOL §7 /
 * HARDWARE §5) by refusing to start a new read sooner than that after
 * the previous ATTEMPT (successful or not).
 */
#include "dht22.h"
#include "../bsp/bsp_dht.h"
#include "../app_config.h"
#include "stm32f1xx_hal.h"

typedef enum {
    DS_IDLE = 0,
    DS_START_LOW,
    DS_CAPTURING,
} dht_state_t;

static dht_state_t ds = DS_IDLE;
static uint32_t t_phase;
static uint32_t last_attempt_ms;
static uint8_t  first_attempt = 1;

static void fill_error(sensor_sample_t *o, int32_t code, const char *msg)
{
    o->id = APP_SENSOR_ID_DHT22;
    o->type = APP_SENSOR_TYPE_DHT22;
    o->status = SENSOR_ST_ERROR;
    o->error_code = code;
    o->error_message = msg;
    o->has_temp = 0;
    o->has_hum = 0;
    o->has_lux = 0;
    o->temp_c_t = 0;
    o->hum_rh_t = 0;
    o->lux_t = 0;
}

static void fill_ok(sensor_sample_t *o, uint16_t hum_raw, uint16_t temp_raw,
                    uint8_t neg)
{
    int32_t hum_t = (int32_t)hum_raw;                /* tenths of %RH  */
    int32_t temp_t = (int32_t)temp_raw;              /* tenths of degC */
    if (neg) {
        temp_t = -temp_t;
    }
    /* driver-side range enforcement (DATA_SCHEMA §2 registry) */
    if (temp_t < APP_RANGE_TEMP_MIN_T || temp_t > APP_RANGE_TEMP_MAX_T ||
        hum_t < APP_RANGE_HUM_MIN_T || hum_t > APP_RANGE_HUM_MAX_T) {
        fill_error(o, SENSOR_ERR_VALUE_OUT_OF_RANGE, "value out of range");
        return;
    }
    o->id = APP_SENSOR_ID_DHT22;
    o->type = APP_SENSOR_TYPE_DHT22;
    o->status = SENSOR_ST_OK;
    o->error_code = SENSOR_ERR_OK;
    o->error_message = 0;
    o->has_temp = 1;
    o->temp_c_t = temp_t;
    o->has_hum = 1;
    o->hum_rh_t = hum_t;
    o->has_lux = 0;
    o->lux_t = 0;
}

static uint8_t dht_init(uint32_t now)
{
    (void)now;
    bsp_dht_init();
    first_attempt = 1;
    ds = DS_IDLE;
    return 0;   /* presence is proven by the first read; init succeeds */
}

static void dht_kick(uint32_t now)
{
    if (ds != DS_IDLE) {
        return;
    }
    if (first_attempt == 0u &&
        (uint32_t)(now - last_attempt_ms) < (uint32_t)APP_DHT22_MIN_INTERVAL_MS) {
        return;     /* min-interval guard (UART_PROTOCOL §7) */
    }
    first_attempt = 0;
    last_attempt_ms = now;
    bsp_dht_start_low();
    ds = DS_START_LOW;
    t_phase = now;
}

static uint8_t dht_poll(uint32_t now, sensor_sample_t *out)
{
    uint16_t e[BSP_DHT_EDGES_MAX];
    uint8_t n;
    uint16_t hum_raw, temp_raw;
    uint8_t neg;

    switch (ds) {
    case DS_START_LOW:
        if ((uint32_t)(now - t_phase) >= 20u) {
            bsp_dht_begin_capture();
            ds = DS_CAPTURING;
            t_phase = now;
        }
        return 0;

    case DS_CAPTURING:
        n = bsp_dht_edge_count();
        if (n >= 84u) {
            n = bsp_dht_take_edges(e, (uint8_t)sizeof(e) / sizeof(e[0]));
            bsp_dht_idle();
            ds = DS_IDLE;
            if (bsp_dht_decode(e, n, &hum_raw, &temp_raw, &neg) == 0u) {
                fill_ok(out, hum_raw, temp_raw, neg);
            } else {
                fill_error(out, SENSOR_ERR_READ_FAILED, "timing/checksum fail");
            }
            return 1;
        }
        if ((uint32_t)(now - t_phase) > 8u) {
            bsp_dht_idle();
            ds = DS_IDLE;
            fill_error(out, SENSOR_ERR_READ_FAILED, "no response");
            return 1;
        }
        return 0;

    default:
        return 0;
    }
}

static void dht_force_timeout(uint32_t now, sensor_sample_t *out)
{
    (void)now;
    if (ds != DS_IDLE) {
        bsp_dht_idle();
        ds = DS_IDLE;
    }
    fill_error(out, SENSOR_ERR_READ_FAILED, "sampling cycle timeout");
}

const sensor_driver_t dht22_driver = {
    APP_SENSOR_ID_DHT22, APP_SENSOR_TYPE_DHT22,
    dht_init, dht_kick, dht_poll, dht_force_timeout,
};

uint8_t dht22_probe_blocking(sensor_sample_t *out)
{
    uint32_t t0 = HAL_GetTick();
    dht_init(t0);
    dht_kick(t0);
    for (;;) {
        uint32_t now = HAL_GetTick();
        if (dht_poll(now, out) == 1u) {
            return (uint8_t)(out->status == SENSOR_ST_OK ? 0u : 1u);
        }
        if ((uint32_t)(now - t0) > 60u) {
            dht_force_timeout(now, out);
            return 1;
        }
    }
}
