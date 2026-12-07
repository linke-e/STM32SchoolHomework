/**
 * command_handler.c — COMMAND validation/execution (see header).
 *
 * Order of checks mirrors the frozen ESP pipeline (MQTT_PROTOCOL §7.4,
 * STM32 side starts at step 3): whitelist 1001 -> parameters object/key
 * set/type 1002 -> range 1003; the first failing check is reported.
 */
#include "command_handler.h"
#include "../protocol/json_lite.h"
#include "../protocol/messages.h"
#include "../app_tx.h"
#include "../sensors/sensor_manager.h"
#include "../app_config.h"
#include "../bsp/bsp_dbg.h"

/* DATA_SCHEMA §5 error codes (command layer) */
#define ERR_UNKNOWN_COMMAND   1001
#define ERR_INVALID_PARAMS    1002
#define ERR_OUT_OF_RANGE      1003
#define ERR_EXECUTION_FAILED  1005

/* fixed response messages (1..128 printable ASCII, §4.5) */
#define MSG_OK_INTERVAL   "sampling interval updated"
#define MSG_UNKNOWN_CMD   "unknown command"
#define MSG_BAD_PARAMS    "invalid parameters"
#define MSG_BAD_RANGE     "parameter out of range"
#define MSG_EXEC_FAIL     "execution failed"

static uint32_t g_sampling_period = APP_SAMPLING_DEFAULT_MS;

uint32_t cmd_sampling_period(void)
{
    return g_sampling_period;
}

static uint8_t streq_n(const char *a, const char *b, uint16_t n)
{
    uint16_t i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i]) return 0;
    }
    return (uint8_t)(b[n] == 0);
}

static void respond_rejected(const char *id, int32_t code, const char *msg)
{
    (void)app_tx_response(id, RESP_REJECTED, code, msg, 0, 0);
}

uint8_t cmd_handle_command(const uint8_t *payload, uint16_t len,
                           uint32_t frame_completed_ms,
                           const diag_counters_t *diag)
{
    (void)frame_completed_ms;
    (void)diag;
    static const char name_set_interval[] = "set_sampling_interval";
    static const char name_get_info[]     = "get_device_info";
    static const char name_get_status[]   = "get_sensor_status";

    char cmd_id[36];        /* ID max 32 + margin */
    char cmd_name[24];      /* longest whitelist name is 22 chars */
    uint16_t id_len = 0, name_len = 0;
    jl_t doc, v, params;
    uint32_t start_tick = bsp_dbg_now();

    jl_doc(&doc, payload, len);

    /* ---- gate 1: whole-payload validity (§5 receiver duties) ---- */
    if (jl_validate(payload, len) != JL_OK) {
        bsp_dbg_line("CMD: payload invalid, drop");
        return 0;
    }

    /* ---- gate 2: usable command_id (§4.5: else drop, no response) ---- */
    if (jl_find_key(&doc, "command_id", &v) != JL_OK ||
        jl_get_string(&v, (uint8_t *)cmd_id,
                      (uint16_t)(sizeof(cmd_id) - 1u), &id_len) != JL_OK) {
        bsp_dbg_line("CMD: unusable command_id, drop");
        return 0;
    }
    cmd_id[id_len] = 0;
    if (jl_id_format_ok((const uint8_t *)cmd_id, id_len) == 0u) {
        bsp_dbg_line("CMD: bad command_id format, drop");
        return 0;
    }

    /* ---- gate 3: whitelist (1001) ---- */
    if (jl_find_key(&doc, "command", &v) != JL_OK ||
        jl_get_string(&v, (uint8_t *)cmd_name,
                      (uint16_t)(sizeof(cmd_name) - 1u), &name_len) != JL_OK) {
        respond_rejected(cmd_id, ERR_UNKNOWN_COMMAND, MSG_UNKNOWN_CMD);
        return 1;
    }
    cmd_name[name_len] = 0;

    if (!streq_n(cmd_name, name_set_interval, name_len) &&
        !streq_n(cmd_name, name_get_info, name_len) &&
        !streq_n(cmd_name, name_get_status, name_len)) {
        bsp_dbg_line("CMD: unknown command");
        respond_rejected(cmd_id, ERR_UNKNOWN_COMMAND, MSG_UNKNOWN_CMD);
        return 1;
    }

    /* ---- gate 4: parameters object present (1002) ---- */
    if (jl_find_key(&doc, "parameters", &params) != JL_OK) {
        respond_rejected(cmd_id, ERR_INVALID_PARAMS, MSG_BAD_PARAMS);
        return 1;
    }

    /* ---- gate 5: key-set exact match (1002) ---- */
    if (streq_n(cmd_name, name_set_interval, name_len)) {
        static const char *const keys[] = { "interval_ms" };
        jl_t pv;
        uint32_t interval;

        if (jl_key_set_exact(&params, keys, 1u) != JL_OK ||
            jl_find_key(&params, "interval_ms", &pv) != JL_OK) {
            respond_rejected(cmd_id, ERR_INVALID_PARAMS, MSG_BAD_PARAMS);
            return 1;
        }
        if (jl_get_uint32(&pv, &interval) != JL_OK) {
            respond_rejected(cmd_id, ERR_INVALID_PARAMS, MSG_BAD_PARAMS);
            return 1;
        }
        if (interval < APP_SAMPLING_MIN_MS || interval > APP_SAMPLING_MAX_MS) {
            respond_rejected(cmd_id, ERR_OUT_OF_RANGE, MSG_BAD_RANGE);
            return 1;
        }
        /* §7 backstop: answer within 1000 ms of frame completion */
        if ((uint32_t)(bsp_dbg_now() - start_tick) > APP_CMD_EXEC_BUDGET_MS) {
            (void)app_tx_response(cmd_id, RESP_ERROR, ERR_EXECUTION_FAILED,
                                  MSG_EXEC_FAIL, 0, 0);
            return 1;
        }
        g_sampling_period = interval;
        smgr_set_period(g_sampling_period, bsp_dbg_now());
        (void)app_tx_response(cmd_id, RESP_SUCCESS, 0, MSG_OK_INTERVAL,
                              1u, g_sampling_period);
        bsp_dbg_line("CMD: interval applied");
        return 1;
    }
    else {
        /* query commands carry exactly {} (§8) */
        if (jl_key_set_exact(&params, 0, 0) != JL_OK) {
            respond_rejected(cmd_id, ERR_INVALID_PARAMS, MSG_BAD_PARAMS);
            return 1;
        }
        if ((uint32_t)(bsp_dbg_now() - start_tick) > APP_CMD_EXEC_BUDGET_MS) {
            (void)app_tx_response(cmd_id, RESP_ERROR, ERR_EXECUTION_FAILED,
                                  MSG_EXEC_FAIL, 0, 0);
            return 1;
        }
        /* §9: the query answer is the message frame itself, not a
         * RESPONSE; ESP correlates the first same-type frame after the
         * command. */
        if (streq_n(cmd_name, name_get_info, name_len)) {
            (void)app_tx_device_info();
            bsp_dbg_line("CMD: get_device_info");
        } else {
            sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy, not
                                         * the sparse smgr_sample() base */
            uint8_t n = smgr_snapshot(snap, 2u);

            (void)app_tx_sensor_status(bsp_dbg_now(), snap, n);
            bsp_dbg_line("CMD: get_sensor_status");
        }
        return 1;
    }
}
