/**
 * bsp_dbg.c — debug console on USART2 (poll TX, no interrupts).
 */
#include "bsp_dbg.h"
#include "bsp_handles.h"
#include "main.h"
#include "stm32f1xx_hal.h"

uint32_t bsp_dbg_now(void)
{
    return HAL_GetTick();
}

#if APP_DEBUG_UART

void bsp_dbg_init(void)
{
    /* USART2 is initialized by MX_USART2_UART_Init in main.c */
}

void bsp_dbg_line(const char *s)
{
    while (*s != 0) {
        uint8_t c = (uint8_t)*s++;
        (void)HAL_UART_Transmit(&huart2, &c, 1, 5);
    }
    {
        uint8_t crlf[2] = { '\r', '\n' };
        (void)HAL_UART_Transmit(&huart2, crlf, 2, 5);
    }
}

void bsp_dbg_u32(const char *label, uint32_t v)
{
    char buf[10];
    uint8_t i = 0;
    bsp_dbg_line(label);
    if (v == 0u) {
        buf[i++] = '0';
    }
    while (v != 0u && i < sizeof(buf)) {
        buf[i++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (i > 0u) {
        uint8_t c = (uint8_t)buf[--i];
        (void)HAL_UART_Transmit(&huart2, &c, 1, 5);
    }
    bsp_dbg_line("");
}
#endif /* APP_DEBUG_UART */
