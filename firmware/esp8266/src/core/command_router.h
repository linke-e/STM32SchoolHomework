#pragma once
// ============================================================================
// command_router.h — ESP 命令处理（MQTT §7.4 处理顺序 + §11 串行/幂等/时序）。
//
// §7.4 顺序（冻结）：envelope 八步（入口前）→ command_id 格式 → device 闸门
// （1004：响应发布在网关自身 Topic、不转发 UART）→ 白名单（1001）→ parameters
// 键集精确匹配（1002）→ 类型/范围（1002/1003）→ 转发 UART。
//
// §11（冻结）：
//   - 串行：同一时刻 1 条命令（自开始校验至 response 发布完成）；期间到达者
//     丢弃 + WARNING + 计数，不响应（由 Qt 超时呈现）。
//   - command_id 幂等：最近 16 条（LRU）；重复且最终 response 仍在缓存 →
//     重发**同一** response（逐字节相同：缓存 message_id 与两个时间字段）；
//     缓存条目因 data 截断不可重发（R10 降级）→ 丢弃并记录；任何情况不再
//     转发 UART。
//   - 时序：单次尝试 1200 ms / 重发间隔 300 ms / 最多 3 次；耗尽立即发布
//     timeout/1006。最坏 4200 ms < Qt 5000 ms。
//
// 查询响应关联（UART §9）：命令发出后收到的第一帧同类型帧
// （get_device_info ↔ DEVICE_INFO，get_sensor_status ↔ SENSOR_STATUS）作为
// 响应数据；UART RESPONSE 对查询命令不预期（STM32 的应答即信息帧——互审
// 注记见交付报告；若 STM32 亦发 RESPONSE 亦无害）。
// ============================================================================
#include "gw_types.h"
#include "gw_config.h"
#include "envelope.h"
#include "payload_codec.h"
#include "gateway_state.h"
#include "outbound_queue.h"

namespace gw {

class CommandRouter {
public:
    // 缓存条目 data 状态（§11"最终 response 仍在缓存"的实现语义）
    enum DataState : uint8_t {
        DS_NONE = 0,   // 响应无 data（拒绝/超时/非查询）
        DS_CACHED,     // data 在池中（可逐字节重发）
        DS_DROPPED,    // data 曾有但已不可得（池逐出/超上限）→ 重复到达丢弃+记录
    };

public:
    typedef void (*SendUartFn)(void* ctx, const uint8_t* frame, uint16_t len);
    typedef void (*LogFn)(void* ctx, const char* line);
    typedef void (*MsgIdFn)(char out[37]);    // 生成 UUIDv4 形式 message_id
    typedef int64_t (*TimestampFn)();         // NTP UTC ms；未同步返回 TS_NULL

    void begin(SendUartFn send_uart, void* uart_ctx,
               OutboundQueue* response_queue,
               LogFn log, void* log_ctx,
               MsgIdFn msgid_fn, TimestampFn ts_fn,
               uint32_t (*uptime_fn)(),
               PayloadCodec* codec, GatewayStats* stats,
               const char* self_device_id);

    bool busy() const { return busy_; }

    // 八步校验后的命令入口（CV_OK / CV_REJECT_1004；CV_DISCARD 已由入口过滤）
    void submit(const CommandValidation& cv, const uint8_t* payload, uint16_t len,
                uint32_t now);

    // UART 有效帧分发（payload 已通过校验；codec->di/ss/resp/hb 为对应提取）
    void on_uart_frame(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t now);

    void tick(uint32_t now);

    // 幂等缓存查询（测试/诊断辅助）
    bool cache_contains(const char* command_id) const;
    uint8_t cache_size() const;

private:
    enum PendingKind : uint8_t {
        PK_NONE = 0,
        PK_SET_SAMPLING,
        PK_GET_DEVICE_INFO,
        PK_GET_SENSOR_STATUS,
    };

    struct CacheEntry {
        bool used;
        uint8_t data_state;       // DS_NONE / DS_CACHED / DS_DROPPED（见下）
        int8_t data_slot;         // DS_CACHED：data 池槽号
        uint16_t data_len;
        char command_id[33];
        char message_id[65];
        uint8_t result;
        int32_t error_code;
        char message[129];
        bool has_applied;
        uint32_t applied_interval;
        int64_t ts;               // 原始响应的时间字段（重发逐字节一致）
        uint32_t uptime;
        uint32_t last_used;       // LRU 序
    };

    void start_pipeline(PendingKind kind, const char* command_id);
    void send_and_arm(const char* command_id, const char* command, bool has_interval,
                      uint32_t interval, uint32_t now);
    void resend_pending(uint32_t now);
    void timeout_now(uint32_t now);
    void complete_query_from_frame(uint8_t type, const uint8_t* payload, uint16_t len,
                                   uint32_t now);
    bool publish_small(const char* device_id, const char* message_id, int64_t ts,
                       uint32_t uptime, const char* command_id, ResultEnum result,
                       int32_t error_code, const char* message, bool has_applied,
                       uint32_t applied_interval);
    void generate_response(const char* command_id, ResultEnum result, int32_t code,
                           const char* message, uint32_t now, bool cache_it,
                           const char* data = 0, uint16_t data_len = 0);
    void cache_put(const char* command_id, const char* message_id, uint8_t result,
                   int32_t error_code, const char* message, bool has_applied,
                   uint32_t applied_interval, int64_t ts, uint32_t uptime,
                   const char* data, uint16_t data_len);
    CacheEntry* cache_get(const char* command_id);
    void republish_cached(const CacheEntry& e);

    SendUartFn send_uart_;
    void* uart_ctx_;
    OutboundQueue* queue_;
    LogFn log_;
    void* log_ctx_;
    MsgIdFn msgid_;
    TimestampFn ts_fn_;
    uint32_t (*uptime_fn_)();
    PayloadCodec* codec_;
    GatewayStats* stats_;
    char self_id_[36];

    bool busy_;
    PendingKind pending_kind_;
    char pending_command_id_[33];
    uint32_t pending_interval_;
    uint8_t attempt_;
    bool in_gap_;
    uint32_t attempt_deadline_;
    uint32_t gap_deadline_;
    bool query_data_ready_;
    char query_data_[GW_TXQ_ENTRY_CAP];
    uint16_t query_data_len_;

    uint16_t tx_seq_; // 帧头传输层 sequence（uint16 回绕；每帧自增，§2.1）
    uint32_t now_last_; // 最近入口时刻（core 层不依赖 Arduino millis()）

    CacheEntry cache_[GW_CMDCACHE_DEPTH];
    // 查询响应 data 池（4×512 B，独立 LRU；被重用/逐出后对应条目降级为
    // DS_DROPPED——重复到达按 §11"否则丢弃并记录"，不再转发 UART）
    uint8_t data_pool_[GW_CMDCACHE_DATA_SLOTS][GW_CMDCACHE_DATA_CAP];
    int8_t pool_owner_[GW_CMDCACHE_DATA_SLOTS]; // 持有该槽的 cache 下标，-1=空
    uint32_t cache_clock_; // LRU 访问序

    void pool_release(int8_t slot);
    int8_t pool_assign(int cache_idx); // 为 cache 下标分配/偷取槽
    const uint8_t* pool_get(int8_t slot) const { return data_pool_[slot]; }
};

// UART COMMAND 帧构造（亦供测试直接调用）：返回帧长度，0=失败
uint16_t build_uart_command_frame(uint8_t* out, uint16_t cap, uint16_t seq,
                                  const char* command_id, const char* command,
                                  bool has_interval, uint32_t interval);

} // namespace gw
