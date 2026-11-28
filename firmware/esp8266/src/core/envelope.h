#pragma once
// ============================================================================
// envelope.h — MQTT envelope 构造（网关产生的四类消息）+ command 八步校验。
//
// 构造（MQTT §3.2 按类型必填矩阵）：
//   - telemetry/status/event/response（网关产生）共用同一构造路径：
//     恒携带 schema_version/message_id/device_id/type/timestamp_utc_ms/
//     gateway_uptime_ms/data；字段顺序与 §4–§7 示例一致。
//   - 接收校验（仅 command）：按 §3.3 八步顺序，任一步失败即丢弃并记录；
//     第 3 步失败另触发 schema_mismatch（error）事件。
//
// 时间语义（DATA_SCHEMA §4）：timestamp_utc_ms 未同步必须为 null（不得伪造）；
// gateway_uptime_ms 为 uint32 单调毫秒（回绕容忍）。
// ============================================================================
#include "gw_types.h"

namespace gw {

// timestamp 未同步哨兵：TS_NULL 定义于 gw_types.h（null 路径由构造器处理）

// ---- 转义（有界追加；仅 ", \, <0x20 需转义；输出保证 NUL 结尾）-----------
bool json_escape_append(char* out, uint16_t cap, uint16_t* n, const char* s);

// ---- envelope 公共开头（到 "type":"x" 为止，不含闭合）--------------------
bool envelope_open(char* out, uint16_t cap, uint16_t* n, EnvelopeType type,
                   const char* device_id, const char* message_id,
                   int64_t timestamp_utc_ms, uint32_t gateway_uptime_ms);

// ---- telemetry：data 由 payload_codec 重建，此处仅包络 -------------------
bool build_telemetry_envelope(char* out, uint16_t cap, const char* device_id,
                              const char* message_id, int64_t ts, uint32_t uptime,
                              const char* data_json);

// telemetry 前缀（envelope_open + ,"data":）——供队列槽内直拼装（零拷贝路径）：
// 槽缓冲 = [prefix][data 原样透传]['}']
bool build_telemetry_prefix(char* out, uint16_t cap, uint16_t* n,
                            const char* device_id, const char* message_id,
                            int64_t ts, uint32_t uptime);

// 查询类 success 响应前缀（open + command_id/result/error_code/message="ok" +
// ,"data":）——供查询完成的槽内直拼装；槽缓冲 = [prefix][data]['}']
bool build_query_response_prefix(char* out, uint16_t cap, uint16_t* n,
                                 const char* device_id, const char* message_id,
                                 int64_t ts, uint32_t uptime, const char* command_id);

// ---- status（MQTT §5）：state + 四键 data --------------------------------
// rssi 用 -9999 表示 null（合法 RSSI ∈ [-128,0]）
bool build_status_envelope(char* out, uint16_t cap, const char* device_id,
                           const char* message_id, int64_t ts, uint32_t uptime,
                           const char* state, const char* firmware_version_or_null,
                           int rssi_dbm_or_null, bool broker_connected);

// ---- event（MQTT §6）：event_type/severity 来自冻结注册表 ----------------
bool build_event_envelope(char* out, uint16_t cap, const char* device_id,
                          const char* message_id, int64_t ts, uint32_t uptime,
                          EventTypeId event_type, const char* message);

// ---- response（MQTT §7.2）------------------------------------------------
// data_json 非 NULL 时为查询类 success 响应（data 必填）；applied_interval 仅
// set_sampling_interval success（has_applied 置位时输出 applied）。
bool build_response_envelope(char* out, uint16_t cap, const char* device_id,
                             const char* message_id, int64_t ts, uint32_t uptime,
                             const char* command_id, ResultEnum result,
                             int32_t error_code, const char* message,
                             bool has_applied, uint32_t applied_interval,
                             const char* data_json_or_null);

// ---- command 八步校验（MQTT §3.3 + §7.4 步 0/1/2 输入）-------------------
struct CommandValidation {
    enum Outcome : uint8_t {
        CV_OK = 0,        // 进入 §7.4 内容闸门（白名单/键集/范围/转发）
        CV_DISCARD,       // 丢弃 + WARNING（不响应）
        CV_REJECT_1004,   // device 闸门不匹配：响应发布在网关自身 Topic
    };
    Outcome outcome;
    bool schema_mismatch;         // 第 3 步失败 → 发 schema_mismatch 事件
    char reason[80];              // WARNING 日志用
    // CV_OK 提取
    char command_id[33];
    char command[24];
    // CV_REJECT_1004 回显
    char command_id_echo[33];
    char foreign_device_id[40];
};

// topic 为 PubSubClient 回调提供的完整 Topic 串；self_device_id 为网关自身。
bool validate_mqtt_command(const char* topic, const uint8_t* payload, uint16_t len,
                           const char* self_device_id, CommandValidation* out);

} // namespace gw
