/**
 * bsp_uart.c — USART1 ISR glue and DMA TX bring-up.
 */
#include "bsp_uart.h"
#include "uart_link.h"
#include "uart_txq.h"
#include "bsp_handles.h"
#include "main.h"
#include "stm32f1xx_hal.h"

static uint8_t  rx_byte;
static uint32_t hw_errors = 0;
static uint8_t  tx_active = 0;

/* DMA handle for USART1_TX, linked to huart1 by code (see header note). */
static DMA_HandleTypeDef hdma_usart1_tx;

void bsp_uart_init(void)
{
    /* --- DMA1 Channel4 (USART1_TX, fixed-function mapping on F1) --- */
    __HAL_RCC_DMA1_CLK_ENABLE();
    hdma_usart1_tx.Instance                 = DMA1_Channel4;
    hdma_usart1_tx.Init.Direction           = DMA_MEMORY_TO_PERIPH;
    hdma_usart1_tx.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_usart1_tx.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_usart1_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart1_tx.Init.MemDataAlignment    = DMA_PDATAALIGN_BYTE;
    hdma_usart1_tx.Init.Mode                = DMA_NORMAL;
    hdma_usart1_tx.Init.Priority            = DMA_PRIORITY_LOW;
    (void)HAL_DMA_Init(&hdma_usart1_tx);
    __HAL_LINKDMA(&huart1, hdmatx, hdma_usart1_tx);
    HAL_NVIC_SetPriority(DMA1_Channel4_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel4_IRQn);

    /* --- USART1 interrupts --- */
    HAL_NVIC_SetPriority(USART1_IRQn, 1, 0);    /* highest app priority */
    HAL_NVIC_EnableIRQ(USART1_IRQn);

    /* arm the per-byte RX interrupt */
    (void)HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
}

uint8_t bsp_uart_tx_busy(void)
{
    return tx_active;
}

void bsp_uart_start_tx(const uint8_t *buf, uint16_t len)
{
    tx_active = 1;
    if (HAL_UART_Transmit_DMA(&huart1, (uint8_t *)(uintptr_t)buf, len) != HAL_OK) {
        tx_active = 0;
        utx_on_tx_complete();   /* release the slot; main loop re-kicks */
    }
}

uint32_t bsp_uart_hw_error_count(void)
{
    return hw_errors;
}

/* ------------------------------------------------------------------ */
/* portable critical section (app_port.h): PRIMASK save/restore so the
 * pair stays correct even when used inside an ISR.                    */
/* ------------------------------------------------------------------ */

static uint32_t port_primask;

void app_port_enter(void)
{
    port_primask = __get_PRIMASK();
    __disable_irq();
}

void app_port_exit(void)
{
    __set_PRIMASK(port_primask);
}

/* ------------------------------------------------------------------ */
/* HAL callbacks (weak overrides)                                      */
/* ------------------------------------------------------------------ */

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        uart_link_rx_isr_byte(rx_byte);
        /* re-arm immediately; worst case two bytes are held in the
         * shift register + data register while this runs */
        if (HAL_UART_Receive_IT(&huart1, &rx_byte, 1) != HAL_OK) {
            hw_errors++;
        }
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        hw_errors++;
        /* clear ORE/FE/NE/PE latched flags, then re-arm reception */
        __HAL_UART_CLEAR_OREFLAG(huart);
        (void)huart->Instance->DR;
        (void)HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
    }
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        tx_active = 0;
        utx_on_tx_complete();
    }
}

void HAL_UART_TxHalfCpltCallback(UART_HandleTypeDef *huart)
{
    (void)huart;    /* normal mode: half transfer is not used */
}

/* ------------------------------------------------------------------ */
/* IRQ handlers (strong overrides of the startup weak aliases; the
 * generated stm32f1xx_it.c only defines handlers whose NVIC lines are
 * enabled in the .ioc, which is not the case here by design).          */
/* ------------------------------------------------------------------ */

void USART1_IRQHandler(void)
{
    HAL_UART_IRQHandler(&huart1);
}

void DMA1_Channel4_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_usart1_tx);
}
