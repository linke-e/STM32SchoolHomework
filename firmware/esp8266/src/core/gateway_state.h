#pragma once
// ============================================================================
// gateway_state.h — 网关统计聚合（串口诊断输出用）。
// 解析器五计数器在 FrameParser 内（权威来源）；此处聚合网关层计数。
// ============================================================================
#include "gw_types.h"

namespace gw {

struct GatewayStats {
    // 命令域
    uint32_t commands_received;        // 通过八步校验并进入处理（含 1004）
    uint32_t commands_rejected_1001;
    uint32_t commands_rejected_1002;
    uint32_t commands_rejected_1003;
    uint32_t commands_rejected_1004;
    uint32_t commands_discarded_busy;  // 串行处理期间到达被丢弃（§11）
    uint32_t commands_discarded_validation; // 八步校验丢弃
    uint32_t commands_unmatched_response;   // command_id 不匹配的 UART RESPONSE
    uint32_t dedup_replays;            // 幂等缓存命中重发
    uint32_t dedup_unusable;           // 命中但缓存条目不可重发（数据截断）
    uint32_t timeout_responses;        // ESP 生成 timeout/1006
    // 链路
    uint32_t mqtt_reconnects;
    uint32_t wifi_reconnects;
    uint32_t schema_mismatches;
    uint32_t uart_unexpected_type;     // ESP 收到 COMMAND 方向等异常
    // 查询关联
    uint32_t query_completed;
    uint32_t query_completed_by_proactive; // 主动上报帧完成查询（语义等价）
    // 遥测发布
    uint32_t telemetry_published;

    void reset();
    void diag_line(char* out, uint16_t cap, uint32_t now_ms) const;
};

} // namespace gw
