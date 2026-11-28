/**
 * bsp_i2c.c — I2C1 glue (interrupt-mode reads; ISR only flags completion).
 */
#include "bsp_i2c.h"
#include "../app_config.h"
#include "bsp_handles.h"
#include "main.h"
#include "stm32f1xx_hal.h"

static uint8_t raw[2];
static volatile uint8_t rx_done = 0;
static volatile uint8_t rx_err = 0;

void bsp_i2c_init(void)
{
    HAL_NVIC_SetPriority(I2C1_EV_IRQn, 4, 0);
    HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_SetPriority(I2C1_ER_IRQn, 4, 0);
    HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);
    rx_done = 0;
    rx_err = 0;
}

uint8_t bsp_i2c_device_ready(void)
{
    return (uint8_t)(HAL_I2C_IsDeviceReady(&hi2c1,
                   (uint16_t)((uint16_t)APP_BH1750_ADDR << 1), 3, 50) == HAL_OK ? 0u : 1u);
}

uint8_t bsp_i2c_write_cmd(uint8_t cmd)
{
    return (uint8_t)(HAL_I2C_Master_Transmit(&hi2c1,
                     (uint16_t)((uint16_t)APP_BH1750_ADDR << 1),
                     &cmd, 1, 50) == HAL_OK ? 0u : 1u);
}

uint8_t bsp_i2c_start_read2(uint8_t addr7)
{
    rx_done = 0;
    rx_err = 0;
    if (HAL_I2C_Master_Receive_IT(&hi2c1,
                                  (uint16_t)((uint16_t)addr7 << 1),
                                  (uint8_t *)raw, 2) != HAL_OK) {
        return 1;
    }
    return 0;
}

void bsp_i2c_poll_flags(uint8_t *done, uint8_t *err)
{
    *done = rx_done;
    *err = rx_err;
}

uint8_t bsp_i2c_last_byte(uint8_t idx)
{
    return (idx < 2u) ? raw[idx] : 0u;
}

void bsp_i2c_clear_flags(void)
{
    rx_done = 0;
    rx_err = 0;
}

void bsp_i2c_abort(void)
{
    (void)HAL_I2C_DeInit(&hi2c1);
    (void)HAL_I2C_Init(&hi2c1);
    bsp_i2c_init();
    rx_done = 0;
    rx_err = 0;
}

/* ------------------------------------------------------------------ */
/* HAL callbacks                                                       */
/* ------------------------------------------------------------------ */

void HAL_I2C_MasterRxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C1) {
        rx_done = 1;
    }
}

void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C1) {
        rx_err = 1;
    }
}

/* ------------------------------------------------------------------ */
/* IRQ handlers (strong overrides; NVIC lines enabled here by design)  */
/* ------------------------------------------------------------------ */

void I2C1_EV_IRQHandler(void)
{
    HAL_I2C_EV_IRQHandler(&hi2c1);
}

void I2C1_ER_IRQHandler(void)
{
    HAL_I2C_ER_IRQHandler(&hi2c1);
}
