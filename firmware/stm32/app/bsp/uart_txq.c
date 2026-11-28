/**
 * uart_txq.c — bounded TX queue.
 */
#include "uart_txq.h"
#include "../app_config.h"
#include "../app_port.h"
#include "bsp_uart.h"

typedef struct {
    uint8_t  data[APP_TX_SLOT_CAP];
    uint16_t len;
    uint8_t  state;      /* 0 free, 1 pending, 2 sending */
} utx_slot_t;

static utx_slot_t slots[APP_TX_QUEUE_SLOTS];
static uint8_t    sending = 0;
static uint32_t   dropped = 0;

void utx_init(void)
{
    uint8_t i;
    for (i = 0; i < APP_TX_QUEUE_SLOTS; i++) {
        slots[i].state = 0;
        slots[i].len = 0;
    }
    sending = 0;
    dropped = 0;
}

uint8_t utx_push(const uint8_t *frame, uint16_t len)
{
    uint8_t i;

    if (len > APP_TX_SLOT_CAP) {
        dropped++;
        return 0;
    }
    APP_ENTER_CRITIC;
    for (i = 0; i < APP_TX_QUEUE_SLOTS; i++) {
        if (slots[i].state == 0u) {
            uint8_t j;
            for (j = 0; j < len; j++) {
                slots[i].data[j] = frame[j];
            }
            slots[i].len = len;
            slots[i].state = 1;     /* pending */
            APP_EXIT_CRITIC;
            return 1;
        }
    }
    APP_EXIT_CRITIC;
    dropped++;
    return 0;
}

void utx_kick(void)
{
    uint8_t i;

    APP_ENTER_CRITIC;
    if (sending || bsp_uart_tx_busy()) {
        APP_EXIT_CRITIC;
        return;
    }
    for (i = 0; i < APP_TX_QUEUE_SLOTS; i++) {
        if (slots[i].state == 1u) {
            slots[i].state = 2;     /* sending */
            sending = 1;
            APP_EXIT_CRITIC;
            bsp_uart_start_tx(slots[i].data, slots[i].len);
            return;
        }
    }
    APP_EXIT_CRITIC;
}

void utx_on_tx_complete(void)
{
    uint8_t i;

    APP_ENTER_CRITIC;
    sending = 0;
    for (i = 0; i < APP_TX_QUEUE_SLOTS; i++) {
        if (slots[i].state == 2u) {
            slots[i].state = 0;
            break;
        }
    }
    APP_EXIT_CRITIC;
}

uint32_t utx_dropped_count(void)
{
    return dropped;
}
