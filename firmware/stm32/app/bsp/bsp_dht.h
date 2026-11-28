/**
 * bsp_dht.h — DHT22 single-wire timing capture (EXTI0 + TIM4 microsecond
 * time base).
 *
 * R9 mitigation: edges are timestamped in the EXTI ISR (a handful of
 * instructions) and decoded in the main loop; USART1 RX keeps interrupting
 * throughout, so no 87 µs byte window is ever blocked by a long critical
 * section. The pin is driven open-drain for the start pulse and reconfigured
 * as EXTI input with pull-up for the response phase (runtime HAL_GPIO_Init;
 * the .ioc provides the EXTI0 base configuration and label).
 */
#ifndef BSP_DHT_H
#define BSP_DHT_H

#include <stdint.h>

#define BSP_DHT_EDGES_MAX   96u    /* 84 required edges + slack */

typedef enum {
    BSP_DHT_IDLE = 0,        /* line released, capture disarmed        */
    BSP_DHT_START_LOW,       /* host pull-low phase (>= 1 ms, use 20)  */
    BSP_DHT_CAPTURING,       /* EXTI edge capture running              */
} bsp_dht_state_t;

void            bsp_dht_init(void);
void            bsp_dht_start_low(void);          /* enter START_LOW */
void            bsp_dht_begin_capture(void);      /* release line, arm EXTI */
void            bsp_dht_idle(void);               /* release line, disarm */
bsp_dht_state_t bsp_dht_state(void);
uint16_t        bsp_dht_edge_count(void);
/* copy captured edges (microsecond timestamps); returns copied count */
uint8_t         bsp_dht_take_edges(uint16_t *dst, uint8_t max);
/* decode 84 edges into 40 bits + checksum; returns 0 = ok */
uint8_t         bsp_dht_decode(const uint16_t *edges, uint8_t n,
                               uint16_t *hum_raw, uint16_t *temp_raw,
                               uint8_t *temp_neg);

#endif /* BSP_DHT_H */
