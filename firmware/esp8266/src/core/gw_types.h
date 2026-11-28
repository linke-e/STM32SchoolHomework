#pragma once
// ============================================================================
// gw_types.h — 网关核心共享类型与协议常量（可移植：宿主测试与 ESP 共编）。
//
// 依据：UART_PROTOCOL.md v1.2、MQTT_PROTOCOL.md v1.2、DATA_SCHEMA.md v1.2。
// 本目录（src/core/**）不包含任何 Arduino 头文件，保证 MSVC/GCC 宿主构建。
// ============================================================================
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace gw {

// ---- 线协议常量（UART §2）-------------------------------------------------
static const uint16_t FRAME_SOF = 0x55AA; // 线上字节序 AA 55（本值按小端打包）
static const uint8_t PROTOCOL_VERSION = 0x01;
static const uint16_t MAX_PAYLOAD = 512;
static const uint16_t MAX_FRAME_LEN = 2 + 1 + 1 + 1 + 2 + 2 + MAX_PAYLOAD + 2; // 523
static const uint32_t INTERBYTE_TIMEOUT_MS = 100; // 严格大于触发（§6）

// ---- 消息类型（UART §3）---------------------------------------------------
enum MessageType : uint8_t {
    MSG_TELEMETRY = 0x01,
    MSG_DEVICE_INFO = 0x02,
    MSG_HEARTBEAT = 0x03,
    MSG_COMMAND = 0x10,
    MSG_RESPONSE = 0x11,
    MSG_SENSOR_STATUS = 0x12,
};

inline bool is_known_type(uint8_t t) {
    return t == MSG_TELEMETRY || t == MSG_DEVICE_INFO || t == MSG_HEARTBEAT ||
           t == MSG_COMMAND || t == MSG_RESPONSE || t == MSG_SENSOR_STATUS;
}

// ---- 五诊断计数器（UART §6.2，冻结名）-------------------------------------
struct UartCounters {
    uint32_t crc_errors;
    uint32_t length_errors;
    uint32_t unknown_type;
    uint32_t dropped_frames;
    uint32_t buffer_overflow;
    void reset() { crc_errors = length_errors = unknown_type = dropped_frames = buffer_overflow = 0; }
    // uart_error_rate_high 口径：前四项之和（不含 buffer_overflow，UART §6.2）
    uint32_t frame_errors() const {
        return crc_errors + length_errors + unknown_type + dropped_frames;
    }
};

// ---- 解析器事件（与判据事件类别一一对应，TV-FRAME conventions）-------------
enum FrameEventKind : uint8_t {
    EV_FRAME = 0,
    EV_PAYLOAD_BAD,
    EV_CRC_ERROR,
    EV_LENGTH_ERROR,
    EV_UNKNOWN_TYPE,
    EV_VERSION_ERROR,
    EV_TIMEOUT_DROP,
    EV_BUFFER_OVERFLOW,
};

inline const char* frame_event_name(FrameEventKind k) {
    switch (k) {
        case EV_FRAME: return "frame";
        case EV_PAYLOAD_BAD: return "payload_bad";
        case EV_CRC_ERROR: return "crc_error";
        case EV_LENGTH_ERROR: return "length_error";
        case EV_UNKNOWN_TYPE: return "unknown_type";
        case EV_VERSION_ERROR: return "version_error";
        case EV_TIMEOUT_DROP: return "timeout_drop";
        case EV_BUFFER_OVERFLOW: return "buffer_overflow";
    }
    return "?";
}

struct FrameEvent {
    FrameEventKind kind;
    uint8_t message_type;       // EV_FRAME / EV_PAYLOAD_BAD 有效
    uint16_t sequence;          // EV_FRAME 有效（帧头传输层 seq，仅观察）
    uint16_t payload_len;       // EV_FRAME 有效
    const uint8_t* payload;     // EV_FRAME 有效：指向解析器 staged 内的 payload
                                // 字节；仅在事件回调同步期内有效（下轮 feed 前）
};

// ---- envelope 类型与 Topic（MQTT §2/§3）-----------------------------------
static const char TOPIC_ROOT[] = "iot/v1/devices/";
static const char SCHEMA_VERSION[] = "1.0";

enum EnvelopeType : uint8_t {
    ENV_TELEMETRY = 0,
    ENV_STATUS,
    ENV_EVENT,
    ENV_COMMAND,
    ENV_RESPONSE,
};

inline const char* envelope_type_name(EnvelopeType t) {
    switch (t) {
        case ENV_TELEMETRY: return "telemetry";
        case ENV_STATUS: return "status";
        case ENV_EVENT: return "event";
        case ENV_COMMAND: return "command";
        case ENV_RESPONSE: return "response";
    }
    return "?";
}

// 解析 leaf 名 → envelope 类型；非五者之一返回 false。
inline bool envelope_type_from_leaf(const char* leaf, EnvelopeType* out) {
    if (!leaf) return false;
    if (!strcmp(leaf, "telemetry")) { *out = ENV_TELEMETRY; return true; }
    if (!strcmp(leaf, "status")) { *out = ENV_STATUS; return true; }
    if (!strcmp(leaf, "event")) { *out = ENV_EVENT; return true; }
    if (!strcmp(leaf, "command")) { *out = ENV_COMMAND; return true; }
    if (!strcmp(leaf, "response")) { *out = ENV_RESPONSE; return true; }
    return false;
}

// ---- timestamp_utc_ms 未同步哨兵（MQTT §3.1：未同步必须为 null）-----------
static const int64_t TS_NULL = -1;

// ---- ID / message_id 格式（DATA_SCHEMA §1，精确整串匹配）------------------
// ID: ^[a-z0-9_][a-z0-9_-]{0,31}$   message_id: ^[A-Za-z0-9_-]{1,64}$
inline bool id_char_ok(char c, bool first) {
    if (c >= 'a' && c <= 'z') return true;
    if (c >= '0' && c <= '9') return true;
    if (c == '_') return true;
    if (!first && (c == '-')) return true;
    return false;
}

// 整串匹配（不接受首尾空白/换行；fullmatch 语义，DATA_SCHEMA §1）
inline bool id_format_ok(const char* s, size_t max_len = 32) {
    if (!s || !s[0]) return false;
    size_t n = strlen(s);
    if (n > max_len) return false; // 1..32
    if (!id_char_ok(s[0], true)) return false;
    for (size_t i = 1; i < n; ++i)
        if (!id_char_ok(s[i], false)) return false;
    return true;
}

inline bool message_id_format_ok(const char* s) {
    if (!s || !s[0]) return false;
    size_t n = strlen(s);
    if (n > 64) return false; // 1..64
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// ---- 可打印 ASCII 与清洗（UART §5 发送方约束；响应拼接防御）--------------
inline bool printable_ascii(const char* s, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

// ---- 命令白名单（MQTT §8，冻结；键集精确匹配）-----------------------------
static const char CMD_SET_SAMPLING_INTERVAL[] = "set_sampling_interval";
static const char CMD_GET_DEVICE_INFO[] = "get_device_info";
static const char CMD_GET_SENSOR_STATUS[] = "get_sensor_status";

// ---- result 枚举（DATA_SCHEMA §5：rejected→1001-1004, error→1005, timeout→1006）
enum ResultEnum : uint8_t {
    RES_SUCCESS = 0,
    RES_REJECTED,
    RES_ERROR,
    RES_TIMEOUT, // 仅 MQTT 层合法（UART RESPONSE 不允许出现）
};

inline const char* result_name(ResultEnum r) {
    switch (r) {
        case RES_SUCCESS: return "success";
        case RES_REJECTED: return "rejected";
        case RES_ERROR: return "error";
        case RES_TIMEOUT: return "timeout";
    }
    return "?";
}

// result↔错误码类别对应（DATA_SCHEMA §5 冻结）；is_mqtt_layer 允许 timeout/1006
inline bool result_code_pair_ok(ResultEnum r, int32_t code, bool is_mqtt_layer) {
    switch (r) {
        case RES_SUCCESS: return code == 0;
        case RES_REJECTED: return code != 0 && code >= 1001 && code <= 1004;
        case RES_ERROR: return code != 0 && code == 1005;
        case RES_TIMEOUT: return is_mqtt_layer && code == 1006;
    }
    return false;
}

// ---- 事件注册表（MQTT §6.1，V1.0 冻结 11 项；severity 必须等于注册值）------
enum EventTypeId : uint8_t {
    EV_TYPE_GATEWAY_STARTED = 0,
    EV_TYPE_WIFI_CONNECTED,
    EV_TYPE_WIFI_DISCONNECTED,
    EV_TYPE_MQTT_CONNECTED,
    EV_TYPE_MQTT_DISCONNECTED,
    EV_TYPE_STM32_HEARTBEAT_LOST,
    EV_TYPE_STM32_HEARTBEAT_RECOVERED,
    EV_TYPE_UART_ERROR_RATE_HIGH,
    EV_TYPE_UART_ERROR_RATE_RECOVERED,
    EV_TYPE_PUBLISH_FAILED,
    EV_TYPE_SCHEMA_MISMATCH,
    EV_TYPE_COUNT,
};

struct EventRegEntry {
    const char* name;
    const char* severity; // info | warning | error（必须等于，MQTT §6.1）
    bool rate_limited;    // 限频适用集：lost/high/publish_failed（§6.2）
    bool is_recovered;    // 成对 recovered：不受限频并复位对应 lost 限频状态
};

inline const EventRegEntry& event_registry(EventTypeId t) {
    static const EventRegEntry REG[EV_TYPE_COUNT] = {
        {"gateway_started", "info", false, false},
        {"wifi_connected", "info", false, false},
        {"wifi_disconnected", "error", false, false},
        {"mqtt_connected", "info", false, false},
        {"mqtt_disconnected", "error", false, false},
        {"stm32_heartbeat_lost", "error", true, false},
        {"stm32_heartbeat_recovered", "info", false, true},
        {"uart_error_rate_high", "warning", true, false},
        {"uart_error_rate_recovered", "info", false, true},
        {"publish_failed", "warning", true, false},
        {"schema_mismatch", "error", false, false},
    };
    return REG[t];
}

// recovered → 对应 lost 的复位映射（MQTT §6.2：stm32_heartbeat_recovered 复位
// stm32_heartbeat_lost；uart_error_rate_recovered 复位 uart_error_rate_high）
inline bool event_recovery_reset(EventTypeId recovered, EventTypeId* resets) {
    if (recovered == EV_TYPE_STM32_HEARTBEAT_RECOVERED) { *resets = EV_TYPE_STM32_HEARTBEAT_LOST; return true; }
    if (recovered == EV_TYPE_UART_ERROR_RATE_RECOVERED) { *resets = EV_TYPE_UART_ERROR_RATE_HIGH; return true; }
    return false;
}

// ---- sensor 枚举与指标注册表（DATA_SCHEMA §2/§3）--------------------------
// status=ok 时 error_code 允许省略或 0；unavailable ⇔ 2003（v1.2 冻结）。
inline bool sensor_status_enum_ok(const char* s) {
    return !strcmp(s, "ok") || !strcmp(s, "error") || !strcmp(s, "unavailable");
}

struct MetricReg {
    const char* key;
    const char* sensor_type; // 期望的 sensor_type；不匹配仅告警（传输层不拒）
    float min;
    float max;
};

// 冻结注册表（新增指标必须经 ADR）
inline const MetricReg* metric_registry(uint8_t* count) {
    static const MetricReg REG[] = {
        {"temperature_c", "DHT22", -40.0f, 80.0f},
        {"humidity_rh", "DHT22", 0.0f, 100.0f},
        {"illuminance_lux", "BH1750", 0.0f, 54612.5f},
    };
    *count = 3;
    return REG;
}

// 错误码注册表（DATA_SCHEMA §5 V1.0 冻结 17 码；接收侧未注册码仅告警）
inline bool error_code_registered(int32_t code) {
    switch (code) {
        case 0: case 1001: case 1002: case 1003: case 1004: case 1005:
        case 1006: case 2001: case 2002: case 2003: case 3001: case 3002:
        case 3003: case 4001: case 4002: case 5001: case 5002:
            return true;
    }
    return false;
}

inline const char* error_code_name(int32_t code) {
    switch (code) {
        case 0: return "ok";
        case 1001: return "unknown_command";
        case 1002: return "invalid_parameters";
        case 1003: return "parameter_out_of_range";
        case 1004: return "device_id_mismatch";
        case 1005: return "command_execution_failed";
        case 1006: return "command_timeout";
        case 2001: return "sensor_read_failed";
        case 2002: return "value_out_of_range";
        case 2003: return "sensor_unavailable";
        case 3001: return "crc_error";
        case 3002: return "frame_length_error";
        case 3003: return "buffer_overflow";
        case 4001: return "wifi_disconnected";
        case 4002: return "mqtt_disconnected";
        case 5001: return "db_open_failed";
        case 5002: return "db_write_failed";
    }
    return "unregistered";
}

} // namespace gw
