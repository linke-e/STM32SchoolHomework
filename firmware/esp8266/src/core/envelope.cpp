// ============================================================================
// envelope.cpp — envelope 构造与 command 八步校验实现。
// ============================================================================
#include "envelope.h"
#include "json_strict.h"
#include "payload_codec.h"
#include <ArduinoJson.h>
#include <stdio.h>

namespace gw {

static const uint16_t AJ_DOC_CMD = 3072;

bool json_escape_append(char* out, uint16_t cap, uint16_t* n, const char* s) {
    for (const char* p = s; *p; ++p) {
        char c = *p;
        const char* esc = 0;
        switch (c) {
            case '"': esc = "\\\""; break;
            case '\\': esc = "\\\\"; break;
            case '\b': esc = "\\b"; break;
            case '\f': esc = "\\f"; break;
            case '\n': esc = "\\n"; break;
            case '\r': esc = "\\r"; break;
            case '\t': esc = "\\t"; break;
            default: break;
        }
        if (esc) {
            uint16_t l = (uint16_t)strlen(esc);
            if (*n + l + 1 > cap) return false;
            memcpy(out + *n, esc, l);
            *n = (uint16_t)(*n + l);
        } else if ((unsigned char)c < 0x20) {
            if (*n + 6 + 1 > cap) return false;
            char tmp[8];
            snprintf(tmp, sizeof(tmp), "\\u%04X", (unsigned)(unsigned char)c);
            memcpy(out + *n, tmp, 6);
            *n = (uint16_t)(*n + 6);
        } else {
            if (*n + 2 > cap) return false;
            out[(*n)++] = c;
        }
    }
    if (*n + 1 > cap) return false;
    out[*n] = 0;
    return true;
}

namespace {
bool append_lit(char* out, uint16_t cap, uint16_t* n, const char* lit) {
    uint16_t l = (uint16_t)strlen(lit);
    if (*n + l + 1 > cap) return false;
    memcpy(out + *n, lit, l + 1);
    *n = (uint16_t)(*n + l);
    return true;
}
} // namespace

bool envelope_open(char* out, uint16_t cap, uint16_t* n, EnvelopeType type,
                   const char* device_id, const char* message_id,
                   int64_t timestamp_utc_ms, uint32_t gateway_uptime_ms) {
    if (!append_lit(out, cap, n, "{\"schema_version\":\"")) return false;
    if (!append_lit(out, cap, n, SCHEMA_VERSION)) return false;
    if (!append_lit(out, cap, n, "\",\"message_id\":\"")) return false;
    if (!append_lit(out, cap, n, message_id)) return false;
    if (!append_lit(out, cap, n, "\",\"device_id\":\"")) return false;
    if (!append_lit(out, cap, n, device_id)) return false;
    if (!append_lit(out, cap, n, "\",\"timestamp_utc_ms\":")) return false;
    if (timestamp_utc_ms == TS_NULL) {
        if (!append_lit(out, cap, n, "null")) return false;
    } else {
        char tmp[24];
        snprintf(tmp, sizeof(tmp), "%llu", (unsigned long long)timestamp_utc_ms);
        if (!append_lit(out, cap, n, tmp)) return false;
    }
    char up[16];
    snprintf(up, sizeof(up), "%lu", (unsigned long)gateway_uptime_ms);
    if (!append_lit(out, cap, n, ",\"gateway_uptime_ms\":")) return false;
    if (!append_lit(out, cap, n, up)) return false;
    if (!append_lit(out, cap, n, ",\"type\":\"")) return false;
    if (!append_lit(out, cap, n, envelope_type_name(type))) return false;
    if (!append_lit(out, cap, n, "\"")) return false;
    return true;
}

bool build_telemetry_prefix(char* out, uint16_t cap, uint16_t* n,
                            const char* device_id, const char* message_id,
                            int64_t ts, uint32_t uptime) {
    if (!envelope_open(out, cap, n, ENV_TELEMETRY, device_id, message_id, ts, uptime))
        return false;
    return append_lit(out, cap, n, ",\"data\":");
}

bool build_query_response_prefix(char* out, uint16_t cap, uint16_t* n,
                                 const char* device_id, const char* message_id,
                                 int64_t ts, uint32_t uptime, const char* command_id) {
    if (!envelope_open(out, cap, n, ENV_RESPONSE, device_id, message_id, ts, uptime))
        return false;
    if (!append_lit(out, cap, n, ",\"command_id\":\"")) return false;
    if (!append_lit(out, cap, n, command_id)) return false;
    if (!append_lit(out, cap, n, "\",\"result\":\"success\",\"error_code\":0,"
                                "\"message\":\"ok\",\"data\":"))
        return false;
    return true;
}

bool build_telemetry_envelope(char* out, uint16_t cap, const char* device_id,
                              const char* message_id, int64_t ts, uint32_t uptime,
                              const char* data_json) {
    uint16_t n = 0;
    if (!envelope_open(out, cap, &n, ENV_TELEMETRY, device_id, message_id, ts, uptime))
        return false;
    if (!append_lit(out, cap, &n, ",\"data\":")) return false;
    if (!append_lit(out, cap, &n, data_json)) return false;
    if (!append_lit(out, cap, &n, "}")) return false;
    return true;
}

bool build_status_envelope(char* out, uint16_t cap, const char* device_id,
                           const char* message_id, int64_t ts, uint32_t uptime,
                           const char* state, const char* firmware_version_or_null,
                           int rssi_dbm_or_null, bool broker_connected) {
    uint16_t n = 0;
    if (!envelope_open(out, cap, &n, ENV_STATUS, device_id, message_id, ts, uptime))
        return false;
    if (!append_lit(out, cap, &n, ",\"data\":{\"state\":\"")) return false;
    if (!append_lit(out, cap, &n, state)) return false;
    if (!append_lit(out, cap, &n, "\",\"firmware_version\":")) return false;
    if (firmware_version_or_null) {
        if (!append_lit(out, cap, &n, "\"")) return false;
        if (!append_lit(out, cap, &n, firmware_version_or_null)) return false;
        if (!append_lit(out, cap, &n, "\"")) return false;
    } else {
        if (!append_lit(out, cap, &n, "null")) return false;
    }
    if (!append_lit(out, cap, &n, ",\"wifi_rssi_dbm\":")) return false;
    if (rssi_dbm_or_null <= -999) {
        if (!append_lit(out, cap, &n, "null")) return false;
    } else {
        char tmp[16];
        snprintf(tmp, sizeof(tmp), "%d", rssi_dbm_or_null);
        if (!append_lit(out, cap, &n, tmp)) return false;
    }
    if (!append_lit(out, cap, &n, ",\"broker_connected\":")) return false;
    if (!append_lit(out, cap, &n, broker_connected ? "true" : "false")) return false;
    if (!append_lit(out, cap, &n, "}}")) return false;
    return true;
}

bool build_event_envelope(char* out, uint16_t cap, const char* device_id,
                          const char* message_id, int64_t ts, uint32_t uptime,
                          EventTypeId event_type, const char* message) {
    uint16_t n = 0;
    if (!envelope_open(out, cap, &n, ENV_EVENT, device_id, message_id, ts, uptime))
        return false;
    const EventRegEntry& reg = event_registry(event_type);
    if (!append_lit(out, cap, &n, ",\"data\":{\"event_type\":\"")) return false;
    if (!append_lit(out, cap, &n, reg.name)) return false;
    if (!append_lit(out, cap, &n, "\",\"severity\":\"")) return false;
    if (!append_lit(out, cap, &n, reg.severity)) return false; // 必须等于注册值
    if (!append_lit(out, cap, &n, "\",\"message\":\"")) return false;
    if (!json_escape_append(out, cap, &n, message)) return false;
    if (!append_lit(out, cap, &n, "\"}}")) return false;
    return true;
}

bool build_response_envelope(char* out, uint16_t cap, const char* device_id,
                             const char* message_id, int64_t ts, uint32_t uptime,
                             const char* command_id, ResultEnum result,
                             int32_t error_code, const char* message,
                             bool has_applied, uint32_t applied_interval,
                             const char* data_json_or_null) {
    uint16_t n = 0;
    if (!envelope_open(out, cap, &n, ENV_RESPONSE, device_id, message_id, ts, uptime))
        return false;
    if (!append_lit(out, cap, &n, ",\"command_id\":\"")) return false;
    if (!append_lit(out, cap, &n, command_id)) return false;
    if (!append_lit(out, cap, &n, "\",\"result\":\"")) return false;
    if (!append_lit(out, cap, &n, result_name(result))) return false;
    if (!append_lit(out, cap, &n, "\",\"error_code\":")) return false;
    char tmp[16];
    snprintf(tmp, sizeof(tmp), "%ld", (long)error_code);
    if (!append_lit(out, cap, &n, tmp)) return false;
    if (!append_lit(out, cap, &n, ",\"message\":\"")) return false;
    if (!json_escape_append(out, cap, &n, message)) return false;
    if (!append_lit(out, cap, &n, "\"")) return false;
    if (has_applied) {
        if (!append_lit(out, cap, &n, ",\"applied\":{\"interval_ms\":")) return false;
        snprintf(tmp, sizeof(tmp), "%lu", (unsigned long)applied_interval);
        if (!append_lit(out, cap, &n, tmp)) return false;
        if (!append_lit(out, cap, &n, "}")) return false;
    }
    if (data_json_or_null) {
        if (!append_lit(out, cap, &n, ",\"data\":")) return false;
        if (!append_lit(out, cap, &n, data_json_or_null)) return false;
    }
    if (!append_lit(out, cap, &n, "}")) return false;
    return true;
}

// ---- command 八步校验 ------------------------------------------------------
namespace {

// schema_version：^[0-9]+\.[0-9]+$（DATA_SCHEMA §6），主版本必须等于当前主版本
bool schema_version_check(const char* sv, char* err, uint16_t cap) {
    const char* p = sv;
    int a = 0, b = 0;
    while (*p >= '0' && *p <= '9') { ++p; ++a; }
    if (a == 0 || *p != '.') {
        snprintf(err, cap, "schema_version format invalid");
        return false;
    }
    ++p;
    while (*p >= '0' && *p <= '9') { ++p; ++b; }
    if (b == 0 || *p != 0) {
        snprintf(err, cap, "schema_version format invalid");
        return false;
    }
    // 主版本比较（字符串整段，防 "01.0" 这类非规范形式：先比字面）
    const char* cur = SCHEMA_VERSION;
    const char* dot = sv + a;
    if ((size_t)a != 1 || dot[1] == 0) {}
    if (sv[0] != cur[0] || a != 1) { // 当前主版本固定为 "1"
        snprintf(err, cap, "schema_version major mismatch");
        return false;
    }
    return true;
}

bool topic_parse(const char* topic, char* dev, uint16_t dev_cap, EnvelopeType* leaf) {
    const char* root = TOPIC_ROOT;
    size_t rl = strlen(root);
    if (strncmp(topic, root, rl) != 0) return false;
    const char* p = topic + rl;
    const char* slash = strchr(p, '/');
    if (!slash) return false;
    size_t dl = (size_t)(slash - p);
    if (dl == 0 || dl >= dev_cap) return false;
    char tmp[36];
    memcpy(tmp, p, dl);
    tmp[dl] = 0;
    if (!id_format_ok(tmp)) return false;
    memcpy(dev, tmp, dl + 1);
    return envelope_type_from_leaf(slash + 1, leaf);
}

} // namespace

bool validate_mqtt_command(const char* topic, const uint8_t* payload, uint16_t len,
                           const char* self_device_id, CommandValidation* out) {
    out->outcome = CommandValidation::CV_DISCARD;
    out->schema_mismatch = false;
    out->reason[0] = 0;
    out->command_id[0] = 0;
    out->command[0] = 0;
    out->command_id_echo[0] = 0;
    out->foreign_device_id[0] = 0;

    // 步 1：Topic 合法（根前缀、device_id 格式、末段五者之一）
    char topic_dev[36];
    EnvelopeType leaf;
    if (!topic_parse(topic, topic_dev, sizeof(topic_dev), &leaf)) {
        strncpy(out->reason, "invalid topic", sizeof(out->reason) - 1);
        return false;
    }
    if (len == 0 || len > MAX_PAYLOAD) {
        strncpy(out->reason, "payload empty/oversize", sizeof(out->reason) - 1);
        return false;
    }
    uint16_t bad_off;
    if (has_bom(payload, len) || has_nul(payload, len) ||
        !utf8_valid(payload, len, &bad_off)) {
        strncpy(out->reason, "payload bytes invalid", sizeof(out->reason) - 1);
        return false;
    }
    // 步 2：JSON 可解析且顶层为 object（扫描器：严格语法 + 字面量规则）
    JsonScanResult scan;
    if (!json_scan(payload, len, &scan)) {
        strncpy(out->reason, "payload not valid JSON object", sizeof(out->reason) - 1);
        return false;
    }
    DynamicJsonDocument doc(AJ_DOC_CMD);
    if (deserializeJson(doc, payload, len) || !doc.is<JsonObject>()) {
        strncpy(out->reason, "payload not valid JSON object", sizeof(out->reason) - 1);
        return false;
    }
    // 步 3：schema_version 缺失/格式非法/主版本不同 → 拒绝 + schema_mismatch
    {
        const JsonScanEntry* e = json_scan_find(scan, "schema_version", 14);
        char sv[16];
        bool bad = false;
        char err[64];
        if (!e || e->vtype != JV_STRING ||
            json_decode_string(payload, e->val_off, e->val_len, sv, sizeof(sv)) == 0 ||
            !schema_version_check(sv, err, sizeof(err))) {
            bad = true;
        }
        if (bad) {
            out->schema_mismatch = true;
            strncpy(out->reason, err[0] ? err : "schema_version missing",
                    sizeof(out->reason) - 1);
            return false;
        }
    }
    // 步 4：message_id 格式
    {
        const JsonScanEntry* e = json_scan_find(scan, "message_id", 10);
        char mid[72];
        if (!e || e->vtype != JV_STRING ||
            json_decode_string(payload, e->val_off, e->val_len, mid, sizeof(mid)) == 0 ||
            !message_id_format_ok(mid)) {
            strncpy(out->reason, "message_id format invalid", sizeof(out->reason) - 1);
            return false;
        }
    }
    // 步 5：device_id 格式，且与 Topic 段一致
    {
        const JsonScanEntry* e = json_scan_find(scan, "device_id", 9);
        char dev[40];
        if (!e || e->vtype != JV_STRING ||
            json_decode_string(payload, e->val_off, e->val_len, dev, sizeof(dev)) == 0 ||
            !id_format_ok(dev)) {
            strncpy(out->reason, "device_id format invalid", sizeof(out->reason) - 1);
            return false;
        }
        if (strcmp(dev, topic_dev) != 0) {
            snprintf(out->reason, sizeof(out->reason),
                     "device_id does not match topic segment");
            return false; // 丢弃并记录（§3.1）
        }
        // §7.4 步 2（device 闸门）：device_id ≠ 网关自身 → 1004
        if (strcmp(dev, self_device_id) != 0) {
            out->outcome = CommandValidation::CV_REJECT_1004;
            strncpy(out->foreign_device_id, dev, sizeof(out->foreign_device_id) - 1);
            out->foreign_device_id[sizeof(out->foreign_device_id) - 1] = 0;
            // command_id 回显（若格式合法；否则不响应，走丢弃路径）
            const JsonScanEntry* ce = json_scan_find(scan, "command_id", 10);
            char cid[40];
            if (ce && ce->vtype == JV_STRING &&
                json_decode_string(payload, ce->val_off, ce->val_len, cid, sizeof(cid)) > 0 &&
                id_format_ok(cid)) {
                strncpy(out->command_id_echo, cid, sizeof(out->command_id_echo) - 1);
                out->command_id_echo[sizeof(out->command_id_echo) - 1] = 0;
                snprintf(out->reason, sizeof(out->reason), "device gate mismatch");
                return true; // CV_REJECT_1004
            }
            strncpy(out->reason, "device gate mismatch (command_id unusable)",
                    sizeof(out->reason) - 1);
            out->outcome = CommandValidation::CV_DISCARD;
            return false;
        }
    }
    // 步 6：type 属枚举且与 Topic 末段一致
    {
        const JsonScanEntry* e = json_scan_find(scan, "type", 4);
        char ty[12];
        EnvelopeType t;
        if (!e || e->vtype != JV_STRING ||
            json_decode_string(payload, e->val_off, e->val_len, ty, sizeof(ty)) == 0 ||
            !envelope_type_from_leaf(ty, &t) || t != leaf) {
            strncpy(out->reason, "type missing or mismatched with topic",
                    sizeof(out->reason) - 1);
            return false;
        }
    }
    // 步 7：command 的时间字段（必填 int；null 拒绝——§3.2 矩阵）
    {
        const JsonScanEntry* e = json_scan_find(scan, "timestamp_utc_ms", 16);
        uint64_t ts;
        if (!e || e->vtype != JV_INT || !json_entry_uint64(payload, e, &ts) ||
            ts > 9999999999999ULL) {
            strncpy(out->reason, "timestamp_utc_ms required int for command",
                    sizeof(out->reason) - 1);
            return false;
        }
        // gateway_uptime_ms / data 若出现按"不得携带→忽略"（§3.2），不校验
    }
    // 步 8：类型专属字段（command_id / command / parameters）
    {
        const JsonScanEntry* e = json_scan_find(scan, "command_id", 10);
        char cid[40];
        if (!e || e->vtype != JV_STRING ||
            json_decode_string(payload, e->val_off, e->val_len, cid, sizeof(cid)) == 0 ||
            !id_format_ok(cid)) {
            // §7.4 步 1：无法关联响应 → 丢弃 + WARNING，不响应
            strncpy(out->reason, "command_id missing or bad format",
                    sizeof(out->reason) - 1);
            return false;
        }
        strncpy(out->command_id, cid, sizeof(out->command_id) - 1);
        out->command_id[sizeof(out->command_id) - 1] = 0;
        e = json_scan_find(scan, "command", 7);
        char cm[32];
        if (!e || e->vtype != JV_STRING ||
            json_decode_string(payload, e->val_off, e->val_len, cm, sizeof(cm)) == 0 ||
            cm[0] == 0) {
            strncpy(out->reason, "command missing or not string",
                    sizeof(out->reason) - 1);
            return false;
        }
        // 白名单长度防护（最长命令 22 字符）；内容校验（§7.4 步 3）在路由器
        strncpy(out->command, cm, sizeof(out->command) - 1);
        out->command[sizeof(out->command) - 1] = 0;
        e = json_scan_find(scan, "parameters", 10);
        if (!e || e->vtype != JV_OBJECT) {
            strncpy(out->reason, "parameters missing or not object",
                    sizeof(out->reason) - 1);
            return false;
        }
    }
    out->outcome = CommandValidation::CV_OK;
    return true;
}

} // namespace gw
