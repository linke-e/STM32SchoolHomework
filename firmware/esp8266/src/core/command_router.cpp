// ============================================================================
// command_router.cpp — 命令处理实现（§7.4 闸门 + §11 串行/幂等/时序）。
//
// 栈纪律：ESP8266 loop 任务栈仅 4 KB——所有 envelope/data 拼装均使用队列槽
// 缓冲（push_begin/push_commit，零拷贝）或 ≤640 B 栈缓冲；禁止 1 KB+ 栈数组。
// ============================================================================
#include "command_router.h"
#include "crc16.h"
#include <string.h>
#include <stdio.h>

namespace gw {

// ---- UART COMMAND 帧构造（UART §2/§4.4）------------------------------------
uint16_t build_uart_command_frame(uint8_t* out, uint16_t cap, uint16_t seq,
                                  const char* command_id, const char* command,
                                  bool has_interval, uint32_t interval) {
    char payload[192];
    int n;
    if (has_interval)
        n = snprintf(payload, sizeof(payload),
                     "{\"command_id\":\"%s\",\"command\":\"%s\",\"parameters\":"
                     "{\"interval_ms\":%lu}}",
                     command_id, command, (unsigned long)interval);
    else
        n = snprintf(payload, sizeof(payload),
                     "{\"command_id\":\"%s\",\"command\":\"%s\",\"parameters\":{}}",
                     command_id, command);
    if (n <= 0 || n >= (int)sizeof(payload)) return 0;
    uint16_t plen = (uint16_t)n;
    uint16_t flen = (uint16_t)(9 + plen + 2);
    if (flen > cap) return 0;
    out[0] = 0xAA;
    out[1] = 0x55;
    out[2] = PROTOCOL_VERSION;
    out[3] = MSG_COMMAND;
    out[4] = 0x00; // flags 保留（§2：发送 0x00）
    out[5] = (uint8_t)(seq & 0xFF);
    out[6] = (uint8_t)((seq >> 8) & 0xFF);
    out[7] = (uint8_t)(plen & 0xFF);
    out[8] = (uint8_t)((plen >> 8) & 0xFF);
    memcpy(out + 9, payload, plen);
    uint16_t crc = crc16_modbus(out + 2, (uint16_t)(7 + plen)); // version..payload
    out[9 + plen] = (uint8_t)(crc & 0xFF);     // LSB 在前（§2.2）
    out[9 + plen + 1] = (uint8_t)((crc >> 8) & 0xFF);
    return flen;
}

// ---- begin -----------------------------------------------------------------
void CommandRouter::begin(SendUartFn send_uart, void* uart_ctx,
                          OutboundQueue* response_queue,
                          LogFn log, void* log_ctx,
                          MsgIdFn msgid_fn, TimestampFn ts_fn,
                          uint32_t (*uptime_fn)(),
                          PayloadCodec* codec, GatewayStats* stats,
                          const char* self_device_id) {
    send_uart_ = send_uart;
    uart_ctx_ = uart_ctx;
    queue_ = response_queue;
    log_ = log;
    log_ctx_ = log_ctx;
    msgid_ = msgid_fn;
    ts_fn_ = ts_fn;
    uptime_fn_ = uptime_fn;
    codec_ = codec;
    stats_ = stats;
    strncpy(self_id_, self_device_id, sizeof(self_id_) - 1);
    self_id_[sizeof(self_id_) - 1] = 0;
    busy_ = false;
    pending_kind_ = PK_NONE;
    pending_command_id_[0] = 0;
    pending_interval_ = 0;
    attempt_ = 0;
    in_gap_ = false;
    attempt_deadline_ = 0;
    gap_deadline_ = 0;
    query_data_ready_ = false;
    query_data_len_ = 0;
    tx_seq_ = 0;
    now_last_ = 0;
    cache_clock_ = 0;
    for (int i = 0; i < GW_CMDCACHE_DEPTH; ++i) {
        cache_[i].used = false;
        cache_[i].data_state = DS_NONE;
        cache_[i].data_slot = -1;
        cache_[i].data_len = 0;
        cache_[i].last_used = 0;
    }
    for (int i = 0; i < GW_CMDCACHE_DATA_SLOTS; ++i)
        pool_owner_[i] = -1;
}

// ---- 幂等缓存（§11：最近 16 条，LRU）---------------------------------------
CommandRouter::CacheEntry* CommandRouter::cache_get(const char* command_id) {
    for (int i = 0; i < GW_CMDCACHE_DEPTH; ++i)
        if (cache_[i].used && strcmp(cache_[i].command_id, command_id) == 0)
            return &cache_[i];
    return 0;
}

bool CommandRouter::cache_contains(const char* command_id) const {
    for (int i = 0; i < GW_CMDCACHE_DEPTH; ++i)
        if (cache_[i].used && strcmp(cache_[i].command_id, command_id) == 0) return true;
    return false;
}

uint8_t CommandRouter::cache_size() const {
    uint8_t n = 0;
    for (int i = 0; i < GW_CMDCACHE_DEPTH; ++i)
        if (cache_[i].used) ++n;
    return n;
}

// ---- data 池（4 槽独立 LRU；见 gw_config.h R10 修订注记）-------------------
void CommandRouter::pool_release(int8_t slot) {
    if (slot < 0 || slot >= GW_CMDCACHE_DATA_SLOTS) return;
    int owner = pool_owner_[slot];
    if (owner >= 0 && owner < GW_CMDCACHE_DEPTH &&
        cache_[owner].data_slot == slot) {
        cache_[owner].data_slot = -1;
        if (cache_[owner].data_state == DS_CACHED)
            cache_[owner].data_state = DS_DROPPED; // data 失去 → §11 丢弃路径
    }
    pool_owner_[slot] = -1;
}

int8_t CommandRouter::pool_assign(int cache_idx) {
    // 空槽优先；否则偷取"持有者中 last_used 最旧"的槽（当前条目必然更新）
    for (int s = 0; s < GW_CMDCACHE_DATA_SLOTS; ++s)
        if (pool_owner_[s] < 0) {
            pool_owner_[s] = (int8_t)cache_idx;
            return (int8_t)s;
        }
    int victim_slot = 0;
    uint32_t victim_lru = 0xFFFFFFFFu;
    for (int s = 0; s < GW_CMDCACHE_DATA_SLOTS; ++s) {
        int owner = pool_owner_[s];
        uint32_t lru = (owner >= 0 && owner < GW_CMDCACHE_DEPTH)
                           ? cache_[owner].last_used
                           : 0;
        if (lru < victim_lru) {
            victim_lru = lru;
            victim_slot = s;
        }
    }
    pool_release((int8_t)victim_slot);
    pool_owner_[victim_slot] = (int8_t)cache_idx;
    return (int8_t)victim_slot;
}

void CommandRouter::cache_put(const char* command_id, const char* message_id,
                              uint8_t result, int32_t error_code, const char* message,
                              bool has_applied, uint32_t applied_interval,
                              int64_t ts, uint32_t uptime,
                              const char* data, uint16_t data_len) {
    CacheEntry* e = cache_get(command_id);
    if (!e) {
        e = &cache_[0];
        for (int i = 0; i < GW_CMDCACHE_DEPTH; ++i) {
            if (!cache_[i].used) { e = &cache_[i]; break; }
            if (cache_[i].last_used < e->last_used) e = &cache_[i];
        }
    }
    // 释放该条目旧 data 槽（若被其他条目偷走则 pool_owner 已不指向它）
    if (e->data_slot >= 0 && pool_owner_[e->data_slot] ==
                                 (int)(e - cache_)) {
        pool_owner_[e->data_slot] = -1;
    }
    memset(e, 0, sizeof(*e));
    e->used = true;
    e->data_slot = -1;
    e->data_state = DS_NONE;
    strncpy(e->command_id, command_id, sizeof(e->command_id) - 1);
    strncpy(e->message_id, message_id, sizeof(e->message_id) - 1);
    e->result = result;
    e->error_code = error_code;
    strncpy(e->message, message, sizeof(e->message) - 1);
    e->has_applied = has_applied;
    e->applied_interval = applied_interval;
    e->ts = ts;
    e->uptime = uptime;
    if (data && data_len > GW_CMDCACHE_DATA_CAP) {
        e->data_state = DS_DROPPED; // 超 512 B：§11"否则丢弃并记录"路径
        e->data_len = data_len;
    } else if (data && data_len > 0) {
        int8_t slot = pool_assign((int)(e - cache_));
        if (slot >= 0) {
            memcpy(data_pool_[slot], data, data_len);
            e->data_slot = slot;
            e->data_len = data_len;
            e->data_state = DS_CACHED;
        } else {
            e->data_state = DS_DROPPED;
            e->data_len = data_len;
        }
    }
    e->last_used = ++cache_clock_;
}

// ---- 发布辅助：无 data 的小 envelope（栈 ≤640 B）→ push() ------------------
bool CommandRouter::publish_small(const char* device_id, const char* message_id,
                                  int64_t ts, uint32_t uptime, const char* command_id,
                                  ResultEnum result, int32_t error_code,
                                  const char* message, bool has_applied,
                                  uint32_t applied_interval) {
    // CR-T02-7 降栈深：640 B envelope 缓冲改文件级静态（主循环单线程，无重入）
    static char buf[640];
    if (!build_response_envelope(buf, sizeof(buf), device_id, message_id, ts, uptime,
                                 command_id, result, error_code, message, has_applied,
                                 applied_interval, NULL))
        return false;
    return queue_->push(QC_RESPONSE, buf, (uint16_t)strlen(buf), now_last_);
}

// CR-T02-7 降栈深：envelope 前缀构建共享 scratch（republish/generate 两条
// 响应路径顺序使用，单线程主循环；不复用栈数组是为避免 CONT 溢出复发）
static char s_resp_prefix[512];

// 重发缓存命中：带 data 的逐字节一致重发（槽内拼装：prefix + 池中 cached data）
void CommandRouter::republish_cached(const CacheEntry& e) {
    char* slot = queue_->push_begin(QC_RESPONSE, now_last_);
    if (!slot) return;
    char* prefix = s_resp_prefix;
    // 与首次发布逐字节一致的关键：缓存保存了原始 message_id 与两个时间字段。
    if (!build_response_envelope(prefix, sizeof(s_resp_prefix), self_id_, e.message_id,
                                 e.ts, e.uptime, e.command_id,
                                 (ResultEnum)e.result, e.error_code, e.message,
                                 e.has_applied, e.applied_interval, NULL)) {
        queue_->push_abort();
        return;
    }
    uint16_t pn = (uint16_t)strlen(prefix);
    if (pn > 0 && prefix[pn - 1] == '}') pn--; // 去闭合，追加 data
    uint16_t dlen = 0;
    const uint8_t* pool_data = 0;
    if (e.data_state == DS_CACHED && e.data_slot >= 0 && e.data_len > 0)
        pool_data = pool_get(e.data_slot);
    if (pool_data) {
        if ((uint16_t)(pn + 8 + e.data_len + 1) > GW_TXQ_ENTRY_CAP) {
            queue_->push_abort();
            return;
        }
    }
    if ((uint16_t)(pn + dlen + 1) > GW_TXQ_ENTRY_CAP) {
        queue_->push_abort();
        return;
    }
    memcpy(slot, prefix, pn); // 前缀就位（此前仅构建在栈上，槽内是空缓冲）
    if (pool_data) {
        memcpy(slot + pn, ",\"data\":", 8);
        memcpy(slot + pn + 8, pool_data, e.data_len);
        dlen = (uint16_t)(8 + e.data_len);
    }
    slot[pn + dlen] = '}';
    if (!queue_->push_commit((uint16_t)(pn + dlen + 1)))
        log_(log_ctx_, "[cmd] WARNING republish envelope oversize");
}

// ---- ESP 生成响应 ----------------------------------------------------------
void CommandRouter::generate_response(const char* command_id, ResultEnum result,
                                      int32_t code, const char* message,
                                      uint32_t now, bool cache_it,
                                      const char* data, uint16_t data_len) {
    (void)now;
    char mid[37];
    if (msgid_) msgid_(mid);
    int64_t ts = ts_fn_ ? ts_fn_() : TS_NULL;
    uint32_t up = uptime_fn_ ? uptime_fn_() : 0;
    if (!data) {
        if (!publish_small(self_id_, mid, ts, up, command_id, result, code, message,
                           false, 0)) {
            if (log_) log_(log_ctx_, "[cmd] WARNING response publish failed/dropped");
            return;
        }
    } else {
        // 带数据路径：槽内拼装
        char* slot = queue_->push_begin(QC_RESPONSE, now_last_);
        if (!slot) return;
        char* prefix = s_resp_prefix;
        uint16_t pn = 0;
        if (!build_response_envelope(prefix, sizeof(s_resp_prefix), self_id_, mid, ts, up,
                                     command_id, result, code, message, false, 0,
                                     NULL)) {
            queue_->push_abort();
            return;
        }
        pn = (uint16_t)strlen(prefix);
        if (pn > 0 && prefix[pn - 1] == '}') pn--;
        if ((uint16_t)(pn + 8 + data_len + 2) > GW_TXQ_ENTRY_CAP) {
            queue_->push_abort();
            if (log_) log_(log_ctx_, "[cmd] WARNING response envelope oversize");
            return;
        }
        memcpy(slot + pn, ",\"data\":", 8);
        memcpy(slot + pn + 8, data, data_len);
        slot[pn + 8 + data_len] = '}';
        queue_->push_commit((uint16_t)(pn + 8 + data_len + 1));
    }
    if (cache_it)
        cache_put(command_id, mid, (uint8_t)result, code, message, false, 0, ts, up,
                  data, data_len);
}

// ---- submit：§7.4 内容闸门（device 闸门已在八步校验定位）--------------------
void CommandRouter::submit(const CommandValidation& cv, const uint8_t* payload,
                           uint16_t len, uint32_t now) {
    now_last_ = now;
    // 串行闸门（§11）必须先于一切：处理期间到达的其他 command（含 device
    // 不匹配者）直接丢弃并记录，不响应（由 Qt 超时呈现）。正常路径在 MQTT
    // 回调层已过滤，此处为防御性二道闸。
    if (busy_) {
        stats_->commands_discarded_busy++;
        if (log_) log_(log_ctx_, "[cmd] WARNING discarded (pipeline busy)");
        return;
    }

    // device 闸门（§7.4 步 2，先于一切内容检查；响应发布在网关自身 Topic）
    if (cv.outcome == CommandValidation::CV_REJECT_1004) {
        stats_->commands_rejected_1004++;
        char msg[96];
        char safe[36];
        uint16_t k = 0;
        for (; k < 32 && cv.foreign_device_id[k]; ++k) {
            unsigned char c = (unsigned char)cv.foreign_device_id[k];
            safe[k] = (c >= 0x20 && c <= 0x7E) ? (char)c : '?';
        }
        safe[k] = 0;
        snprintf(msg, sizeof(msg), "device_id mismatch: got '%s'", safe);
        generate_response(cv.command_id_echo, RES_REJECTED, 1004, msg, now, true);
        if (log_) {
            char line[128];
            snprintf(line, sizeof(line),
                     "[cmd] WARNING rejected/1004 routed to self topic (%s)", safe);
            log_(log_ctx_, line);
        }
        return;
    }

    // command_id 幂等（§11）：任何情况不得为同一 command_id 再次转发 UART。
    // data_state==DS_DROPPED（池逐出/超上限）→ §11"否则丢弃并记录"路径。
    CacheEntry* ce = cache_get(cv.command_id);
    if (ce) {
        if (ce->data_state == DS_DROPPED) {
            stats_->dedup_unusable++;
            if (log_)
                log_(log_ctx_,
                     "[cmd] WARNING duplicate command_id: cached response no longer "
                     "fully cached (data evicted/oversize), discarded");
        } else {
            stats_->dedup_replays++;
            republish_cached(*ce);
            if (log_)
                log_(log_ctx_, "[cmd] duplicate command_id: republished cached response");
        }
        return;
    }

    stats_->commands_received++;

    // 重新扫描顶层（拿 parameters span；八步校验的 scan 为局部对象）
    JsonScanResult scan;
    if (!json_scan(payload, len, &scan)) {
        stats_->commands_discarded_validation++; // 不可达防御
        return;
    }
    const JsonScanEntry* pe = json_scan_find(scan, "parameters", 10);
    if (!pe || pe->vtype != JV_OBJECT) {
        stats_->commands_discarded_validation++; // 不可达防御（步 8 已保证）
        return;
    }

    // 步 3：白名单（1001）
    bool known = !strcmp(cv.command, CMD_SET_SAMPLING_INTERVAL) ||
                 !strcmp(cv.command, CMD_GET_DEVICE_INFO) ||
                 !strcmp(cv.command, CMD_GET_SENSOR_STATUS);
    if (!known) {
        stats_->commands_rejected_1001++;
        char msg[96];
        char safe[24];
        uint16_t k = 0;
        for (; k < 20 && cv.command[k]; ++k) {
            unsigned char c = (unsigned char)cv.command[k];
            safe[k] = (c >= 0x20 && c <= 0x7E) ? (char)c : '?';
        }
        safe[k] = 0;
        snprintf(msg, sizeof(msg), "unknown command '%s'", safe);
        generate_response(cv.command_id, RES_REJECTED, 1001, msg, now, true);
        if (log_) log_(log_ctx_, "[cmd] rejected/1001 (unknown command)");
        return;
    }

    // 步 4：parameters 键集与定义完全一致（1002；J5 扩展）
    JsonScanResult inner;
    if (!json_scan(payload + pe->val_off, pe->val_len, &inner)) {
        stats_->commands_rejected_1002++;
        generate_response(cv.command_id, RES_REJECTED, 1002,
                          "parameters object malformed", now, true);
        return;
    }
    if (!strcmp(cv.command, CMD_SET_SAMPLING_INTERVAL)) {
        const JsonScanEntry* im =
            (inner.n_entries == 1) ? json_scan_find(inner, "interval_ms", 11) : 0;
        if (!im) {
            stats_->commands_rejected_1002++;
            generate_response(cv.command_id, RES_REJECTED, 1002,
                              "parameters key set must be exactly {interval_ms}",
                              now, true);
            if (log_) log_(log_ctx_, "[cmd] rejected/1002 (key set)");
            return;
        }
        // 步 5：类型（1002）→ 范围（1003）；越界一律拒绝不截断
        if (im->vtype != JV_INT) {
            stats_->commands_rejected_1002++;
            generate_response(cv.command_id, RES_REJECTED, 1002,
                              "interval_ms must be JSON integer literal", now, true);
            if (log_) log_(log_ctx_, "[cmd] rejected/1002 (type)");
            return;
        }
        uint32_t val = 0;
        if (!json_entry_uint32(payload + pe->val_off, im, &val)) {
            stats_->commands_rejected_1002++;
            generate_response(cv.command_id, RES_REJECTED, 1002,
                              "interval_ms not uint32", now, true);
            return;
        }
        if (val < (uint32_t)GW_INTERVAL_MIN_MS || val > (uint32_t)GW_INTERVAL_MAX_MS) {
            stats_->commands_rejected_1003++;
            char msg[96];
            snprintf(msg, sizeof(msg), "interval_ms=%lu out of range [%d, %d]",
                     (unsigned long)val, (int)GW_INTERVAL_MIN_MS,
                     (int)GW_INTERVAL_MAX_MS);
            generate_response(cv.command_id, RES_REJECTED, 1003, msg, now, true);
            if (log_) log_(log_ctx_, "[cmd] rejected/1003 (range)");
            return;
        }
        // 步 6：转发 UART 执行（串行窗口自此开启）
        start_pipeline(PK_SET_SAMPLING, cv.command_id);
        send_and_arm(cv.command_id, cv.command, true, val, now);
        return;
    }
    // get_device_info / get_sensor_status：无参命令（携带参数同样 1002，J5）
    if (inner.n_entries != 0) {
        stats_->commands_rejected_1002++;
        generate_response(cv.command_id, RES_REJECTED, 1002,
                          "command takes no parameters", now, true);
        if (log_) log_(log_ctx_, "[cmd] rejected/1002 (params on no-arg command)");
        return;
    }
    PendingKind pk = !strcmp(cv.command, CMD_GET_DEVICE_INFO) ? PK_GET_DEVICE_INFO
                                                              : PK_GET_SENSOR_STATUS;
    start_pipeline(pk, cv.command_id);
    send_and_arm(cv.command_id, cv.command, false, 0, now);
}

void CommandRouter::start_pipeline(PendingKind kind, const char* command_id) {
    busy_ = true;
    pending_kind_ = kind;
    strncpy(pending_command_id_, command_id, sizeof(pending_command_id_) - 1);
    pending_command_id_[sizeof(pending_command_id_) - 1] = 0;
    query_data_ready_ = false;
    query_data_len_ = 0;
}

namespace {
// CR-T02-7 降栈深：UART COMMAND 帧构造缓冲（send/resend 串行使用，单线程）
uint8_t s_uart_frame[523];
} // namespace

void CommandRouter::send_and_arm(const char* command_id, const char* command,
                                 bool has_interval, uint32_t interval, uint32_t now) {
    pending_interval_ = interval;
    uint8_t* frame = s_uart_frame;
    uint16_t flen = build_uart_command_frame(frame, sizeof(s_uart_frame), tx_seq_,
                                             command_id, command, has_interval,
                                             interval);
    tx_seq_++; // 每发送一帧自增（uint16 回绕；重发亦自增，§2.1）
    if (flen == 0) {
        // 构造失败（理论不可达：字段已限长）→ 按 error/1005 处理，不留悬挂管线
        busy_ = false;
        pending_kind_ = PK_NONE;
        generate_response(command_id, RES_ERROR, 1005,
                          "internal: command frame build failed", now, false);
        return;
    }
    if (send_uart_) send_uart_(uart_ctx_, frame, flen);
    attempt_ = 1;
    in_gap_ = false;
    attempt_deadline_ = now + GW_CMD_ATTEMPT_WAIT_MS;
    if (log_) {
        char line[96];
        snprintf(line, sizeof(line), "[cmd] forward '%s' attempt 1/%u", command_id,
                 (unsigned)GW_CMD_MAX_ATTEMPTS);
        log_(log_ctx_, line);
    }
}

// ---- tick：尝试超时 → 重发间隔 → 重发；耗尽 → timeout/1006 ------------------
void CommandRouter::tick(uint32_t now) {
    now_last_ = now;
    if (!busy_) return;
    if (in_gap_) {
        if (now < gap_deadline_) return;
        resend_pending(now); // 重发间隔（300 ms）届满，sequence 自增
        return;
    }
    if (now < attempt_deadline_) return; // 单次尝试等待未满 1200 ms
    if (attempt_ < GW_CMD_MAX_ATTEMPTS) {
        in_gap_ = true;
        gap_deadline_ = now + GW_CMD_RESEND_GAP_MS;
        if (log_) {
            char line[96];
            snprintf(line, sizeof(line), "[cmd] attempt %u/%u timeout, resend in %d ms",
                     (unsigned)attempt_, (unsigned)GW_CMD_MAX_ATTEMPTS,
                     (int)GW_CMD_RESEND_GAP_MS);
            log_(log_ctx_, line);
        }
        return;
    }
    timeout_now(now); // 3 次失败 → 立即发布 timeout/1006（UART §7 / MQTT §7.2）
}

void CommandRouter::timeout_now(uint32_t now) {
    stats_->timeout_responses++;
    busy_ = false;
    pending_kind_ = PK_NONE;
    generate_response(pending_command_id_, RES_TIMEOUT, 1006,
                      "stm32 no response after retries exhausted", now, true);
    if (log_) log_(log_ctx_, "[cmd] timeout/1006 published");
}

// ---- UART 帧分发（payload 已通过帧层校验）----------------------------------
void CommandRouter::on_uart_frame(uint8_t type, const uint8_t* payload,
                                  uint16_t len, uint32_t now) {
    now_last_ = now;
    switch (type) {
        case MSG_RESPONSE: {
            if (!busy_) {
                if (log_) log_(log_ctx_, "[cmd] UART RESPONSE without pending command");
                return;
            }
            if (pending_kind_ != PK_SET_SAMPLING) {
                // 查询命令不预期 UART RESPONSE（STM32 应答即信息帧）；若到达亦
                // 记录（互审注记：Agent 01 侧可选行为）
                stats_->commands_unmatched_response++;
                if (log_) log_(log_ctx_, "[cmd] unexpected RESPONSE for query command");
                return;
            }
            const ResponseExtract& r = codec_->resp;
            if (strcmp(r.command_id, pending_command_id_) != 0) {
                stats_->commands_unmatched_response++;
                if (log_) log_(log_ctx_, "[cmd] RESPONSE command_id mismatch");
                return;
            }
            // result/error_code/message/applied 直传（校验器已保证 result↔码
            // 对应、applied 仅 success 且结构恰 {interval_ms}）
            char mid[37];
            if (msgid_) msgid_(mid);
            int64_t ts = ts_fn_ ? ts_fn_() : TS_NULL;
            uint32_t up = uptime_fn_ ? uptime_fn_() : 0;
            bool ok = publish_small(self_id_, mid, ts, up, r.command_id, r.result,
                                    r.error_code, r.message, r.has_applied,
                                    r.applied_interval);
            if (ok)
                cache_put(pending_command_id_, mid, (uint8_t)r.result, r.error_code,
                          r.message, r.has_applied, r.applied_interval, ts, up, NULL, 0);
            busy_ = false;
            pending_kind_ = PK_NONE;
            return;
        }
        case MSG_DEVICE_INFO:
        case MSG_SENSOR_STATUS: {
            PendingKind want = (type == MSG_DEVICE_INFO) ? PK_GET_DEVICE_INFO
                                                         : PK_GET_SENSOR_STATUS;
            if (!busy_ || pending_kind_ != want) {
                // 主动上报帧：无匹配查询时不发布（该消息仅作查询响应数据，
                // UART §9 映射表；状态变化事件注册表无对应类型，V1.0 不发布）
                if (busy_) stats_->query_completed_by_proactive++;
                return;
            }
            if (query_data_ready_) return; // 仅取第一帧同类型帧（§9）
            complete_query_from_frame(type, payload, len, now);
            return;
        }
        case MSG_COMMAND:
            // 错误方向（STM32→ESP 不发送 COMMAND）
            stats_->uart_unexpected_type++;
            if (log_) log_(log_ctx_, "[uart] WARNING unexpected COMMAND from MCU");
            return;
        default:
            return; // TELEMETRY/HEARTBEAT 由主循环处理
    }
}

// 查询完成：第一帧同类型 DEVICE_INFO/SENSOR_STATUS → data 重建 → success 响应
void CommandRouter::complete_query_from_frame(uint8_t type, const uint8_t* payload,
                                              uint16_t len, uint32_t now) {
    (void)now;
    char done_id[33];
    strncpy(done_id, pending_command_id_, sizeof(done_id) - 1);
    done_id[sizeof(done_id) - 1] = 0;

    char mid[37];
    if (msgid_) msgid_(mid);
    int64_t ts = ts_fn_ ? ts_fn_() : TS_NULL;
    uint32_t up = uptime_fn_ ? uptime_fn_() : 0;

    char* slot = queue_->push_begin(QC_RESPONSE, now_last_);
    if (!slot) {
        if (log_) log_(log_ctx_, "[cmd] WARNING query response dropped (queue policy)");
        busy_ = false;
        pending_kind_ = PK_NONE;
        return;
    }
    static char prefix[384]; // CR-T02-7 降栈深（单线程主循环）
    uint16_t pn = 0;
    if (!build_query_response_prefix(prefix, sizeof(prefix), &pn, self_id_, mid, ts,
                                     up, done_id)) {
        queue_->push_abort();
        busy_ = false;
        pending_kind_ = PK_NONE;
        return;
    }
    uint16_t cap_left = (uint16_t)(GW_TXQ_ENTRY_CAP - pn);
    uint16_t dlen;
    if (type == MSG_DEVICE_INFO)
        dlen = codec_->build_device_info_data(payload, len, codec_->di, slot + pn,
                                              cap_left);
    else
        dlen = codec_->build_sensor_status_data(payload, len, codec_->ss, slot + pn,
                                                cap_left);
    if (dlen == 0 || (uint16_t)(pn + dlen + 1) > GW_TXQ_ENTRY_CAP) {
        queue_->push_abort();
        if (log_) log_(log_ctx_, "[cmd] WARNING query data rebuild failed/oversize");
        busy_ = false;
        pending_kind_ = PK_NONE;
        return;
    }
    memcpy(slot, prefix, pn); // 前缀就位（data 已重建在槽内偏移 pn 处）
    slot[pn + dlen] = '}';
    const char* data_ptr = slot + pn; // 槽内存稳定，提交后仍可读
    if (queue_->push_commit((uint16_t)(pn + dlen + 1)))
        cache_put(done_id, mid, RES_SUCCESS, 0, "ok", false, 0, ts, up, data_ptr,
                  dlen); // data 入池（4 槽 LRU）；超上限置 DS_DROPPED（§11 丢弃路径）
    busy_ = false;
    pending_kind_ = PK_NONE;
    stats_->query_completed++;
}

// ---- 重发（sequence 自增、参数重建）----------------------------------------
void CommandRouter::resend_pending(uint32_t now) {
    in_gap_ = false;
    const char* cmd_name = (pending_kind_ == PK_SET_SAMPLING)
                               ? CMD_SET_SAMPLING_INTERVAL
                               : (pending_kind_ == PK_GET_DEVICE_INFO
                                      ? CMD_GET_DEVICE_INFO
                                      : CMD_GET_SENSOR_STATUS);
    uint8_t* frame = s_uart_frame;
    uint16_t flen = build_uart_command_frame(frame, sizeof(s_uart_frame), tx_seq_,
                                             pending_command_id_, cmd_name,
                                             pending_kind_ == PK_SET_SAMPLING,
                                             pending_interval_);
    tx_seq_++;
    if (flen == 0 || !send_uart_) {
        timeout_now(now);
        return;
    }
    send_uart_(uart_ctx_, frame, flen);
    attempt_++;
    attempt_deadline_ = now + GW_CMD_ATTEMPT_WAIT_MS;
    if (log_) {
        char line[96];
        snprintf(line, sizeof(line), "[cmd] forward '%s' attempt %u/%u",
                 pending_command_id_, (unsigned)attempt_,
                 (unsigned)GW_CMD_MAX_ATTEMPTS);
        log_(log_ctx_, line);
    }
}

} // namespace gw
