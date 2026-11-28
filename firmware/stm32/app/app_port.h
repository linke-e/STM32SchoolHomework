/**
 * app_port.h — portable critical-section seam.
 *
 * The transport code touches a handful of shared words (ring indices,
 * overflow flag). On Cortex-M3 aligned 32-bit accesses are atomic, but
 * the overflow-episode accounting is a multi-step decision, so the ISR
 * side and the main-loop side bracket it with a short PRIMASK
 * save/restore section. Implementations:
 *   - target: bsp_uart.c (app_port_enter/exit, PRIMASK save/restore so
 *     nesting inside an ISR keeps its own mask);
 *   - host tests: stub provides no-ops.
 */
#ifndef APP_PORT_H
#define APP_PORT_H

void app_port_enter(void);
void app_port_exit(void);

#define APP_ENTER_CRITIC  app_port_enter()
#define APP_EXIT_CRITIC   app_port_exit()

#endif /* APP_PORT_H */
