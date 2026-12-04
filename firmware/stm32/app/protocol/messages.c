/**
 * messages.c — UART payload builders.
 * Basis: UART_PROTOCOL.md v1.2 §4.1 (telemetry), §4.2 (device info),
 * §4.3 (heartbeat + stats), §4.5 (response), §4.6 (sensor status).
 */
#include "messages.h"
#include <string.h>
#include "payload_writer.h"
#include "../app_config.h"

/* ------------------------------------------------------------------ */
/* sensor entry writers                                                */
/* ------------------------------------------------------------------ */

/* 最后防线（ADR-0007）：出站前条目 id/type 必须逐字符等于注册常量，
 * 否则视为已损坏，降级为占位条目（占位标识自身满足 DATA_SCHEMA §1 ID
 * 格式与 §4.1 长度，否则仍会被 ESP 的 sensor_id 正则整帧拒收）。主路径
 * 规范归属见 sensors/entry_integrity.c（CR-T01-51）。 */
static uint8_t entry_known(const sensor_sample_t *s)
{
    if (s->id == 0 || s->type == 0) return 0;
    if (strcmp(s->id, APP_SENSOR_ID_DHT22) == 0 &&
        strcmp(s->type, APP_SENSOR_TYPE_DHT22) == 0) return 1;
    if (strcmp(s->id, APP_SENSOR_ID_BH1750) == 0 &&
        strcmp(s->type, APP_SENSOR_TYPE_BH1750) == 0) return 1;
    return 0;
}

/* TELEMETRY sensor entry: values only when status == ok (never fake 0). */
static void write_tel_sensor(pwr_t *w, const sensor_sample_t *s)
{
    sensor_sample_t safe;
    if (entry_known(s) == 0u) {
        /* CR-T01-53: no struct copy — every field is rewritten below */
        safe.id = "sensor_corrupt";
        safe.type = "corrupt";
        safe.status = SENSOR_ST_ERROR;
        safe.error_code = SENSOR_ERR_READ_FAILED;
        safe.error_message = "corrupt entry";
        safe.has_temp = 0;
        safe.has_hum = 0;
        safe.has_lux = 0;
        safe.temp_c_t = 0;
        safe.hum_rh_t = 0;
        safe.lux_t = 0;
        s = &safe;
    }
    pwr_raw(w, "{\"sensor_id\":");
    pwr_str(w, s->id);
    pwr_raw(w, ",\"sensor_type\":");
    pwr_str(w, s->type);
    pwr_raw(w, ",\"status\":");
    pwr_str(w, sensor_status_str(s->status));
    if (s->status != SENSOR_ST_OK) {
        pwr_raw(w, ",\"error_code\":");
        pwr_u32(w, (uint32_t)s->error_code);
        if (s->error_message != 0) {
            pwr_raw(w, ",\"error_message\":");
            pwr_str(w, s->error_message);
        }
        pwr_raw(w, ",\"values\":{}");
    } else {
        pwr_raw(w, ",\"values\":{");
        {
            uint8_t first = 1;
            if (s->has_temp) {
                pwr_raw(w, "\"temperature_c\":");
                pwr_fix1(w, s->temp_c_t);
                first = 0;
            }
            if (s->has_hum) {
                if (first == 0u) {
                    pwr_ch(w, ',');
                }
                pwr_raw(w, "\"humidity_rh\":");
                pwr_fix1(w, s->hum_rh_t);
                first = 0;
            }
            if (s->has_lux) {
                if (first == 0u) {
                    pwr_ch(w, ',');
                }
                pwr_raw(w, "\"illuminance_lux\":");
                pwr_fix1(w, s->lux_t);
                first = 0;
            }
            (void)first;
        }
        pwr_ch(w, '}');
    }
    pwr_ch(w, '}');
}

/* SENSOR_STATUS entry: no values; error_code is REQUIRED (R, §4.6). */
static void write_status_sensor(pwr_t *w, const sensor_sample_t *s)
{
    sensor_sample_t safe;
    if (entry_known(s) == 0u) {
        /* CR-T01-51: same egress gate as TELEMETRY — corrupt identity
         * never leaves the device; placeholder satisfies DATA_SCHEMA §1 */
        safe.id = "sensor_corrupt";
        safe.type = "corrupt";
        safe.status = SENSOR_ST_ERROR;
        safe.error_code = SENSOR_ERR_READ_FAILED;
        safe.error_message = "corrupt entry";
        safe.has_temp = 0;
        safe.has_hum = 0;
        safe.has_lux = 0;
        safe.temp_c_t = 0;
        safe.hum_rh_t = 0;
        safe.lux_t = 0;
        s = &safe;
    }
    pwr_raw(w, "{\"sensor_id\":");
    pwr_str(w, s->id);
    pwr_raw(w, ",\"sensor_type\":");
    pwr_str(w, s->type);
    pwr_raw(w, ",\"status\":");
    pwr_str(w, sensor_status_str(s->status));
    pwr_raw(w, ",\"error_code\":");
    pwr_u32(w, (uint32_t)s->error_code);
    if (s->status != SENSOR_ST_OK && s->error_message != 0) {
        pwr_raw(w, ",\"error_message\":");
        pwr_str(w, s->error_message);
    }
    pwr_ch(w, '}');
}

/* ------------------------------------------------------------------ */
/* builders                                                            */
/* ------------------------------------------------------------------ */

uint16_t msg_build_telemetry(char *buf, uint16_t cap, uint32_t seq,
                             uint32_t uptime_ms, const sensor_sample_t *sensors,
                             uint8_t n)
{
    pwr_t w;
    uint8_t i;

    pwr_begin(&w, buf, cap);
    pwr_raw(&w, "{\"device_id\":");
    pwr_str(&w, APP_DEVICE_ID);
    pwr_raw(&w, ",\"sequence\":");
    pwr_u32(&w, seq);
    pwr_raw(&w, ",\"uptime_ms\":");
    pwr_u32(&w, uptime_ms);
    pwr_raw(&w, ",\"sensors\":[");
    for (i = 0; i < n; i++) {
        if (i != 0u) {
            pwr_ch(&w, ',');
        }
        write_tel_sensor(&w, &sensors[i]);
    }
    pwr_raw(&w, "]}");
    return (uint16_t)(pwr_ok(&w) != 0u ? pwr_len(&w) : 0u);
}

uint16_t msg_build_device_info(char *buf, uint16_t cap)
{
    pwr_t w;

    pwr_begin(&w, buf, cap);
    pwr_raw(&w, "{\"device_id\":");
    pwr_str(&w, APP_DEVICE_ID);
    pwr_raw(&w, ",\"device_model\":");
    pwr_str(&w, APP_DEVICE_MODEL);
    pwr_raw(&w, ",\"firmware_version\":");
    pwr_str(&w, APP_FIRMWARE_VERSION);
    pwr_raw(&w, ",\"protocol_version\":");
    pwr_str(&w, APP_PROTOCOL_VERSION);
    pwr_raw(&w, ",\"capabilities\":{\"sampling_interval_min_ms\":");
    pwr_u32(&w, APP_SAMPLING_MIN_MS);
    pwr_raw(&w, ",\"sampling_interval_max_ms\":");
    pwr_u32(&w, APP_SAMPLING_MAX_MS);
    pwr_raw(&w, ",\"sampling_interval_default_ms\":");
    pwr_u32(&w, APP_SAMPLING_DEFAULT_MS);
    pwr_raw(&w, "},\"sensors\":[");
    pwr_raw(&w, "{\"sensor_id\":");
    pwr_str(&w, APP_SENSOR_ID_DHT22);
    pwr_raw(&w, ",\"sensor_type\":");
    pwr_str(&w, APP_SENSOR_TYPE_DHT22);
    pwr_raw(&w, "},{\"sensor_id\":");
    pwr_str(&w, APP_SENSOR_ID_BH1750);
    pwr_raw(&w, ",\"sensor_type\":");
    pwr_str(&w, APP_SENSOR_TYPE_BH1750);
    pwr_raw(&w, "}]}");
    return (uint16_t)(pwr_ok(&w) != 0u ? pwr_len(&w) : 0u);
}

uint16_t msg_build_heartbeat(char *buf, uint16_t cap, uint32_t uptime_ms,
                             const diag_counters_t *cnt)
{
    pwr_t w;

    pwr_begin(&w, buf, cap);
    pwr_raw(&w, "{\"device_id\":");
    pwr_str(&w, APP_DEVICE_ID);
    pwr_raw(&w, ",\"uptime_ms\":");
    pwr_u32(&w, uptime_ms);
    /* stats is all-or-nothing (§4.3 / Q7): emit the full frozen five */
    pwr_raw(&w, ",\"stats\":{\"crc_errors\":");
    pwr_u32(&w, cnt->crc_errors);
    pwr_raw(&w, ",\"length_errors\":");
    pwr_u32(&w, cnt->length_errors);
    pwr_raw(&w, ",\"unknown_type\":");
    pwr_u32(&w, cnt->unknown_type);
    pwr_raw(&w, ",\"dropped_frames\":");
    pwr_u32(&w, cnt->dropped_frames);
    pwr_raw(&w, ",\"buffer_overflow\":");
    pwr_u32(&w, cnt->buffer_overflow);
    pwr_raw(&w, "}}");
    return (uint16_t)(pwr_ok(&w) != 0u ? pwr_len(&w) : 0u);
}

uint16_t msg_build_sensor_status(char *buf, uint16_t cap, uint32_t uptime_ms,
                                 const sensor_sample_t *sensors, uint8_t n)
{
    pwr_t w;
    uint8_t i;

    pwr_begin(&w, buf, cap);
    pwr_raw(&w, "{\"device_id\":");
    pwr_str(&w, APP_DEVICE_ID);
    pwr_raw(&w, ",\"uptime_ms\":");
    pwr_u32(&w, uptime_ms);
    pwr_raw(&w, ",\"sensors\":[");
    for (i = 0; i < n; i++) {
        if (i != 0u) {
            pwr_ch(&w, ',');
        }
        write_status_sensor(&w, &sensors[i]);
    }
    pwr_raw(&w, "]}");
    return (uint16_t)(pwr_ok(&w) != 0u ? pwr_len(&w) : 0u);
}

uint16_t msg_build_response(char *buf, uint16_t cap,
                            const char *command_id,
                            resp_result_t result, int32_t error_code,
                            const char *message,
                            uint8_t with_applied, uint32_t applied_interval_ms)
{
    pwr_t w;
    const char *res = "success";

    if (result == RESP_REJECTED) {
        res = "rejected";
    } else if (result == RESP_ERROR) {
        res = "error";
    }

    pwr_begin(&w, buf, cap);
    pwr_raw(&w, "{\"command_id\":");
    pwr_str(&w, command_id);
    pwr_raw(&w, ",\"result\":");
    pwr_str(&w, res);
    pwr_raw(&w, ",\"error_code\":");
    pwr_u32(&w, (uint32_t)error_code);
    pwr_raw(&w, ",\"message\":");
    pwr_str(&w, message);
    if (with_applied != 0u) {
        pwr_raw(&w, ",\"applied\":{\"interval_ms\":");
        pwr_u32(&w, applied_interval_ms);
        pwr_ch(&w, '}');
    }
    pwr_ch(&w, '}');
    return (uint16_t)(pwr_ok(&w) != 0u ? pwr_len(&w) : 0u);
}
