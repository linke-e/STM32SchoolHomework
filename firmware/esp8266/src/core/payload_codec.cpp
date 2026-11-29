// ============================================================================
// payload_codec.cpp — 六类 UART payload 校验与提取（v1.2 语义权威）。
// ArduinoJson 负责嵌套结构遍历与字符串解码；json_strict 扫描器是整数字面量
// 规则与语法严格性的唯一权威（两者结论合并：任一失败即整帧处理失败）。
// ============================================================================
#include "payload_codec.h"
#include <ArduinoJson.h>
#include <math.h>
#include <stdio.h>

namespace gw {

static const uint16_t AJ_DOC_CAPACITY = 4096;

// ---- ValidOutcome ---------------------------------------------------------
void ValidOutcome::warn(const char* msg) {
    if (warn_count == 0) {
        strncpy(warn0, msg, sizeof(warn0) - 1);
        warn0[sizeof(warn0) - 1] = 0;
    } else if (warn_count == 1) {
        strncpy(warn1, msg, sizeof(warn1) - 1);
        warn1[sizeof(warn1) - 1] = 0;
    }
    if (warn_count < 255) ++warn_count;
}

static void fail(ValidOutcome& v, const char* msg) {
    v.valid = false;
    strncpy(v.error, msg, sizeof(v.error) - 1);
    v.error[sizeof(v.error) - 1] = 0;
}

static void failf(ValidOutcome& v, const char* msg, const char* arg) {
    size_t n = 0;
    while (msg[n] && n < sizeof(v.error) - 2) { v.error[n] = msg[n]; ++n; }
    if (arg) {
        v.error[n++] = ':';
        v.error[n++] = ' ';
        size_t a = 0;
        while (arg[a] && n < sizeof(v.error) - 1) v.error[n++] = arg[a++];
    }
    v.error[n] = 0;
    v.valid = false;
}

static bool printable_str(const char* s, uint16_t max_len) {
    uint16_t n = 0;
    while (s[n] != 0) {
        unsigned char c = (unsigned char)s[n];
        if (c < 0x20 || c > 0x7E) return false;
        ++n;
        if (n > max_len) return false;
    }
    return n > 0 && n <= max_len;
}

// ---- 字符串解码（span → NUL 结尾缓冲）-------------------------------------
uint16_t json_decode_string(const uint8_t* buf, uint16_t off, uint16_t len,
                            char* out, uint16_t cap) {
    // span 含两侧引号
    if (len < 2 || buf[off] != '"' || buf[off + len - 1] != '"') return 0;
    uint16_t i = off + 1;
    uint16_t end = (uint16_t)(off + len - 1);
    uint16_t o = 0;
    while (i < end) {
        uint8_t c = buf[i];
        if (c == '\\') {
            ++i;
            if (i >= end) return 0;
            uint8_t e = buf[i];
            char decoded;
            if (e == '"') decoded = '"';
            else if (e == '\\') decoded = '\\';
            else if (e == '/') decoded = '/';
            else if (e == 'b') decoded = '\b';
            else if (e == 'f') decoded = '\f';
            else if (e == 'n') decoded = '\n';
            else if (e == 'r') decoded = '\r';
            else if (e == 't') decoded = '\t';
            else if (e == 'u') {
                if (i + 4 >= end) return 0;
                uint32_t cp = 0;
                for (int k = 1; k <= 4; ++k) {
                    uint8_t h = buf[i + k];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (uint32_t)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (uint32_t)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= (uint32_t)(h - 'A' + 10);
                    else return 0;
                }
                i += 4;
                // 代理对
                if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 < end &&
                    buf[i + 1] == '\\' && buf[i + 2] == 'u') {
                    uint32_t lo = 0;
                    bool ok = true;
                    for (int k = 3; k <= 6; ++k) {
                        uint8_t h = buf[i + k];
                        lo <<= 4;
                        if (h >= '0' && h <= '9') lo |= (uint32_t)(h - '0');
                        else if (h >= 'a' && h <= 'f') lo |= (uint32_t)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') lo |= (uint32_t)(h - 'A' + 10);
                        else { ok = false; break; }
                    }
                    if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        i += 6;
                    }
                }
                // UTF-8 编码
                if (cp < 0x80) {
                    if (o + 1 >= cap) return 0;
                    out[o++] = (char)cp;
                } else if (cp < 0x800) {
                    if (o + 2 >= cap) return 0;
                    out[o++] = (char)(0xC0 | (cp >> 6));
                    out[o++] = (char)(0x80 | (cp & 0x3F));
                } else if (cp < 0x10000) {
                    if (o + 3 >= cap) return 0;
                    out[o++] = (char)(0xE0 | (cp >> 12));
                    out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    out[o++] = (char)(0x80 | (cp & 0x3F));
                } else {
                    if (o + 4 >= cap) return 0;
                    out[o++] = (char)(0xF0 | (cp >> 18));
                    out[o++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                    out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    out[o++] = (char)(0x80 | (cp & 0x3F));
                }
                ++i;
                continue;
            } else {
                return 0;
            }
            if (o + 1 >= cap) return 0;
            out[o++] = decoded;
            ++i;
        } else {
            if (o + 1 >= cap) return 0;
            out[o++] = (char)c;
            ++i;
        }
    }
    if (o >= cap) return 0;
    out[o] = 0;
    return o;
}

namespace {

// 顶层条目查找 + 解码为字符串
bool get_str(const uint8_t* p, const JsonScanResult& scan, const char* key,
             char* out, uint16_t cap, bool* present) {
    const JsonScanEntry* e = json_scan_find(scan, key, (uint8_t)strlen(key));
    if (!e || e->vtype != JV_STRING) {
        if (present) *present = false;
        return false;
    }
    if (present) *present = true;
    return json_decode_string(p, e->val_off, e->val_len, out, cap) > 0;
}

// 顶层整数（扫描器已保证字面量形态；此处读值 + uint32 范围）
bool get_u32(const uint8_t* p, const JsonScanResult& scan, const char* key,
             uint32_t* out, bool* present) {
    const JsonScanEntry* e = json_scan_find(scan, key, (uint8_t)strlen(key));
    if (!e) {
        if (present) *present = false;
        return false;
    }
    if (present) *present = true;
    return json_entry_uint32(p, e, out);
}

} // namespace

// ---- PayloadCodec ---------------------------------------------------------
void PayloadCodec::begin() {
    // 文档单例：一次性堆分配、逐消息复用（deserializeJson 自带 clear），
    // 避免每消息 4 KB 堆分配/释放造成碎片（R10 保障项）。
    if (!doc_) doc_ = new DynamicJsonDocument(AJ_DOC_CAPACITY);
}

bool PayloadCodec::validate(uint8_t message_type, const uint8_t* payload, uint16_t len) {
    if (!doc_) begin(); // 懒初始化（防御未调用 begin 的路径）
    last.reset();
    // 字节层（UART §5）：BOM / NUL / UTF-8
    if (len == 0 || len > MAX_PAYLOAD) {
        fail(last, "payload empty or oversize");
        return false;
    }
    if (has_bom(payload, len)) {
        fail(last, "payload has UTF-8 BOM");
        return false;
    }
    if (has_nul(payload, len)) {
        fail(last, "payload has NUL byte");
        return false;
    }
    uint16_t bad_off = 0;
    if (!utf8_valid(payload, len, &bad_off)) {
        fail(last, "payload not valid UTF-8");
        return false;
    }
    // 严格语法 + 整数字面量规则 + 顶层 span
    JsonScanResult scan;
    if (!json_scan(payload, len, &scan)) {
        strncpy(last.error, scan.error, sizeof(last.error) - 1);
        last.error[sizeof(last.error) - 1] = 0;
        return false;
    }
    // ArduinoJson 结构解析（扫描器已保证语法合法，失败视为容量/防御性错误）
    DynamicJsonDocument& doc = *doc_;
    DeserializationError aj_err = deserializeJson(doc, payload, len);
    if (aj_err) {
        fail(last, "json structure parse failed");
        return false;
    }
    if (!doc.is<JsonObject>()) {
        fail(last, "top level must be object");
        return false;
    }

    bool ok = false;
    switch (message_type) {
        case MSG_TELEMETRY: ok = validate_telemetry(payload, len); break;
        case MSG_DEVICE_INFO: ok = validate_device_info(payload, len); break;
        case MSG_HEARTBEAT: ok = validate_heartbeat(payload, len); break;
        case MSG_RESPONSE: ok = validate_response(payload, len); break;
        case MSG_SENSOR_STATUS: ok = validate_sensor_status(payload, len); break;
        case MSG_COMMAND:
            // §6.1 校验顺序末步对任意已知类型生效（TV-PAYLOAD-019）；结构校验
            // （command_id/command/parameters 存在性）。内容闸门（白名单/键集/
            // 范围）在 CommandRouter（MQTT §7.4）。ESP 正常不收到该方向，收到
            // 亦按 schema 校验后由分发层拒绝。
            ok = validate_command_schema(payload, len);
            break;
        default:
            fail(last, "unexpected type");
            ok = false;
            break;
    }
    last.valid = ok;
    return ok;
}

// COMMAND payload 结构校验（UART §4.4：无 device_id；三键均必填）
bool PayloadCodec::validate_command_schema(const uint8_t* p, uint16_t len) {
    JsonScanResult scan;
    json_scan(p, len, &scan);
    char idbuf[40];
    if (!get_str(p, scan, "command_id", idbuf, sizeof(idbuf), 0) ||
        !id_format_ok(idbuf)) {
        fail(last, "command_id missing or bad format");
        return false;
    }
    char cmd[32];
    if (!get_str(p, scan, "command", cmd, sizeof(cmd), 0) || cmd[0] == 0) {
        fail(last, "command missing or not string");
        return false;
    }
    const JsonScanEntry* pe = json_scan_find(scan, "parameters", 10);
    if (!pe || pe->vtype != JV_OBJECT) {
        fail(last, "parameters required (no-arg command carries {})");
        return false;
    }
    return true;
}

// ---- TELEMETRY（UART §4.1）-----------------------------------------------
bool PayloadCodec::validate_telemetry(const uint8_t* p, uint16_t len) {
    memset(&tel, 0, sizeof(tel));
    JsonScanResult scan;
    json_scan(p, len, &scan); // 已通过，重复扫描取 span
    tel.spans_ok = !scan.duplicate_top_keys;

    // device_id（R，ID 格式）
    char idbuf[40];
    bool present = false;
    if (!get_str(p, scan, "device_id", idbuf, sizeof(idbuf), &present) ||
        !id_format_ok(idbuf)) {
        fail(last, "device_id missing or bad format");
        return false;
    }
    // sequence / uptime_ms（R，uint32，字面量已由扫描器强制）
    const JsonScanEntry* e = json_scan_find(scan, "sequence", 8);
    if (!e || e->vtype != JV_INT || !json_entry_uint32(p, e, &tel.sequence)) {
        fail(last, "sequence missing or not uint32");
        return false;
    }
    tel.seq_off = e->val_off;
    tel.seq_len = e->val_len;
    e = json_scan_find(scan, "uptime_ms", 9);
    if (!e || e->vtype != JV_INT || !json_entry_uint32(p, e, &tel.uptime_ms)) {
        fail(last, "uptime_ms missing or not uint32");
        return false;
    }
    tel.up_off = e->val_off;
    tel.up_len = e->val_len;
    // sensors（R，array 0..8）
    e = json_scan_find(scan, "sensors", 7);
    if (!e || e->vtype != JV_ARRAY) {
        fail(last, "sensors missing or not array");
        return false;
    }
    tel.sensors_off = e->val_off;
    tel.sensors_len = e->val_len;

    DynamicJsonDocument& doc = *doc_;
    if (deserializeJson(doc, p, len)) {
        fail(last, "json structure parse failed");
        return false;
    }
    JsonArray arr = doc["sensors"].as<JsonArray>();
    if (arr.isNull()) {
        fail(last, "sensors missing or not array");
        return false;
    }
    if (arr.size() > 8) {
        fail(last, "sensors array exceeds 8 elements"); // v1.2 冻结上限
        return false;
    }
    uint8_t metric_reg_n = 0;
    const MetricReg* mreg = metric_registry(&metric_reg_n);
    uint8_t idx = 0;
    for (JsonObject elem : arr) {
        char sid[40], stype[24], status[16];
        // sensor_id（R）
        const char* sid_p = elem["sensor_id"] | (const char*)0;
        if (!sid_p || !id_format_ok(sid_p)) {
            failf(last, "sensors[i].sensor_id bad", sid_p ? sid_p : "(missing)");
            return false;
        }
        (void)sid;
        // sensor_type（R，1..16 可打印 ASCII）
        const char* st = elem["sensor_type"] | (const char*)0;
        if (!st || !printable_str(st, 16)) {
            fail(last, "sensors[i].sensor_type bad");
            return false;
        }
        strncpy(stype, st, sizeof(stype) - 1);
        stype[sizeof(stype) - 1] = 0;
        bool known_type = !strcmp(stype, "DHT22") || !strcmp(stype, "BH1750");
        if (!known_type)
            last.warn("unknown sensor_type (passthrough)"); // DATA_SCHEMA §1
        // status（R，冻结枚举精确匹配）
        const char* sta = elem["status"] | (const char*)0;
        if (!sta || !sensor_status_enum_ok(sta)) {
            fail(last, "sensors[i].status not in ok|error|unavailable");
            return false;
        }
        strncpy(status, sta, sizeof(status) - 1);
        status[sizeof(status) - 1] = 0;
        bool is_ok = !strcmp(status, "ok");
        bool is_unavail = !strcmp(status, "unavailable");
        // error_code（status≠ok R；=0 ⇔ ok；unavailable ⇔ 2003；v1.2 硬校验）
        bool present_code = !elem["error_code"].isNull();
        if (present_code) {
            uint32_t code;
            if (elem["error_code"].is<uint32_t>()) {
                code = elem["error_code"].as<uint32_t>();
            } else {
                // >2^31 的整数字面量被 ArduinoJson 存为 double
                double d = elem["error_code"].as<double>();
                if (!(d >= 2147483648.0 && d <= 4294967295.0)) {
                    fail(last, "sensors[i].error_code not integer");
                    return false;
                }
                code = (uint32_t)d;
            }
            if (is_ok && code != 0) {
                fail(last, "error_code must be 0 when status=ok"); // v1.2 硬
                return false;
            }
            if (!is_ok && code == 0) {
                fail(last, "error_code must be non-zero when status!=ok");
                return false;
            }
            if (is_unavail && code != 2003) {
                fail(last, "unavailable requires error_code=2003"); // v1.2 硬
                return false;
            }
            if (!error_code_registered((int32_t)code))
                last.warn("unregistered error_code");
        } else {
            if (!is_ok) {
                fail(last, "status!=ok requires error_code");
                return false;
            }
        }
        // error_message（O，≤64 可打印）
        if (!elem["error_message"].isNull()) {
            const char* em = elem["error_message"] | (const char*)0;
            if (em && !printable_str(em, 64)) {
                fail(last, "error_message exceeds 64 printable ASCII");
                return false;
            }
        }
        // values（R，可为 {}；仅 ok 可携带指标——非 ok 携带值由 Qt 拒收，透传）
        JsonObject values = elem["values"].as<JsonObject>();
        if (values.isNull()) {
            fail(last, "sensors[i].values missing or not object");
            return false;
        }
        for (JsonPair kv : values) {
            const char* mk = kv.key().c_str();
            const MetricReg* reg = 0;
            for (uint8_t k = 0; k < metric_reg_n; ++k)
                if (!strcmp(mreg[k].key, mk)) { reg = &mreg[k]; break; }
            if (!reg) {
                last.warn("unregistered metric key (ignored upstream)"); // §2
                continue;
            }
            if (!kv.value().is<double>()) {
                fail(last, "metric value must be JSON number");
                return false;
            }
            double d = kv.value().as<double>();
            if (!isfinite(d)) {
                fail(last, "metric value not finite");
                return false;
            }
            // 精度检查（发送端约束，接收侧仅告警；CR-T02-2）：ArduinoJson 自研
            // 数字解析器存在 1 ulp 偏差（实测 "62.3" → 0x404F266666666667，真值
            // 0x...666），等值比较会误告警规范字面量。改用容差判定：r1 与 d 的
            // 偏差在 1e-9（相对）内视为 1 位小数可表示；真实超精度（如 62.31，
            // 偏差 0.01）仍告警。与判据（真双精度严格相等）的差异仅限 1 ulp 级
            // 解析伪差，非规范通道，见 RPT-T02-003 §CR-T02-2。
            double r1 = ((double)(long long)(d * 10.0 + (d >= 0 ? 0.5 : -0.5))) / 10.0;
            double tol = 1e-9 * (fabs(d) > 1.0 ? fabs(d) : 1.0);
            if (fabs(r1 - d) > tol)
                last.warn("metric precision exceeds 1 decimal"); // 发送端约束
            if (strcmp(reg->sensor_type, stype) != 0)
                last.warn("metric key mismatched with sensor_type");
            if (d < reg->min || d > reg->max)
                last.warn("metric value out of range (driver/Qt enforce)"); // ADR-0003 J2
        }
        ++idx;
    }
    (void)idx;
    return true;
}

// ---- DEVICE_INFO（UART §4.2）---------------------------------------------
bool PayloadCodec::validate_device_info(const uint8_t* p, uint16_t len) {
    memset(&di, 0, sizeof(di));
    JsonScanResult scan;
    json_scan(p, len, &scan);
    char idbuf[40];
    if (!get_str(p, scan, "device_id", idbuf, sizeof(idbuf), 0) || !id_format_ok(idbuf)) {
        fail(last, "device_id missing or bad format");
        return false;
    }
    static const char* STR_KEYS[3] = {"device_model", "firmware_version", "protocol_version"};
    uint16_t* offp[3] = {&di.model_off, &di.fwver_off, &di.proto_off};
    uint16_t* lenp[3] = {&di.model_len, &di.fwver_len, &di.proto_len};
    for (int k = 0; k < 3; ++k) {
        const JsonScanEntry* e = json_scan_find(scan, STR_KEYS[k], (uint8_t)strlen(STR_KEYS[k]));
        if (!e || e->vtype != JV_STRING) {
            failf(last, STR_KEYS[k], "missing or not string");
            return false;
        }
        char tmp[40];
        if (json_decode_string(p, e->val_off, e->val_len, tmp, sizeof(tmp)) == 0 ||
            !printable_str(tmp, 32)) {
            failf(last, STR_KEYS[k], "must be 1..32 printable ASCII");
            return false;
        }
        *offp[k] = e->val_off;
        *lenp[k] = e->val_len;
    }
    // protocol_version：V1.0 固定 "1.0"（v1.2 §4.2，硬校验——开工记录第 2 节 O4）
    {
        char proto[8];
        const JsonScanEntry* e = json_scan_find(scan, "protocol_version", 16);
        if (json_decode_string(p, e->val_off, e->val_len, proto, sizeof(proto)) == 0 ||
            strcmp(proto, "1.0") != 0) {
            fail(last, "protocol_version must be \"1.0\" (V1.0 frozen)");
            return false;
        }
    }
    // capabilities：三键均 uint32 且 min ≤ max（字面量由扫描器强制）
    const JsonScanEntry* caps = json_scan_find(scan, "capabilities", 12);
    if (!caps || caps->vtype != JV_OBJECT) {
        fail(last, "capabilities missing or not object");
        return false;
    }
    di.caps_off = caps->val_off;
    di.caps_len = caps->val_len;
    static const char* CAP_KEYS[3] = {"sampling_interval_min_ms",
                                      "sampling_interval_max_ms",
                                      "sampling_interval_default_ms"};
    uint32_t cap_vals[3];
    {
        // 内层扫描传完整对象 span（json_scan 要求首字节为 '{'）
        uint16_t inner_off = caps->val_off;
        uint16_t inner_len = caps->val_len;
        JsonScanResult inner;
        if (!json_scan(p + inner_off, inner_len, &inner)) {
            fail(last, "capabilities object malformed");
            return false;
        }
        for (int k = 0; k < 3; ++k) {
            const JsonScanEntry* e = json_scan_find(inner, CAP_KEYS[k], (uint8_t)strlen(CAP_KEYS[k]));
            if (!e || e->vtype != JV_INT || !json_entry_uint32(p + inner_off, e, &cap_vals[k])) {
                failf(last, CAP_KEYS[k], "missing or not uint32");
                return false;
            }
        }
    }
    if (cap_vals[0] > cap_vals[1]) {
        fail(last, "capabilities.min > max");
        return false;
    }
    if (cap_vals[0] != 2000 || cap_vals[1] != 3600000 || cap_vals[2] != 5000)
        last.warn("capabilities differ from frozen V1.0 values"); // 变更须 ADR
    // sensors：1..8 元素，仅 sensor_id/sensor_type
    const JsonScanEntry* se = json_scan_find(scan, "sensors", 7);
    if (!se || se->vtype != JV_ARRAY) {
        fail(last, "sensors missing or not array");
        return false;
    }
    di.sensors_off = se->val_off;
    di.sensors_len = se->val_len;
    DynamicJsonDocument& doc = *doc_;
    if (deserializeJson(doc, p, len)) {
        fail(last, "json structure parse failed");
        return false;
    }
    JsonArray arr = doc["sensors"].as<JsonArray>();
    if (arr.isNull() || arr.size() < 1 || arr.size() > 8) {
        fail(last, "sensors must have 1..8 elements");
        return false;
    }
    for (JsonObject elem : arr) {
        const char* sid = elem["sensor_id"] | (const char*)0;
        if (!sid || !id_format_ok(sid)) {
            fail(last, "sensors[i].sensor_id bad");
            return false;
        }
        const char* st = elem["sensor_type"] | (const char*)0;
        if (!st || !printable_str(st, 16)) {
            fail(last, "sensors[i].sensor_type bad");
            return false;
        }
        if (strcmp(st, "DHT22") != 0 && strcmp(st, "BH1750") != 0)
            last.warn("unknown sensor_type (passthrough)");
    }
    return true;
}

// ---- HEARTBEAT（UART §4.3）-----------------------------------------------
bool PayloadCodec::validate_heartbeat(const uint8_t* p, uint16_t len) {
    memset(&hb, 0, sizeof(hb));
    JsonScanResult scan;
    json_scan(p, len, &scan);
    char idbuf[40];
    if (!get_str(p, scan, "device_id", idbuf, sizeof(idbuf), 0) || !id_format_ok(idbuf)) {
        fail(last, "device_id missing or bad format");
        return false;
    }
    if (!get_u32(p, scan, "uptime_ms", &hb.uptime_ms, 0)) {
        fail(last, "uptime_ms missing or not uint32");
        return false;
    }
    hb.has_stats = false;
    const JsonScanEntry* st = json_scan_find(scan, "stats", 5);
    if (st) {
        if (st->vtype != JV_OBJECT) {
            fail(last, "stats must be object (optional)");
            return false;
        }
        // 全有或全无（v1.2 §4.3 / ADR-0003 J7）
        static const char* KEYS[5] = {"crc_errors", "length_errors", "unknown_type",
                                      "dropped_frames", "buffer_overflow"};
        uint16_t inner_off = st->val_off;
        uint16_t inner_len = st->val_len;
        JsonScanResult inner;
        if (!json_scan(p + inner_off, inner_len, &inner)) {
            fail(last, "stats object malformed");
            return false;
        }
        uint8_t got = 0;
        for (int k = 0; k < 5; ++k) {
            const JsonScanEntry* e = json_scan_find(inner, KEYS[k], (uint8_t)strlen(KEYS[k]));
            if (e && e->vtype == JV_INT && json_entry_uint32(p + inner_off, e, &hb.stats[k])) {
                ++got;
            }
        }
        if (got != 5) {
            fail(last, "stats must contain all five counters (all-or-nothing)");
            return false;
        }
        if (inner.n_entries != 5)
            last.warn("stats has keys outside frozen enum (ignored)");
        hb.has_stats = true;
    }
    return true;
}

// ---- RESPONSE（UART §4.5；message 必填为 v1.2 变更）-----------------------
bool PayloadCodec::validate_response(const uint8_t* p, uint16_t len) {
    memset(&resp, 0, sizeof(resp));
    JsonScanResult scan;
    json_scan(p, len, &scan);
    char idbuf[40];
    if (!get_str(p, scan, "command_id", idbuf, sizeof(idbuf), 0) || !id_format_ok(idbuf)) {
        fail(last, "command_id missing or bad format");
        return false;
    }
    strncpy(resp.command_id, idbuf, sizeof(resp.command_id) - 1);
    resp.command_id[sizeof(resp.command_id) - 1] = 0;

    const char* allowed[3] = {"success", "rejected", "error"};
    char result_s[12];
    if (!get_str(p, scan, "result", result_s, sizeof(result_s), 0)) {
        fail(last, "result missing or not string");
        return false;
    }
    resp.result = RES_ERROR;
    bool known = false;
    for (int k = 0; k < 3; ++k)
        if (!strcmp(result_s, allowed[k])) {
            resp.result = (ResultEnum)k;
            known = true;
            break;
        }
    if (!known) {
        if (!strcmp(result_s, "timeout"))
            fail(last, "result=timeout not allowed at UART layer");
        else if (!strcmp(result_s, "accepted"))
            fail(last, "result=accepted is deprecated");
        else
            fail(last, "result not in success|rejected|error");
        return false;
    }
    // error_code（R；字面量由扫描器强制；=0 ⇔ success；类别对应冻结）
    const JsonScanEntry* e = json_scan_find(scan, "error_code", 10);
    uint32_t code_u = 0;
    if (!e || e->vtype != JV_INT || !json_entry_uint32(p, e, &code_u)) {
        fail(last, "error_code missing or not non-negative integer");
        return false;
    }
    resp.error_code = (int32_t)code_u;
    if (!result_code_pair_ok(resp.result, resp.error_code, false)) {
        fail(last, "result/error_code pair violates DATA_SCHEMA 5 mapping");
        return false;
    }
    if (!error_code_registered(resp.error_code))
        last.warn("unregistered error_code");
    // message（v1.2：必填，1..128 可打印 ASCII）
    char msg[132];
    if (!get_str(p, scan, "message", msg, sizeof(msg), 0)) {
        fail(last, "message required (1..128 printable ASCII)"); // ADR-0003 J3/Q3
        return false;
    }
    if (!printable_str(msg, 128)) {
        fail(last, "message must be 1..128 printable ASCII");
        return false;
    }
    strncpy(resp.message, msg, sizeof(resp.message) - 1);
    resp.message[sizeof(resp.message) - 1] = 0;
    // applied（O；结构 = 恰 {interval_ms}；result≠success 时不得出现）
    const JsonScanEntry* ap = json_scan_find(scan, "applied", 7);
    resp.has_applied = (ap != 0);
    if (ap) {
        if (ap->vtype != JV_OBJECT) {
            fail(last, "applied must be object");
            return false;
        }
        if (resp.result != RES_SUCCESS) {
            fail(last, "applied present while result!=success"); // §4.5 不得出现
            return false;
        }
        uint16_t inner_off = ap->val_off;
        uint16_t inner_len = ap->val_len;
        JsonScanResult inner;
        if (!json_scan(p + inner_off, inner_len, &inner) || inner.n_entries != 1) {
            fail(last, "applied must contain exactly {interval_ms}");
            return false;
        }
        const JsonScanEntry* im = json_scan_find(inner, "interval_ms", 11);
        if (!im || im->vtype != JV_INT ||
            !json_entry_uint32(p + inner_off, im, &resp.applied_interval)) {
            fail(last, "applied.interval_ms missing or not uint32");
            return false;
        }
    }
    return true;
}

// ---- SENSOR_STATUS（UART §4.6）-------------------------------------------
bool PayloadCodec::validate_sensor_status(const uint8_t* p, uint16_t len) {
    memset(&ss, 0, sizeof(ss));
    JsonScanResult scan;
    json_scan(p, len, &scan);
    ss.spans_ok = !scan.duplicate_top_keys;
    char idbuf[40];
    if (!get_str(p, scan, "device_id", idbuf, sizeof(idbuf), 0) || !id_format_ok(idbuf)) {
        fail(last, "device_id missing or bad format");
        return false;
    }
    if (!get_u32(p, scan, "uptime_ms", &ss.uptime_ms, 0)) {
        fail(last, "uptime_ms missing or not uint32");
        return false;
    }
    const JsonScanEntry* se = json_scan_find(scan, "sensors", 7);
    if (!se || se->vtype != JV_ARRAY) {
        fail(last, "sensors missing or not array");
        return false;
    }
    ss.sensors_off = se->val_off;
    ss.sensors_len = se->val_len;

    DynamicJsonDocument& doc = *doc_;
    if (deserializeJson(doc, p, len)) {
        fail(last, "json structure parse failed");
        return false;
    }
    JsonArray arr = doc["sensors"].as<JsonArray>();
    if (arr.isNull()) {
        fail(last, "sensors missing or not array");
        return false;
    }
    if (arr.size() > 8) {
        fail(last, "sensors array exceeds 8 elements");
        return false;
    }
    for (JsonObject elem : arr) {
        const char* sid = elem["sensor_id"] | (const char*)0;
        if (!sid || !id_format_ok(sid)) {
            fail(last, "sensors[i].sensor_id bad");
            return false;
        }
        const char* st = elem["sensor_type"] | (const char*)0;
        if (!st || !printable_str(st, 16)) {
            fail(last, "sensors[i].sensor_type bad");
            return false;
        }
        if (strcmp(st, "DHT22") != 0 && strcmp(st, "BH1750") != 0)
            last.warn("unknown sensor_type (passthrough)");
        const char* sta = elem["status"] | (const char*)0;
        if (!sta || !sensor_status_enum_ok(sta)) {
            fail(last, "sensors[i].status not in ok|error|unavailable");
            return false;
        }
        bool is_ok = !strcmp(sta, "ok");
        bool is_unavail = !strcmp(sta, "unavailable");
        // error_code（本消息必填）
        if (elem["error_code"].isNull()) {
            fail(last, "sensors[i].error_code required");
            return false;
        }
        uint32_t code;
        if (elem["error_code"].is<uint32_t>()) {
            code = elem["error_code"].as<uint32_t>();
        } else {
            double d = elem["error_code"].as<double>();
            if (!(d >= 2147483648.0 && d <= 4294967295.0)) {
                fail(last, "sensors[i].error_code not integer");
                return false;
            }
            code = (uint32_t)d;
        }
        if (is_ok && code != 0) {
            fail(last, "error_code must be 0 when status=ok");
            return false;
        }
        if (!is_ok && code == 0) {
            fail(last, "error_code must be non-zero when status!=ok");
            return false;
        }
        if (is_unavail && code != 2003) {
            fail(last, "unavailable requires error_code=2003");
            return false;
        }
        if (!error_code_registered((int32_t)code))
            last.warn("unregistered error_code");
        if (!elem["error_message"].isNull()) {
            const char* em = elem["error_message"] | (const char*)0;
            if (em && !printable_str(em, 64)) {
                fail(last, "error_message exceeds 64 printable ASCII");
                return false;
            }
        }
    }
    return true;
}

// ---- data 重建 ------------------------------------------------------------
namespace {
bool append_raw(char* out, uint16_t cap, uint16_t* n, const uint8_t* src,
                uint16_t off, uint16_t len) {
    if ((uint16_t)(*n + len) + 1 > cap) return false;
    memcpy(out + *n, src + off, len);
    *n = (uint16_t)(*n + len);
    return true;
}
bool append_lit(char* out, uint16_t cap, uint16_t* n, const char* lit) {
    uint16_t l = (uint16_t)strlen(lit);
    return append_raw(out, cap, n, (const uint8_t*)lit, 0, l);
}
} // namespace

uint16_t PayloadCodec::build_telemetry_data(const uint8_t* payload, uint16_t len,
                                            const TelemetryExtract& ex,
                                            char* out, uint16_t cap) {
    uint16_t n = 0;
    out[0] = 0;
    if (ex.spans_ok) {
        // 原样透传（字节保真）
        if (!append_lit(out, cap, &n, "{\"sequence\":")) return 0;
        if (!append_raw(out, cap, &n, payload, ex.seq_off, ex.seq_len)) return 0;
        if (!append_lit(out, cap, &n, ",\"mcu_uptime_ms\":")) return 0;
        if (!append_raw(out, cap, &n, payload, ex.up_off, ex.up_len)) return 0;
        if (!append_lit(out, cap, &n, ",\"sensors\":")) return 0;
        if (!append_raw(out, cap, &n, payload, ex.sensors_off, ex.sensors_len)) return 0;
        if (!append_lit(out, cap, &n, "}")) return 0;
        out[n] = 0;
        return n;
    }
    // 重复键退路：ArduinoJson canonical 重建（重复键接收方行为不作规定）
    DynamicJsonDocument& doc = *doc_;
    if (deserializeJson(doc, payload, len)) return 0;
    DynamicJsonDocument tgt(1024);
    tgt["sequence"] = doc["sequence"];
    tgt["mcu_uptime_ms"] = doc["uptime_ms"];
    tgt["sensors"] = doc["sensors"];
    if (serializeJson(tgt, out, cap) == 0) return 0;
    return (uint16_t)strlen(out);
}

uint16_t PayloadCodec::build_device_info_data(const uint8_t* payload, uint16_t len,
                                              const DevInfoExtract& ex,
                                              char* out, uint16_t cap) {
    (void)len;
    uint16_t n = 0;
    out[0] = 0;
    if (!append_lit(out, cap, &n, "{\"device_model\":")) return 0;
    if (!append_raw(out, cap, &n, payload, ex.model_off, ex.model_len)) return 0;
    if (!append_lit(out, cap, &n, ",\"firmware_version\":")) return 0;
    if (!append_raw(out, cap, &n, payload, ex.fwver_off, ex.fwver_len)) return 0;
    if (!append_lit(out, cap, &n, ",\"protocol_version\":")) return 0;
    if (!append_raw(out, cap, &n, payload, ex.proto_off, ex.proto_len)) return 0;
    if (!append_lit(out, cap, &n, ",\"capabilities\":")) return 0;
    if (!append_raw(out, cap, &n, payload, ex.caps_off, ex.caps_len)) return 0;
    if (!append_lit(out, cap, &n, ",\"sensors\":")) return 0;
    if (!append_raw(out, cap, &n, payload, ex.sensors_off, ex.sensors_len)) return 0;
    if (!append_lit(out, cap, &n, "}")) return 0;
    out[n] = 0;
    return n;
}

uint16_t PayloadCodec::build_sensor_status_data(const uint8_t* payload, uint16_t len,
                                                const SensorStatusExtract& ex,
                                                char* out, uint16_t cap) {
    (void)len;
    uint16_t n = 0;
    out[0] = 0;
    char up[16];
    snprintf(up, sizeof(up), "%lu", (unsigned long)ex.uptime_ms);
    if (!append_lit(out, cap, &n, "{\"mcu_uptime_ms\":")) return 0;
    if (!append_lit(out, cap, &n, up)) return 0;
    if (!append_lit(out, cap, &n, ",\"sensors\":")) return 0;
    if (!append_raw(out, cap, &n, payload, ex.sensors_off, ex.sensors_len)) return 0;
    if (!append_lit(out, cap, &n, "}")) return 0;
    out[n] = 0;
    return n;
}

} // namespace gw
