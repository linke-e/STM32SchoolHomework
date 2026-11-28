#pragma once
// ============================================================================
// frame_parser.h — UART 增量帧解析器（UART_PROTOCOL v1.2 §2/§6，含回扫）。
//
// 冻结行为（ADR-0003 J13，判据原型 REVIEW_T05-001 附录 A.5 规则 B）：
//   (a) 完整性未建立（CRC 失败 / payload_length > 512）
//        → 从错帧 SOF 之后回扫：把"staged[SOF 之后的字节] + 触发失败的那个字节"
//          重排回待处理队列，有界迭代（不得递归）。
//        实现注意（原型首版的坑）：回扫重排必须重新包含"触发失败的那个字节"，
//        否则后继真实帧会少 1 字节而挂起。
//   (b) 完整性已建立但被拒（version≠0x01 / 未知 message_type / payload 校验失败）
//        → 跳整帧，从该帧 CRC 字段之后继续。
//   (c) 字节间超时（帧内相邻字节间隔 >100 ms，严格大于）
//        → 丢弃已暂存字节，从后续字节继续扫描（不回扫），计 dropped_frames。
//
// 校验顺序（§6.1 冻结）：payload_length ≤512 → CRC → version → type → payload；
// 一帧只归因首个失败项（不叠加计数，§6.2）。
//
// 噪声字节（未形成 SOF）不计数。所有缓冲有界：staged ≤525、pending 1024。
// 事件类别与判据 TV-FRAME conventions 一致（frame|crc_error|length_error|
// unknown_type|version_error|payload_bad|timeout_drop|buffer_overflow）。
// ============================================================================
#include "gw_types.h"

namespace gw {

// payload 校验回调：返回 false 时解析器计 dropped_frames 并发 payload_bad。
// 校验器同时负责字段提取（见 payload_codec），供分发层直接消费。
typedef bool (*PayloadValidateFn)(uint8_t message_type, const uint8_t* payload,
                                  uint16_t len);
// 事件回调：同步调用，回调内不得阻塞。
typedef void (*FrameEventFn)(void* ctx, const FrameEvent& ev);

class FrameParser {
public:
    static const uint16_t STAGED_CAP = 525;   // 最大帧 523 + 余量（§6：单帧暂存 ≤525）
    static const uint16_t PENDING_CAP = 1024; // 回扫待处理队列（feed 块 ≤256 时最坏 ~780）

    FrameParser();

    void begin(FrameEventFn event_fn, void* ctx, PayloadValidateFn validate_fn);

    // 喂入任意长度字节块（增量状态机；now_ms 单调毫秒，由调用方提供）。
    // 建议 len ≤ GW_FEED_CHUNK_MAX(256)，保证回扫 pending 上界。
    void feed(const uint8_t* data, uint16_t len, uint32_t now_ms);

    // 无新字节时的超时巡检（可选；向量复现时不调用以保持与判据逐点一致）。
    void tick(uint32_t now_ms);

    const UartCounters& counters() const { return counters_; }
    UartCounters& counters() { return counters_; }

    // 测试/诊断辅助
    bool in_frame() const { return state_ != ST_SCAN_SOF; }
    uint16_t staged_len() const { return staged_len_; }

private:
    enum State : uint8_t { ST_SCAN_SOF = 0, ST_HEADER, ST_PAYLOAD, ST_CRC };

    void reset_state();
    void feed_byte(uint8_t b);
    void emit(FrameEventKind kind, uint8_t type = 0, uint16_t seq = 0, uint16_t plen = 0);
    void finalize();

    FrameEventFn event_fn_;
    void* ctx_;
    PayloadValidateFn validate_fn_;

    State state_;
    uint8_t staged_[STAGED_CAP];
    uint16_t staged_len_;
    uint16_t payload_len_; // 当前帧 payload 长度（HEADER 完成后有效）

    uint8_t pending_[PENDING_CAP];
    uint16_t pending_len_;

    bool last_byte_valid_;
    uint32_t last_byte_ms_;

    UartCounters counters_;
};

} // namespace gw
