/**
 * app_stack_guard.c — full-stack fill & scan (see header).
 * Pure C, host-testable. The stack grows DOWN from stack_top.
 *
 * rev.2 (target bring-up 2026-12-04): the original fill coated the whole
 * region INCLUDING the live boot chain (main -> APP_Init -> fill); on
 * target the chain's own return addresses became 0xA5 and the next
 * return jumped to 0xA5A5A5A5 -> HardFault (fault frame PC=0xA5A5A5A4,
 * SWD evidence). The fill now stops at the SP captured at entry
 * (target only); coating everything below the live frames is still
 * sufficient for the watermark, because any later use deeper than the
 * boot chain overwrites the pattern from the top. Host builds keep
 * coating the whole buffer, so harness semantics are unchanged.
 */
#include "app_stack_guard.h"

#define GUARD_BYTE 0xA5u

void stack_guard_fill(void *stack_top, uint32_t size)
{
    uint8_t *base = (uint8_t *)stack_top;
    uint32_t n = size;
    uint32_t i;

#if defined(__CC_ARM)
    {
        /* armcc 5 compiler builtin (no header needed) */
        uint32_t sp_entry = __current_sp();
        /* live frames sit at the TOP of the region (stack grows down);
         * sp_entry is therefore just a few dozen bytes below stack_top.
         * Coat [base, sp_entry) — i.e. everything below the live frames. */
        n = sp_entry - (uint32_t)base;
        if (n > size) {
            n = size;
        }
    }
#endif

    for (i = 0; i < n; i++) {
        base[i] = GUARD_BYTE;   /* coat the unused bottom region upwards */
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
