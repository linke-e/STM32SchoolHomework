/**
 * uart_txq.h — bounded TX frame queue feeding UART1 TX via DMA.
 *
 * APP_TX_QUEUE_SLOTS slots of APP_TX_SLOT_CAP bytes each. Pushed only from
 * the main loop; completed from the DMA TC interrupt. When all slots are
 * busy the NEWEST frame is dropped and an internal statistic is bumped
 * (this is not one of the five protocol counters; the ESP-side waits and
 * its own link evaluation provide visibility).
 */
#ifndef UART_TXQ_H
#define UART_TXQ_H

#include <stdint.h>

void     utx_init(void);
/* returns 1 = accepted, 0 = dropped (queue full) */
uint8_t  utx_push(const uint8_t *frame, uint16_t len);
/* called by the main loop to (re)start DMA on the next pending slot */
void     utx_kick(void);
/* called from HAL_UART_TxCpltCallback */
void     utx_on_tx_complete(void);
uint32_t utx_dropped_count(void);

#endif /* UART_TXQ_H */
