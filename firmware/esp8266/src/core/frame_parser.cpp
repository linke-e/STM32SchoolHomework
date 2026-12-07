// ============================================================================
// frame_parser.cpp — v1.2 增量帧解析器（回扫规则 B，见头注释）。
// 行为与判据 tools/simulators/protocol/frame.py（v1.2 修订后）逐事件一致；
// 冲突时以 UART_PROTOCOL v1.2 为准并走缺陷流程。
// ============================================================================
#include "frame_parser.h"
#include "crc16.h"

namespace gw {

// ---- 回扫 pending 前置插入（线性数组 + memmove；总量有界）------------------
static void pending_prepend(uint8_t* pending, uint16_t* plen, const uint8_t* bytes,
                            uint16_t n, uint16_t cap) {
    if ((uint16_t)(*plen + n) > cap) {
        *plen = 0; // 防御性有界降级（溢出计数由调用方处理）
        return;
    }
    if (*plen > 0)
        memmove(pending + n, pending, *plen);
    memcpy(pending, bytes, n);
    *plen = (uint16_t)(*plen + n);
}

FrameParser::FrameParser() {
    event_fn_ = 0;
    ctx_ = 0;
    validate_fn_ = 0;
    reset_state();
    counters_.reset();
    pending_len_ = 0;
    last_byte_valid_ = false;
    last_byte_ms_ = 0;
}

void FrameParser::begin(FrameEventFn event_fn, void* ctx, PayloadValidateFn validate_fn) {
    event_fn_ = event_fn;
    ctx_ = ctx;
    validate_fn_ = validate_fn;
}

void FrameParser::reset_state() {
    state_ = ST_SCAN_SOF;
    staged_len_ = 0;
    payload_len_ = 0;
}

void FrameParser::emit(FrameEventKind kind, uint8_t type, uint16_t seq, uint16_t plen) {
    if (!event_fn_) return;
    FrameEvent ev;
    ev.kind = kind;
    ev.message_type = type;
    ev.sequence = seq;
    ev.payload_len = plen;
    // payload 指针仅在 EV_FRAME 时有效（staged_ 在回调同步期内保持完整帧）
    ev.payload = (kind == EV_FRAME && plen > 0) ? (staged_ + 9) : 0;
    if (kind == EV_FRAME && plen == 0) ev.payload = staged_ + 9; // 空 payload 合法视图
    event_fn_(ctx_, ev);
}

// ---- 回扫 pending 前置插入（见文件头实现注记）------------------------------
void FrameParser::feed(const uint8_t* data, uint16_t len, uint32_t now_ms) {
    // (c) 字节间超时：严格大于 100 ms；超时清 pending（不回扫）
    if (state_ != ST_SCAN_SOF && last_byte_valid_ &&
        (uint32_t)(now_ms - last_byte_ms_) > INTERBYTE_TIMEOUT_MS) {
        counters_.dropped_frames++;
        emit(EV_TIMEOUT_DROP);
        reset_state();
        pending_len_ = 0;
    }
    // pending 追加本次块
    if (len > 0) {
        if ((uint16_t)(pending_len_ + len) > PENDING_CAP) {
            // 不可达路径的防御（feed 块过大）：按溢出事件处理
            counters_.buffer_overflow++;
            emit(EV_BUFFER_OVERFLOW);
            reset_state();
            pending_len_ = 0;
            last_byte_ms_ = now_ms;
            last_byte_valid_ = true;
            return;
        }
        memcpy(pending_ + pending_len_, data, len);
        pending_len_ = (uint16_t)(pending_len_ + len);
    }
    // 主消费循环：逐字节；CRC/长度错误触发 (a) 回扫
    while (pending_len_ > 0) {
        uint8_t b = pending_[0];
        pending_len_--;
        if (pending_len_ > 0)
            memmove(pending_, pending_ + 1, pending_len_); // pop(0)

        // CR-T02-7 降栈深：回扫重排字节不再经过两个 STAGED_CAP 栈数组
        //（原 staged_before[525]+replay[525] 使遥测转发链峰值逼近 4KB CONT
        // 上限）。错误帧字节仍完好保存在 staged_（reset_state 只清长度），
        // 失败后直接从 staged_+2 重建回扫序列，写入文件级静态 scratch
        //（feed 仅由主循环单线程调用，无重入）。
        uint16_t staged_before_len = staged_len_;
        uint32_t crc_before = counters_.crc_errors;
        uint32_t len_before = counters_.length_errors;

        feed_byte(b);

        if (counters_.crc_errors != crc_before || counters_.length_errors != len_before) {
            // (a) 完整性未建立：回扫 = staged[SOF 之后] + 触发失败的字节
            if (staged_before_len >= 2) {
                static uint8_t replay[STAGED_CAP]; // CR-T02-7：原位降栈深
                uint16_t rn = (uint16_t)(staged_before_len - 2);
                memcpy(replay, staged_ + 2, rn);
                replay[rn++] = b;
                // 前置插回 pending（若防御性截断发生，计溢出）
                if ((uint16_t)(pending_len_ + rn) > PENDING_CAP) {
                    counters_.buffer_overflow++;
                    emit(EV_BUFFER_OVERFLOW);
                    reset_state();
                    pending_len_ = 0;
                } else {
                    pending_prepend(pending_, &pending_len_, replay, rn, PENDING_CAP);
                }
            }
            // staged_before_len < 2（理论上不可达：长度/CRC 错误至少需 9 字节帧头）
        }
    }
    last_byte_ms_ = now_ms;
    last_byte_valid_ = true;
}

void FrameParser::tick(uint32_t now_ms) {
    if (state_ != ST_SCAN_SOF && last_byte_valid_ &&
        (uint32_t)(now_ms - last_byte_ms_) > INTERBYTE_TIMEOUT_MS) {
        counters_.dropped_frames++;
        emit(EV_TIMEOUT_DROP);
        reset_state();
        pending_len_ = 0;
    }
}

void FrameParser::feed_byte(uint8_t b) {
    if (state_ == ST_SCAN_SOF) {
        if (staged_len_ == 0) {
            if (b == 0xAA)
                staged_[staged_len_++] = b;
            // 噪声字节：跳过不计数（§6.2，五计数器无噪声项）
            return;
        }
        // staged == [AA]
        if (b == 0x55) {
            staged_[staged_len_++] = b;
            state_ = ST_HEADER;
        } else if (b == 0xAA) {
            // 连续 AA：保持 [AA] 继续等待 0x55
        } else {
            staged_len_ = 0; // 假 SOF，回到扫描
        }
        return;
    }

    // 帧内：有界暂存
    if (staged_len_ >= STAGED_CAP) {
        counters_.buffer_overflow++;
        emit(EV_BUFFER_OVERFLOW);
        reset_state();
        return;
    }
    staged_[staged_len_++] = b;

    if (state_ == ST_HEADER) {
        if (staged_len_ == 9) { // SOF(2) + 帧头(7)
            uint16_t plen = (uint16_t)(staged_[7] | ((uint16_t)staged_[8] << 8));
            if (plen > MAX_PAYLOAD) {
                counters_.length_errors++; // §6.1 首个失败项；不缓冲超长 payload
                emit(EV_LENGTH_ERROR);
                reset_state();
                return;
            }
            payload_len_ = plen;
            state_ = (plen > 0) ? ST_PAYLOAD : ST_CRC;
        }
        return;
    }
    if (state_ == ST_PAYLOAD) {
        if (staged_len_ == (uint16_t)(9 + payload_len_))
            state_ = ST_CRC;
        return;
    }
    if (state_ == ST_CRC) {
        if (staged_len_ == (uint16_t)(9 + payload_len_ + 2))
            finalize();
        return;
    }
}

void FrameParser::finalize() {
    uint16_t plen = payload_len_;
    uint8_t version = staged_[2];
    uint8_t type = staged_[3];
    uint16_t seq = (uint16_t)(staged_[5] | ((uint16_t)staged_[6] << 8));
    const uint8_t* body = staged_ + 2; // version..payload 末字节
    uint16_t body_len = (uint16_t)(7 + plen);
    uint16_t crc_off = (uint16_t)(9 + plen);
    uint16_t rx_crc = (uint16_t)(staged_[crc_off] | ((uint16_t)staged_[crc_off + 1] << 8));
    uint16_t calc = crc16_modbus(body, body_len);

    if (calc != rx_crc) {
        counters_.crc_errors++; // §6.1 首个失败项；回扫由 feed 循环依计数增量触发
        emit(EV_CRC_ERROR);
        reset_state();
        return;
    }
    if (version != PROTOCOL_VERSION) {
        counters_.dropped_frames++; // (b) 跳整帧
        emit(EV_VERSION_ERROR, type, seq, plen);
        reset_state();
        return;
    }
    if (!is_known_type(type)) {
        counters_.unknown_type++; // (b) 跳整帧
        emit(EV_UNKNOWN_TYPE, type, seq, plen);
        reset_state();
        return;
    }
    // payload 校验（§6.1 末步）；失败 → dropped_frames（§5"按整帧处理失败计数"）
    bool valid = true;
    if (validate_fn_)
        valid = validate_fn_(type, staged_ + 9, plen);
    if (!valid) {
        counters_.dropped_frames++;
        emit(EV_PAYLOAD_BAD, type, seq, plen);
        reset_state();
        return;
    }
    emit(EV_FRAME, type, seq, plen);
    reset_state(); // 完成或错帧后均复位；后续字节按新帧扫描（支持粘连）
}

} // namespace gw
