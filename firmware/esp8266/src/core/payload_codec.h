#pragma once
// ============================================================================
// payload_codec.h — UART payload 校验与字段提取（六类消息，v1.2 语义权威）。
//
// 校验语义来源：UART_PROTOCOL v1.2 §4/§5、DATA_SCHEMA v1.2 §1–§5。
// 与 Agent 05 判据（tools/simulators/protocol/payloads.py，v1.1 版）的**已知
// 有意差异**（判据升版 1.2.0 后对齐，见 REVIEW_T05-001 CR-05-01/02/13）：
//   - ID/message_id 精确整串匹配（放行尾随换行的判据缺陷不复制）；
//   - status=ok 且 error_code≠0 → 硬错误（telemetry 与 sensor_status 路径对齐）；
//   - unavailable 且 error_code≠2003 → 硬错误；
//   - 整数字段 uint32 位宽（2^32 拒绝）+ 整数字面量规则（json_strict 权威）；
//   - RESPONSE.message 必填（1..128 可打印 ASCII）；
//   - sensors 数组元素上限 8；各字符串长度上限强制。
//
// 提取结构中的 span（off/len）指向调用方的 payload 缓冲（解析器 staged），
// 仅在本次校验调用同步消费期间有效——分发层在 EV_FRAME 回调内同步使用。
//
// 本模块为产品行为权威：帧层 payload 校验失败 → 解析器计 dropped_frames，
// 不发布对应 MQTT 消息（UART §5/§6.1、ACCEPTANCE Agent 02）。
// ============================================================================
#include "gw_types.h"
#include "json_strict.h"
#include <ArduinoJson.h> // 必须在 namespace gw 之外（否则吞掉全局命名空间）

namespace gw {

// ---- 校验结果（含前两条告警的文本，日志用）--------------------------------
struct ValidOutcome {
    bool valid;
    char error[80];
    uint8_t warn_count;
    char warn0[96];
    char warn1[96];
    void reset() {
        valid = false;
        error[0] = 0;
        warn_count = 0;
        warn0[0] = warn1[0] = 0;
    }
    void warn(const char* msg);
};

// ---- 各类型提取结构（span 指向 payload 原始字节）--------------------------

// TELEMETRY：span 供"原样透传"重建（MQTT §4：去掉 device_id、uptime_ms 更名，
// 其余原样——即 sensors 值与两个整数字面量按原始字节拼回）
struct TelemetryExtract {
    uint32_t sequence;
    uint32_t uptime_ms;
    uint16_t seq_off, seq_len;       // sequence 原始字面量 span
    uint16_t up_off, up_len;         // uptime_ms 原始字面量 span
    uint16_t sensors_off, sensors_len; // sensors 值（数组）原始 span
    bool spans_ok;                   // 无顶层重复键时可原样重建
};

// DEVICE_INFO：查询响应 data 平铺重建所需 span（MQTT §7.3：去 device_id 平铺）
struct DevInfoExtract {
    uint16_t model_off, model_len;
    uint16_t fwver_off, fwver_len;
    uint16_t proto_off, proto_len;
    uint16_t caps_off, caps_len;
    uint16_t sensors_off, sensors_len;
};

// HEARTBEAT：仅用于在线判定（不发布）；stats 供诊断日志
struct HeartbeatExtract {
    uint32_t uptime_ms;
    bool has_stats;
    uint32_t stats[5];
};

// RESPONSE：result/error_code/message 直传（applied 仅 set_sampling success）
struct ResponseExtract {
    char command_id[33];
    ResultEnum result;
    int32_t error_code;
    char message[129]; // 解码后（≤128，可打印 ASCII）
    bool has_applied;
    uint32_t applied_interval;
};

// SENSOR_STATUS：查询响应 data 重建（uptime 更名 mcu_uptime_ms，sensors 原样）
struct SensorStatusExtract {
    uint32_t uptime_ms;
    uint16_t sensors_off, sensors_len;
    bool spans_ok;
};

// ---- 校验器（单实例；主循环单线程使用）------------------------------------
class PayloadCodec {
public:
    void begin(); // 初始化（ArduinoJson 文档单例复用，避免逐消息堆分配碎片）

    // 帧层回调入口：按类型分发校验+提取；结果写入 last_*。
    bool validate(uint8_t message_type, const uint8_t* payload, uint16_t len);

    // 最近一次校验结果（仅在 EV_FRAME/错帧事件同步路径中有效）
    ValidOutcome last;
    TelemetryExtract tel;
    DevInfoExtract di;
    HeartbeatExtract hb;
    ResponseExtract resp;
    SensorStatusExtract ss;

    // telemetry data 重建（MQTT §4）：
    // {"sequence":<原样>,"mcu_uptime_ms":<原样>,"sensors":<原样>}
    // 重复键时退回 ArduinoJson 重建（canonical 化）。返回 JSON 字节长度，0=失败。
    uint16_t build_telemetry_data(const uint8_t* payload, uint16_t len,
                                  const TelemetryExtract& ex,
                                  char* out, uint16_t cap);

    // device_info 平铺 data（MQTT §7.3，去 device_id）
    uint16_t build_device_info_data(const uint8_t* payload, uint16_t len,
                                    const DevInfoExtract& ex,
                                    char* out, uint16_t cap);

    // sensor_status data（MQTT §7.3，uptime_ms→mcu_uptime_ms）
    uint16_t build_sensor_status_data(const uint8_t* payload, uint16_t len,
                                      const SensorStatusExtract& ex,
                                      char* out, uint16_t cap);

private:
    bool validate_telemetry(const uint8_t* p, uint16_t n);
    bool validate_device_info(const uint8_t* p, uint16_t n);
    bool validate_heartbeat(const uint8_t* p, uint16_t n);
    bool validate_response(const uint8_t* p, uint16_t n);
    bool validate_sensor_status(const uint8_t* p, uint16_t n);
    bool validate_command_schema(const uint8_t* p, uint16_t n);

    DynamicJsonDocument* doc_ = 0; // 单例文档（begin 时一次性分配，逐消息复用）
};

// ---- 供命令路由复用的小工具 ----------------------------------------------
// 解码 JSON 字符串 span（去引号、处理转义）→ 输出缓冲（保证 NUL 结尾）。
// 返回解码长度；失败/超长返回 0（cap 含 NUL）。
uint16_t json_decode_string(const uint8_t* buf, uint16_t off, uint16_t len,
                            char* out, uint16_t cap);

} // namespace gw
