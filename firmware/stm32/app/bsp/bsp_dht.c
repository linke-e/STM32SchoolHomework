/**
 * bsp_dht.c — DHT22 timing capture.
 */
#include "bsp_dht.h"
#include "bsp_handles.h"
#include "main.h"
#include "stm32f1xx_hal.h"
#include "../app_config.h"

static volatile bsp_dht_state_t st = BSP_DHT_IDLE;
static volatile uint16_t edges[BSP_DHT_EDGES_MAX];
static volatile uint8_t  edge_n = 0;

void bsp_dht_init(void)
{
    /* TIM4 runs free at 1 MHz (PSC=71 from the .ioc) as the microsecond
     * time base; start the counter (CubeMX only configures it). */
    (void)HAL_TIM_Base_Start(&htim4);
    bsp_dht_idle();
}

bsp_dht_state_t bsp_dht_state(void)
{
    return st;
}

uint16_t bsp_dht_edge_count(void)
{
    return edge_n;
}

void bsp_dht_start_low(void)
{
    GPIO_InitTypeDef g;

    /* open-drain output low: strong start pulse, safe against a sensor
     * that is already driving the line */
    g.Pin   = DHT22_DATA_Pin;
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(DHT22_DATA_GPIO_Port, &g);
    HAL_GPIO_WritePin(DHT22_DATA_GPIO_Port, DHT22_DATA_Pin, GPIO_PIN_RESET);

    edge_n = 0;
    st = BSP_DHT_START_LOW;
}

void bsp_dht_begin_capture(void)
{
    GPIO_InitTypeDef g;

    /* release the line: input with pull-up, both-edge EXTI */
    HAL_GPIO_WritePin(DHT22_DATA_GPIO_Port, DHT22_DATA_Pin, GPIO_PIN_SET);
    g.Pin   = DHT22_DATA_Pin;
    g.Mode  = GPIO_MODE_IT_RISING_FALLING;
    g.Pull  = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(DHT22_DATA_GPIO_Port, &g);

    __disable_irq();
    edge_n = 0;
    __HAL_GPIO_EXTI_CLEAR_IT(DHT22_DATA_Pin);
    st = BSP_DHT_CAPTURING;
    __enable_irq();

    HAL_NVIC_SetPriority(EXTI0_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(EXTI0_IRQn);
}

void bsp_dht_idle(void)
{
    GPIO_InitTypeDef g;

    HAL_NVIC_DisableIRQ(EXTI0_IRQn);
    g.Pin   = DHT22_DATA_Pin;
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(DHT22_DATA_GPIO_Port, &g);
    HAL_GPIO_WritePin(DHT22_DATA_GPIO_Port, DHT22_DATA_Pin, GPIO_PIN_SET);
    st = BSP_DHT_IDLE;
}

uint8_t bsp_dht_take_edges(uint16_t *dst, uint8_t max)
{
    uint8_t i;
    uint8_t n;

    __disable_irq();
    n = edge_n;
    if (n > max) {
        n = max;
    }
    for (i = 0; i < n; i++) {
        dst[i] = edges[i];
    }
    __enable_irq();
    return n;
}

uint8_t bsp_dht_decode(const uint16_t *e, uint8_t n,
                       uint16_t *hum_raw, uint16_t *temp_raw, uint8_t *temp_neg)
{
    uint8_t data[5];
    uint8_t i;
    uint16_t acc = 0;

    if (n < 84u) {
        return 1;
    }
    /* wrap-safe 16-bit deltas (TIM4 is 1 us/tick, wraps at 65.536 ms and
     * a capture window is < 7 ms) */
#define DT(a, b) ((uint16_t)((e)[(b)] - (e)[(a)]))
    /* response: 70..100 us low, 70..100 us high */
    if (DT(0, 1) < 60u || DT(0, 1) > 100u) return 2;
    if (DT(1, 2) < 60u || DT(1, 2) > 100u) return 2;

    for (i = 0; i < 40u; i++) {
        uint16_t low_us  = DT(2 + 2u * i, 3 + 2u * i);
        uint16_t high_us = DT(3 + 2u * i, 4 + 2u * i);
        /* low pulse should be ~50 us; a wildly wrong low pulse indicates
         * a corrupted stream, but the high pulse decides the bit */
        if (low_us > 100u) return 3;
        acc = (uint16_t)(acc << 1);
        if (high_us > 45u) {
            acc |= 1u;
        }
        if ((i & 7u) == 7u) {
            data[i >> 3] = (uint8_t)acc;
            acc = 0;
        }
    }
#undef DT

    {
        uint16_t sum = (uint16_t)(data[0] + data[1] + data[2] + data[3]);
        if ((sum & 0xFFu) != data[4]) {
            return 4;   /* checksum mismatch */
        }
    }
    *hum_raw  = (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
    *temp_raw = (uint16_t)(((uint16_t)data[2] << 8) | data[3]);
    *temp_neg = (uint8_t)((*temp_raw >> 15) & 1u);
    *temp_raw = (uint16_t)(*temp_raw & 0x7FFFu);
    return 0;
}

/* EXTI line 0: timestamp the edge and clear the pending bit — nothing
 * else (the ISR must stay in the low-microsecond range, UART §11). */
void EXTI0_IRQHandler(void)
{
    if (__HAL_GPIO_EXTI_GET_IT(DHT22_DATA_Pin) != RESET) {
        uint16_t t = (uint16_t)(__HAL_TIM_GET_COUNTER(&htim4) & 0xFFFFu);
        __HAL_GPIO_EXTI_CLEAR_IT(DHT22_DATA_Pin);
        if (st == BSP_DHT_CAPTURING && edge_n < BSP_DHT_EDGES_MAX) {
            edges[edge_n++] = t;
        }
    }
}
