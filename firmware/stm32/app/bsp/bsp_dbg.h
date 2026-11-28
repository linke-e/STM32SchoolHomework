/**
 * bsp_dbg.h — debug console (USART2 PA2/PA3, poll TX) and time source.
 *
 * Bring-up aid only; protocol behaviour never depends on it. Compiled
 * out when APP_DEBUG_UART is 0 (app_config.h). Host tests replace this
 * translation unit with a stub that provides bsp_dbg_now().
 */
#ifndef BSP_DBG_H
#define BSP_DBG_H

#include <stdint.h>
#include "../app_config.h"

/* monotonic millisecond time (HAL_GetTick on target) */
uint32_t bsp_dbg_now(void);

#if APP_DEBUG_UART
void bsp_dbg_init(void);
void bsp_dbg_line(const char *s);       /* ASCII line + CRLF */
void bsp_dbg_u32(const char *label, uint32_t v);
#else
#define bsp_dbg_init()       ((void)0)
#define bsp_dbg_line(s)      ((void)0)
#define bsp_dbg_u32(l, v)    ((void)0)
#endif

#endif /* BSP_DBG_H */
