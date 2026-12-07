/**
 * app_main.c — application orchestration (see app_tx / sensor_manager /
 * uart_link headers for the underlying contracts).
 *
 * Startup sequence (UART_PROTOCOL v1.2 §7, frozen order):
 *   self-test -> transport init -> sensor boot probes ->
 *   DEVICE_INFO -> SENSOR_STATUS -> periodic sampling.
 */
#include "app_main.h"
#include <stdint.h>
#include "app_stack_guard.h"
#include "app_config.h"
#include "app_tx.h"
#include "protocol/frame_decoder.h"
#include "protocol/messages.h"
#include "bsp/uart_link.h"
#include "bsp/uart_txq.h"
#include "bsp/bsp_uart.h"
#include "bsp/bsp_dbg.h"
#include "sensors/sensor_manager.h"
#include "commands/command_handler.h"
#include "selftest.h"
#include "stm32f1xx_hal.h"

static diag_counters_t diag;
static uint32_t last_hb_ms = 0;
static uint8_t  last_sent_status[2];    /* (status<<1)|... encoded below */
static int32_t  last_sent_code[2];
static uint8_t  booted = 0;

/* ---- RX dispatcher: called by uart_link for every FRAME event ---- */
static uint8_t dispatch(const fdec_t *f, uint32_t at_ms)
{
    if (f->msg_type == MSG_TYPE_COMMAND) {
        return cmd_handle_command(f->payload_buf, f->payload_len, at_ms,
                                  &diag);
    }
    /* Registered type in the wrong direction: not processable by this
     * device -> payload-validation failure (delivery report, D-1).
     * Unreachable in a correct system; counted for observability. */
    bsp_dbg_line("RX: wrong-direction frame");
    return 0;
}

static void on_cycle_done(uint32_t seq, uint32_t at_ms)
{
    sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy, not the
                                 * sparse smgr_sample() member address */
    uint8_t n = smgr_snapshot(snap, 2u);

    (void)app_tx_telemetry(seq, at_ms, snap, n);
}

static void on_status_changed(uint32_t at_ms)
{
    uint8_t i;
    uint8_t changed = 0;

    for (i = 0; i < smgr_count(); i++) {
        const sensor_sample_t *s = smgr_sample(i);
        uint8_t code = (uint8_t)s->status;
        if (code != last_sent_status[i] ||
            s->error_code != last_sent_code[i]) {
            changed = 1;
            last_sent_status[i] = code;
            last_sent_code[i] = s->error_code;
        }
    }
    if (changed != 0u && booted != 0u) {
        sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy */
        uint8_t n = smgr_snapshot(snap, 2u);

        (void)app_tx_sensor_status(at_ms, snap, n);
    }
}

void APP_Init(void)
{
    uint32_t now = bsp_dbg_now();

    /* 栈水位设施（CR-T01-52，ADR-0007 裁决②）：boot 对整个栈区涂
     * 0xA5；复测/Soak 结束后由 SWD dump 栈区或 stack_guard_scan 量化
     * 历史最深栈使用（含 ISR 嵌套峰值——M3 单栈架构天然覆盖）。
     * Soak 门判据：最坏水位 ≤ 75% 栈深。2026-12-04 HW 复测实测 2048 B
     * 栈最深 2024 B（余 24 B，FAIL）→ 按 ADR-0007 §5.1 升 2560 B，
     * 新判据线 = 2560 × 75% = 1920 B。 */
    {
        uintptr_t sp_top = *(volatile uint32_t *)0x08000000u;
        stack_guard_fill((void *)(sp_top - 2560u), 2560u);
    }

    /* boot CRC self-test (TV-CRC-001 is a mandatory gate) */
    if (app_selftest_run() != 0u) {
        bsp_dbg_line("SELFTEST FAIL - halted");
        for (;;) {
            /* frozen requirement: an implementation must pass TV-CRC-001
             * before operation; a failure means a broken build */
        }
    }
    bsp_dbg_line("selftest ok");

    bsp_dbg_init();
    bsp_uart_init();
    utx_init();
    uart_link_init(&diag, dispatch);

    smgr_boot();
    smgr_on_cycle_done(on_cycle_done);
    smgr_on_status_changed(on_status_changed);

    /* record the initial status snapshot so the startup frame is not
     * re-sent as a "change" */
    {
        uint8_t i;
        for (i = 0; i < 2u; i++) {
            const sensor_sample_t *s = smgr_sample((uint8_t)i);
            if (s != 0) {
                last_sent_status[i] = (uint8_t)s->status;
                last_sent_code[i] = s->error_code;
            }
        }
    }

    /* §7 fixed startup order: DEVICE_INFO -> SENSOR_STATUS -> sampling */
    (void)app_tx_device_info();
    {
        sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy */
        uint8_t n = smgr_snapshot(snap, 2u);

        (void)app_tx_sensor_status(now, snap, n);
    }
    smgr_start(APP_SAMPLING_DEFAULT_MS, now);
    utx_kick();

    last_hb_ms = now;
    booted = 1;
    bsp_dbg_line("app booted");
}

void APP_Run(void)
{
    uint32_t now = bsp_dbg_now();

    uart_link_service(now, 0, 0u, 0);
    smgr_service(now);
    utx_kick();

    if ((uint32_t)(now - last_hb_ms) >= (uint32_t)APP_HEARTBEAT_PERIOD_MS) {
        last_hb_ms = now;
        (void)app_tx_heartbeat(now, &diag);
    }
}
