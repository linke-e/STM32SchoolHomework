/**
 * bh1750.c — BH1750 driver: continuous H-resolution mode, I2C read,
 * registry range check (DATA_SCHEMA §2: 0..54612.5 lx, driver enforces).
 */
#include "bh1750.h"
#include "../bsp/bsp_i2c.h"
#include "../app_config.h"
#include "stm32f1xx_hal.h"

#define BH_CMD_POWER_ON   0x01u
#define BH_CMD_RESET      0x07u
#define BH_CMD_CONT_HRES  0x10u
#define BH_READ_TIMEOUT_MS 50u

typedef enum {
    BS_IDLE = 0,
    BS_BUSY,
} bh_state_t;

static bh_state_t bs = BS_IDLE;
static uint32_t t_start;
static uint8_t  present = 0;
static uint16_t raw;
/* 缺席/退化降级（M3 发现：模块运行中拔出 → NACK/超时 → I2C abort
 * (DeInit/Init 深链) 每周期风暴，放大栈峰值）。连续 3 次读失败降级为
 * unavailable/2003 并停用 I2C；每 60 个采样周期低频重探一次以便
 * 模块重插后自动恢复。 */
#define BH_FAIL_STREAK_LIMIT   3u
#define BH_REPROBE_CYCLES      60u
static uint8_t  fail_streak = 0;
static uint8_t  reprobe_gap = 0;

static void fill_error(sensor_sample_t *o, int32_t code, const char *msg)
{
    o->id = APP_SENSOR_ID_BH1750;
    o->type = APP_SENSOR_TYPE_BH1750;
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

static uint8_t bh_init(uint32_t now)
{
    (void)now;
    bsp_i2c_init();
    if (bsp_i2c_device_ready() != 0u) {
        present = 0;
        return 1;   /* unavailable at init */
    }
    if (bsp_i2c_write_cmd(BH_CMD_POWER_ON) != 0u ||
        bsp_i2c_write_cmd(BH_CMD_RESET) != 0u ||
        bsp_i2c_write_cmd(BH_CMD_CONT_HRES) != 0u) {
        present = 0;
        return 1;
    }
    present = 1;
    fail_streak = 0;
    bs = BS_IDLE;
    return 0;
}

static void bh_kick(uint32_t now)
{
    if (bs != BS_IDLE) {
        return;
    }
    if (present == 0u) {
        /* degraded: low-frequency reprobe (module re-inserted recovery) */
        if (++reprobe_gap < BH_REPROBE_CYCLES) {
            return;
        }
        reprobe_gap = 0;
        if (bsp_i2c_device_ready() != 0u ||
            bsp_i2c_write_cmd(BH_CMD_POWER_ON) != 0u ||
            bsp_i2c_write_cmd(BH_CMD_RESET) != 0u ||
            bsp_i2c_write_cmd(BH_CMD_CONT_HRES) != 0u) {
            return;     /* still absent; stay degraded */
        }
        present = 1;
        fail_streak = 0;
        bs = BS_IDLE;
        return;         /* recovered; first real read next cycle */
    }
    if (bsp_i2c_start_read2(APP_BH1750_ADDR) != 0u) {
        /* HAL busy or bus wedged: report on this poll cycle via timeout */
        bs = BS_BUSY;
        t_start = now;
        return;
    }
    bs = BS_BUSY;
    t_start = now;
}

static uint8_t bh_poll(uint32_t now, sensor_sample_t *out)
{
    if (present == 0u) {
        /* not configured/attached: report honestly, values stay empty */
        out->id = APP_SENSOR_ID_BH1750;
        out->type = APP_SENSOR_TYPE_BH1750;
        out->status = SENSOR_ST_UNAVAILABLE;
        out->error_code = SENSOR_ERR_UNAVAILABLE;
        out->error_message = "not detected";
        out->has_temp = 0;
        out->has_hum = 0;
        out->has_lux = 0;
        out->temp_c_t = 0;
        out->hum_rh_t = 0;
        out->lux_t = 0;
        return 1;
    }
    if (bs != BS_BUSY) {
        return 0;
    }
    {
        uint8_t done, err;
        bsp_i2c_poll_flags(&done, &err);
        if (err != 0u) {
            fill_error(out, SENSOR_ERR_READ_FAILED, "i2c nack");
            bsp_i2c_clear_flags();
            bs = BS_IDLE;
            if (++fail_streak >= BH_FAIL_STREAK_LIMIT) {
                present = 0;   /* degrade: stop I2C attempts (see kick) */
            }
            return 1;
        }
        if (done != 0u) {
            uint32_t hi = bsp_i2c_last_byte(0);
            uint32_t lo = bsp_i2c_last_byte(1);
            int32_t lux_t;
            bsp_i2c_clear_flags();
            bs = BS_IDLE;
            raw = (uint16_t)((hi << 8) | lo);
            /* lux = raw / 1.2 -> tenths: raw*10/12 (max 546125, fits) */
            lux_t = (int32_t)(((uint32_t)raw * 10u) / 12u);
            if (lux_t < APP_RANGE_LUX_MIN_T || lux_t > APP_RANGE_LUX_MAX_T) {
                fill_error(out, SENSOR_ERR_VALUE_OUT_OF_RANGE, "value out of range");
                    return 1;
            }
            out->id = APP_SENSOR_ID_BH1750;
            out->type = APP_SENSOR_TYPE_BH1750;
            out->status = SENSOR_ST_OK;
            out->error_code = SENSOR_ERR_OK;
            out->error_message = 0;
            out->has_temp = 0;
            out->has_hum = 0;
            out->has_lux = 1;
            out->temp_c_t = 0;
            out->hum_rh_t = 0;
            out->lux_t = lux_t;
            fail_streak = 0;
            return 1;
        }
        if ((uint32_t)(now - t_start) > BH_READ_TIMEOUT_MS) {
            bsp_i2c_abort();
            fill_error(out, SENSOR_ERR_READ_FAILED, "i2c timeout");
            bs = BS_IDLE;
            if (++fail_streak >= BH_FAIL_STREAK_LIMIT) {
                present = 0;   /* degrade: stop I2C attempts (see kick) */
            }
            return 1;
        }
    }
    return 0;
}

static void bh_force_timeout(uint32_t now, sensor_sample_t *out)
{
    (void)now;
    if (bs == BS_BUSY) {
        bsp_i2c_abort();
        bs = BS_IDLE;
    }
    if (present == 0u) {
        out->id = APP_SENSOR_ID_BH1750;
        out->type = APP_SENSOR_TYPE_BH1750;
        out->status = SENSOR_ST_UNAVAILABLE;
        out->error_code = SENSOR_ERR_UNAVAILABLE;
        out->error_message = "not detected";
        out->has_temp = 0;
        out->has_hum = 0;
        out->has_lux = 0;
        out->temp_c_t = 0;
        out->hum_rh_t = 0;
        out->lux_t = 0;
    } else {
        fill_error(out, SENSOR_ERR_READ_FAILED, "sampling cycle timeout");
    }
}

const sensor_driver_t bh1750_driver = {
    APP_SENSOR_ID_BH1750, APP_SENSOR_TYPE_BH1750,
    bh_init, bh_kick, bh_poll, bh_force_timeout,
};
