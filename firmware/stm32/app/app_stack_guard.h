/**
 * app_stack_guard.h — full-stack fill & scan watermark (CR-T01-52).
 *
 * Replaces the 64 B bottom sentinel (REVIEW_T01-005 §5.2: a 64 B alarm
 * answers "did we cross the last 64 B" but cannot quantify depth).
 *
 * Usage: at boot fill the whole stack region with the guard pattern;
 * after the observation window scan from the BOTTOM for the highest
 * address still holding the pattern — everything above it was touched.
 * Watermark (bytes of stack used) = offset of highest intact guard byte.
 *
 * Cortex-M3 has a single MSP (no RTOS): the measured watermark naturally
 * INCLUDES ISR nesting peaks (REVIEW_T01-005 §5.3).
 *
 * Soak gate (ADR-0007 review §5.1): worst watermark <= 1536 B (2048*75%);
 * exceeding it raises the stack to 2560 B and re-measures.
 */
#ifndef APP_STACK_GUARD_H
#define APP_STACK_GUARD_H

#include <stdint.h>

void    stack_guard_fill(void *stack_top, uint32_t size);
/* returns bytes of stack used (deepest write above the intact pattern) */
uint32_t stack_guard_scan(void *stack_top, uint32_t size);

#endif /* APP_STACK_GUARD_H */
