/**
 * bsp_uart.h — USART1 hardware glue (ISR entry points, DMA TX setup).
 *
 * RX design: per-byte interrupt. The ISR path is only
 * "push byte to ring + re-arm" (UART_PROTOCOL §11: keep the RX ISR very
 * short; this is the R9 mitigation — no long critical sections anywhere,
 * so DHT22 edge capture never delays a 115200-baud byte beyond its 87 µs
 * window).
 *
 * TX design: DMA1_Channel4 in normal mode, fed from the bounded slot
 * queue. The DMA channel, its NVIC line and the peripheral IRQ enables
 * are configured here in code — the .ioc covers clocks/pins/core
 * peripherals; see the delivery report for the documented split.
 */
#ifndef BSP_UART_H
#define BSP_UART_H

#include <stdint.h>

void     bsp_uart_init(void);
uint8_t  bsp_uart_tx_busy(void);                    /* HAL DMA TX active  */
void     bsp_uart_start_tx(const uint8_t *buf, uint16_t len);
uint32_t bsp_uart_hw_error_count(void);

#endif /* BSP_UART_H */
