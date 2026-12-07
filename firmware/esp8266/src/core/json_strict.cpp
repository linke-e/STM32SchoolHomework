// ============================================================================
// json_strict.cpp — 严格 JSON 扫描器实现。
// 递归下降 + 深度上限（12）；输入 ≤512 B（调用方保证），全部有界、无动态分配。
// ============================================================================
#include "json_strict.h"

namespace gw {
namespace {

const uint8_t JSON_MAX_DEPTH = 12;

// ---- 冻结整数字段集（DATA_SCHEMA §4；bound: U32=uint32 非负, TS=时间戳非负）----
enum IntBound { IB_U32, IB_TS };
struct IntFieldDef {
    const char* name;
    uint8_t name_len;
    IntBound bound;
};
const IntFieldDef INT_FIELDS[] = { // 注：interval_ms 不在本集——命令参数类型错误须产出 1002 响应（MQTT §7.4 步 5），
                                    // 不得在 envelope 层静默丢弃；字面量/范围由 CommandRouter 闸门校验
    {"sequence", 8, IB_U32},
    {"uptime_ms", 9, IB_U32},
    {"mcu_uptime_ms", 13, IB_U32},
    {"gateway_uptime_ms", 17, IB_U32},
    {"error_code", 10, IB_U32},
    {"timestamp_utc_ms", 16, IB_TS},
    {"crc_errors", 10, IB_U32},
    {"length_errors", 13, IB_U32},
    {"unknown_type", 12, IB_U32},
    {"dropped_frames", 14, IB_U32},
    {"buffer_overflow", 15, IB_U32},
    {"sampling_interval_min_ms", 25, IB_U32},
    {"sampling_interval_max_ms", 25, IB_U32},
    {"sampling_interval_default_ms", 28, IB_U32},
};
const uint8_t INT_FIELDS_N = (uint8_t)(sizeof(INT_FIELDS) / sizeof(INT_FIELDS[0]));

const IntFieldDef* find_int_field(const char* key, uint8_t len) {
    for (uint8_t i = 0; i < INT_FIELDS_N; ++i)
        if (INT_FIELDS[i].name_len == len && !memcmp(INT_FIELDS[i].name, key, len))
            return &INT_FIELDS[i];
    return NULL;
}

inline bool is_ws(uint8_t c) { return c == 0x20 || c == 0x09 || c == 0x0A || c == 0x0D; }

struct Scanner {
    const uint8_t* p;
    uint16_t len;
    uint16_t i;
    JsonScanResult* out;
    JsonScanEntry local[20]; // 顶层条目暂存
    uint8_t local_n;

    bool fail(const char* msg) {
        size_t m = 0;
        while (msg[m] && m < sizeof(out->error) - 8) { out->error[m] = msg[m]; ++m; }
        out->error[m++] = '@';
        uint16_t v = i;
        char tmp[6];
        int t = 0;
        if (v == 0) tmp[t++] = '0';
        while (v && t < 6) { tmp[t++] = (char)('0' + (v % 10)); v /= 10; }
        while (t && m < sizeof(out->error) - 1) out->error[m++] = tmp[--t];
        out->error[m] = 0;
        return false;
    }

    void skip_ws() { while (i < len && is_ws(p[i])) ++i; }

    // 字符串：值 span 含两侧引号；校验转义语法与裸控制字符。
    bool scan_string(uint16_t* start, uint16_t* end) {
        if (i >= len || p[i] != '"') return fail("string expected");
        *start = i;
        ++i;
        while (true) {
            if (i >= len) return fail("unterminated string");
            uint8_t c = p[i];
            if (c == '"') { ++i; *end = i; return true; }
            if (c < 0x20) return fail("control char in string");
            if (c == '\\') {
                ++i;
                if (i >= len) return fail("bad escape");
                uint8_t e = p[i];
                if (e == '"' || e == '\\' || e == '/' || e == 'b' || e == 'f' ||
                    e == 'n' || e == 'r' || e == 't') {
                    ++i;
                } else if (e == 'u') {
                    ++i;
                    for (int k = 0; k < 4; ++k) {
                        if (i >= len) return fail("bad u escape");
                        uint8_t h = p[i];
                        bool hexok = (h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') ||
                                     (h >= 'A' && h <= 'F');
                        if (!hexok) return fail("bad u digit");
                        ++i;
                    }
                } else {
                    return fail("unknown escape");
                }
            } else {
                ++i;
            }
        }
    }

    bool scan_number(uint16_t* start, uint16_t* end, JsonValType* t) {
        *start = i;
        if (i < len && p[i] == '-') ++i;
        if (i >= len || !(p[i] >= '0' && p[i] <= '9')) return fail("bad number");
        uint8_t digits = 0;
        if (p[i] == '0') {
            ++i;
            ++digits;
            if (i < len && p[i] >= '0' && p[i] <= '9') return fail("leading zero");
        } else {
            while (i < len && p[i] >= '0' && p[i] <= '9') { ++i; ++digits; }
        }
        bool is_int = true;
        if (i < len && p[i] == '.') {
            is_int = false;
            ++i;
            if (i >= len || !(p[i] >= '0' && p[i] <= '9')) return fail("bad fraction");
            while (i < len && p[i] >= '0' && p[i] <= '9') ++i;
        }
        if (i < len && (p[i] == 'e' || p[i] == 'E')) {
            is_int = false;
            ++i;
            if (i < len && (p[i] == '+' || p[i] == '-')) ++i;
            if (i >= len || !(p[i] >= '0' && p[i] <= '9')) return fail("bad exponent");
            while (i < len && p[i] >= '0' && p[i] <= '9') ++i;
        }
        *end = i;
        if (digits > 14) return fail("number too long");
        *t = is_int ? JV_INT : JV_FLOAT;
        return true;
    }

    bool scan_value(uint8_t depth, uint16_t* start, uint16_t* end, JsonValType* t,
                    const IntFieldDef* idf) {
        if (depth >= JSON_MAX_DEPTH) return fail("depth limit");
        skip_ws();
        if (i >= len) return fail("value expected");
        uint8_t c = p[i];
        // 冻结整数字段（DATA_SCHEMA §4）：字符串/对象/数组/布尔/null 一律类型错误
        if (idf && (c == '"' || c == '{' || c == '['))
            return fail("integer literal required");
        if (c == '{') { *t = JV_OBJECT; return scan_object(depth + 1, start, end); }
        if (c == '[') { *t = JV_ARRAY; return scan_array(depth + 1, start, end); }
        if (c == '"') { *t = JV_STRING; return scan_string(start, end); }
        if (c == 't' && i + 4 <= len && !memcmp(p + i, "true", 4)) {
            if (idf) return fail("integer literal required");
            *start = i; i += 4; *end = i; *t = JV_TRUE; return true;
        }
        if (c == 'f' && i + 5 <= len && !memcmp(p + i, "false", 5)) {
            if (idf) return fail("integer literal required");
            *start = i; i += 5; *end = i; *t = JV_FALSE; return true;
        }
        if (c == 'n' && i + 4 <= len && !memcmp(p + i, "null", 4)) {
            // 注意：非整数字段的 null 由字段语义处理（§3.2）；冻结整数字段拒绝。
            if (idf) return fail("integer literal required");
            *start = i; i += 4; *end = i; *t = JV_NULL; return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            if (!scan_number(start, end, t)) return false;
            if (idf) {
                // 字面量形态 + 位宽范围（uint32 / 时间戳）在扫描层强制
                if (*t != JV_INT) return fail("integer literal required");
                if (!range_ok(*start, *end, idf->bound))
                    return fail(idf->bound == IB_U32 ? "uint32 range exceeded"
                                                     : "timestamp range exceeded");
            }
            return true;
        }
        return fail("invalid token"); // NaN/Infinity 等裸标识符拒绝（UART §5）
    }

    bool range_ok(uint16_t start, uint16_t end, IntBound bound) {
        bool neg = p[start] == '-';
        uint16_t k = neg ? (uint16_t)(start + 1) : start;
        if (neg) return false; // 冻结整数字段全部非负
        uint64_t v = 0;
        for (; k < end; ++k) {
            uint8_t cc = p[k];
            if (cc < '0' || cc > '9') return false;
            uint64_t nv = v * 10 + (uint64_t)(cc - '0');
            if (nv < v) return false;
            v = nv;
            if (bound == IB_U32 && v > 0xFFFFFFFFULL) return false;
            if (bound == IB_TS && v > 9999999999999ULL) return false;
        }
        return true;
    }

    // 对象（仅嵌套路径；顶层由 scan_top 专责并收集条目 span）。
    bool scan_object(uint8_t depth, uint16_t* start, uint16_t* end) {
        *start = i;
        ++i; // '{'
        skip_ws();
        if (i < len && p[i] == '}') { ++i; *end = i; return true; }
        while (true) {
            skip_ws();
            uint16_t ks, ke;
            if (!scan_string(&ks, &ke)) return false;
            uint8_t klen = (uint8_t)((ke - ks) - 2 > 31 ? 31 : (ke - ks) - 2);
            skip_ws();
            if (i >= len || p[i] != ':') return fail("colon expected");
            ++i;
            skip_ws();
            const IntFieldDef* idf = find_int_field((const char*)(p + ks + 1), klen);
            uint16_t vs, ve;
            JsonValType vt;
            if (!scan_value(depth, &vs, &ve, &vt, idf)) return false;
            skip_ws();
            if (i >= len) return fail("unterminated object");
            if (p[i] == ',') { ++i; continue; }
            if (p[i] == '}') { ++i; break; }
            return fail("comma or brace expected");
        }
        *end = i;
        return true;
    }

    bool scan_array(uint8_t depth, uint16_t* start, uint16_t* end) {
        *start = i;
        ++i; // '['
        skip_ws();
        if (i < len && p[i] == ']') { ++i; *end = i; return true; }
        while (true) {
            skip_ws();
            uint16_t vs, ve;
            JsonValType vt;
            if (!scan_value(depth, &vs, &ve, &vt, (const IntFieldDef*)0)) return false;
            skip_ws();
            if (i >= len) return fail("unterminated array");
            if (p[i] == ',') { ++i; continue; }
            if (p[i] == ']') { ++i; break; }
            return fail("comma or bracket expected");
        }
        *end = i;
        return true;
    }

    // 顶层入口：对象路径 + 条目 span 收集（scan_object 的顶层版）。
    bool scan_top(uint16_t* end) {
        local_n = 0;
        ++i; // '{'
        skip_ws();
        if (i < len && p[i] == '}') { ++i; *end = i; return true; } // 消费闭合符
        while (true) {
            skip_ws();
            uint16_t ks, ke;
            if (!scan_string(&ks, &ke)) return false;
            uint8_t klen = (uint8_t)((ke - ks) - 2 > 31 ? 31 : (ke - ks) - 2);
            skip_ws();
            if (i >= len || p[i] != ':') return fail("colon expected");
            ++i;
            skip_ws();
            const IntFieldDef* idf = find_int_field((const char*)(p + ks + 1), klen);
            uint16_t vs, ve;
            JsonValType vt;
            if (!scan_value(0, &vs, &ve, &vt, idf)) return false;
            if (local_n < 20) {
                local[local_n].key = (const char*)(p + ks + 1);
                local[local_n].key_len = klen;
                local[local_n].val_off = vs;
                local[local_n].val_len = (uint16_t)(ve - vs);
                local[local_n].vtype = vt;
                ++local_n;
            }
            skip_ws();
            if (i >= len) return fail("unterminated object");
            if (p[i] == ',') { ++i; continue; }
            if (p[i] == '}') { ++i; break; }
            return fail("comma or brace expected");
        }
        *end = i;
        out->n_entries = 0;
        for (uint8_t a = 0; a < local_n; ++a) {
            bool dup = false;
            for (uint8_t b = 0; b < out->n_entries; ++b) {
                if (out->entries[b].key_len == local[a].key_len &&
                    !memcmp(out->entries[b].key, local[a].key, local[a].key_len)) {
                    dup = true;
                    break;
                }
            }
            if (dup) out->duplicate_top_keys = true;
            if (out->n_entries < 16 && !dup)
                out->entries[out->n_entries++] = local[a];
        }
        return true;
    }
};

} // namespace

bool json_scan(const uint8_t* buf, uint16_t len, JsonScanResult* out) {
    out->reset();
    if (!buf || len == 0 || len > MAX_PAYLOAD) {
        strncpy(out->error, "empty or oversize payload", sizeof(out->error) - 1);
        return false;
    }
    // CR-T02-7 降栈深：Scanner（含 20 条目顶层 span 表）改函数级静态——
    // json_scan 仅由主循环顺序调用，无重入；每次调用重新初始化全部字段。
    static Scanner s;
    s.p = buf;
    s.len = len;
    s.i = 0;
    s.out = out;
    s.local_n = 0;
    if (buf[0] != '{') {
        strncpy(out->error, "top level must be object", sizeof(out->error) - 1);
        return false; // UART §5：顶层必须是 JSON object
    }
    uint16_t end = 0;
    if (!s.scan_top(&end)) return false;
    s.skip_ws();
    if (s.i != len) {
        strncpy(out->error, "trailing garbage", sizeof(out->error) - 1);
        return false;
    }
    out->ok = true;
    return true;
}

const JsonScanEntry* json_scan_find(const JsonScanResult& r, const char* key, uint8_t key_len) {
    for (uint8_t i = 0; i < r.n_entries; ++i)
        if (r.entries[i].key_len == key_len && !memcmp(r.entries[i].key, key, key_len))
            return &r.entries[i];
    return NULL;
}

bool json_entry_uint64(const uint8_t* buf, const JsonScanEntry* e, uint64_t* out) {
    if (!e || e->vtype != JV_INT) return false;
    uint16_t off = e->val_off;
    uint16_t end = (uint16_t)(e->val_off + e->val_len);
    if (buf[off] == '-') return false; // 冻结整数字段全部非负
    uint64_t v = 0;
    for (uint16_t k = off; k < end; ++k) {
        uint8_t c = buf[k];
        if (c < '0' || c > '9') return false;
        uint64_t nv = v * 10 + (uint64_t)(c - '0');
        if (nv < v) return false;
        v = nv;
    }
    *out = v;
    return true;
}

bool json_entry_uint32(const uint8_t* buf, const JsonScanEntry* e, uint32_t* out) {
    uint64_t v;
    if (!json_entry_uint64(buf, e, &v)) return false;
    if (v > 0xFFFFFFFFULL) return false; // uint32 位宽（DATA_SCHEMA §4）
    *out = (uint32_t)v;
    return true;
}

// ---- 字节层 ----
bool has_bom(const uint8_t* buf, uint16_t len) {
    return len >= 3 && buf[0] == 0xEF && buf[1] == 0xBB && buf[2] == 0xBF;
}

bool has_nul(const uint8_t* buf, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i)
        if (buf[i] == 0x00) return true;
    return false;
}

bool utf8_valid(const uint8_t* buf, uint16_t len, uint16_t* bad_off) {
    uint16_t i = 0;
    while (i < len) {
        uint8_t c = buf[i];
        if (c < 0x80) { ++i; continue; }
        uint8_t need;
        uint32_t cp;
        if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1Fu; }
        else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0Fu; }
        else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07u; }
        else { *bad_off = i; return false; }
        if ((uint16_t)(i + need) >= len) { *bad_off = i; return false; }
        for (uint8_t k = 1; k <= need; ++k) {
            uint8_t cc = buf[i + k];
            if ((cc & 0xC0) != 0x80) { *bad_off = i; return false; }
            cp = (cp << 6) | (uint32_t)(cc & 0x3Fu);
        }
        if (need == 1 && cp < 0x80) { *bad_off = i; return false; }       // 过长
        if (need == 2 && cp < 0x800) { *bad_off = i; return false; }      // 过长
        if (need == 3 && cp < 0x10000) { *bad_off = i; return false; }    // 过长
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { *bad_off = i; return false; }
        i = (uint16_t)(i + need + 1);
    }
    return true;
}

} // namespace gw
