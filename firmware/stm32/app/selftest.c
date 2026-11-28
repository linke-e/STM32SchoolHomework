/**
 * selftest.c — boot gates. TV-CRC-001 (check value 0x4B37) is a frozen
 * requirement for every implementation (UART_PROTOCOL §2.2).
 */
#include "selftest.h"
#include "protocol/crc16.h"
#include "bsp/bsp_dbg.h"

uint8_t app_selftest_run(void)
{
    int r = crc16_selftest();
    if (r != 0) {
        bsp_dbg_u32("crc selftest failed at check ", (uint32_t)r);
        return 1;
    }
    return 0;
}
