#pragma once
// ============================================================================
// json_strict.h — 严格 JSON 扫描器（v1.2 整数字面量规则 + 顶层字段 span）。
//
// 职责（与 ArduinoJson 配合，见 payload_codec）：
//   1. 严格 JSON 语法校验：拒绝 NaN/Infinity、前导零、坏转义、裸控制字符、
//      尾随垃圾（DATA_SCHEMA §4 / UART §5）；
//   2. 整数字面量规则（DATA_SCHEMA §4 冻结）：凡键名属于冻结整数字段集，
//      其值必须是纯整数字面量（^-?\d{1,N}$）——`1.0`/`1e3`/`true`/`"1"` 一律
//      判非法（ArduinoJson 的 is<T>() 不区分 1 与 1.0 的字面量形态，故由本
//      扫描器作为唯一权威，见开工确认记录 O5）；
//   3. 记录顶层键的取值 span（字节区间），供 telemetry 等数据的
//      **原样透传**重建（MQTT §4"其余原样透传"）；顶层重复键置位标记，
//      由调用方退回重建路径（重复键接收方行为不作规定，UART §5）。
//
// 输入约束：≤512 字节、合法 UTF-8、无 BOM、无 NUL（字节层检查在 payload_codec）。
// ============================================================================
#include "gw_types.h"

namespace gw {

enum JsonValType : uint8_t {
    JV_OBJECT = 0,
    JV_ARRAY,
    JV_STRING,
    JV_INT,   // 纯整数字面量
    JV_FLOAT, // 含小数点或指数
    JV_TRUE,
    JV_FALSE,
    JV_NULL,
};

struct JsonScanEntry {
    const char* key;    // 指向 payload 内（非 NUL 结尾）
    uint8_t key_len;
    uint16_t val_off;   // 值 token 起始偏移
    uint16_t val_len;   // 值 token 字节长度
    JsonValType vtype;
};

struct JsonScanResult {
    bool ok;
    char error[96];
    JsonScanEntry entries[16];
    uint8_t n_entries;
    bool duplicate_top_keys;
    void reset() {
        ok = false;
        error[0] = 0;
        n_entries = 0;
        duplicate_top_keys = false;
    }
};

// 扫描（严格语法 + 整数字面量规则 + 顶层 span）。失败时 error 给出原因。
bool json_scan(const uint8_t* buf, uint16_t len, JsonScanResult* out);

const JsonScanEntry* json_scan_find(const JsonScanResult& r, const char* key, uint8_t key_len);

// 整数字面量 → uint32（仅对 JV_INT 条目；带范围检查）。返回 false 表示越界/非法。
bool json_entry_uint32(const uint8_t* buf, const JsonScanEntry* e, uint32_t* out);
bool json_entry_uint64(const uint8_t* buf, const JsonScanEntry* e, uint64_t* out);

// 字节层检查：UTF-8 合法性（含多字节序列校验）、BOM、NUL。
bool utf8_valid(const uint8_t* buf, uint16_t len, uint16_t* bad_off);
bool has_bom(const uint8_t* buf, uint16_t len);
bool has_nul(const uint8_t* buf, uint16_t len);

} // namespace gw
