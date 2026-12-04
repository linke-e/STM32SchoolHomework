/**
 * app_stack_guard.c — full-stack fill & scan (see header).
 * Pure C, host-testable. The stack grows DOWN from stack_top.
 */
#include "app_stack_guard.h"

#define GUARD_BYTE 0xA5u

void stack_guard_fill(void *stack_top, uint32_t size)
{
    uint8_t *base = (uint8_t *)stack_top;
    uint32_t i;

    for (i = 0; i < size; i++) {
        base[(size - 1u) - i] = GUARD_BYTE;   /* bottom upwards */
    }
}

uint32_t stack_guard_scan(void *stack_top, uint32_t size)
{
    const uint8_t *base = (const uint8_t *)stack_top;
    uint32_t off = 0;

    /* walk from the stack BOTTOM (base[0]) upwards; the first byte still
     * holding the pattern is the deepest untouched guard — everything
     * below index `off` has been overwritten by real stack usage */
    while (off < size && base[off] == GUARD_BYTE) {
        off++;
    }
    return size - off;
}
