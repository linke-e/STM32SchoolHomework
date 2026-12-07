// ============================================================================
// cmd_cli.cpp — TV-CMD 适配器宿主端（驱动 CommandRouter 产品代码）。
//
// 行协议（全部单行输出；payload 以 hex 传输，规避 CR-T02-3 类注入）：
//   RESET self=<dev>            重建路由器/队列/编解码器/统计
//   MID <id>                    设置一次性 message_id（下一次 msgid 生成返回它）
//   CMD <topic> <hex-envelope>  八步校验 + §7.4 submit；输出 OBS 行
//   RESP <hex>                  UART RESPONSE（codec 校验 + on_uart_frame）；OBS
//   INFO <hex>                  UART DEVICE_INFO 帧；OBS
//   SSTAT <hex>                 UART SENSOR_STATUS 帧；OBS
//   TICK <ms>                   router.tick(t)；OBS
//   POP                         弹出队首 → 输出 hex 行（无条目输出 "-"）
//   PAIR <result> <code>        → "PAIRRES <0|1>"（result↔码类别，MQTT 层）
//   CACHED <command_id>         → "CACHEDRES <0|1>"
//   CONSTS                      → "CONST k=v ..."（冻结常量）
// OBS 行：OBS fwd=<n> busy=<b> qcount=<n> busydrop=<n> unmatched=<n>
// ============================================================================
#include "../../src/core/crc16.h"
#include "../../src/core/payload_codec.h"
#include "../../src/core/envelope.h"
#include "../../src/core/command_router.h"
#include "../../src/core/outbound_queue.h"
#include "../../src/core/gateway_state.h"
#include "../../include/gw_config.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

using namespace gw;

static OutboundQueue g_q;
static PayloadCodec g_codec;
static GatewayStats g_stats;
static CommandRouter g_router;
static char g_self[36];

static int g_fwd = 0;
static char g_oneshot_mid[65];
static bool g_has_oneshot = false;
static long g_mid_counter = 0;

// 按命令的转发计数（TV-CMD-023 `<cid>_forwarded_count` 断言用）
struct FwdEntry {
    char cid[33];
    int n;
};
static FwdEntry g_fwd_map[32];
static int g_fwd_map_n = 0;

static void fwd_capture(void* /*ctx*/, const uint8_t* frame, uint16_t len) {
    g_fwd++;
    // 从 UART COMMAND 帧 payload 提取 command_id（"command_id":"..."）
    if (len < 11) return;
    uint16_t plen = (uint16_t)(frame[7] | ((uint16_t)frame[8] << 8));
    const char* payload = (const char*)frame + 9;
    if ((uint16_t)(plen + 9) > len) return;
    static const char KEY[] = "\"command_id\":\"";
    const char* p = strstr(payload, KEY);
    if (!p || (uint16_t)(p - payload) > plen) return;
    p += strlen(KEY);
    char cid[33];
    int k = 0;
    while (*p && *p != '"' && k < 32) cid[k++] = *p++;
    cid[k] = 0;
    for (int i = 0; i < g_fwd_map_n; ++i) {
        if (!strcmp(g_fwd_map[i].cid, cid)) {
            g_fwd_map[i].n++;
            return;
        }
    }
    if (g_fwd_map_n < 16) {
        strncpy(g_fwd_map[g_fwd_map_n].cid, cid, 32);
        g_fwd_map[g_fwd_map_n].cid[32] = 0;
        g_fwd_map[g_fwd_map_n].n = 1;
        g_fwd_map_n++;
    }
}
static void router_log_capture(void* /*ctx*/, const char* /*line*/) {}

static int64_t ts_fixed() { return 1795750000000LL; }
static uint32_t g_up = 100;
static uint32_t uptime_walk() { return ++g_up; }
static void msgid_gen(char* out) {
    // CR-T02-7 整改中修复的测试工具缺陷：one-shot 注入原为
    // strncpy(out, src, 64)——调用方缓冲为 char[37]，越界 28 字节触发宿主
    // /GS cookie（0xC0000409）。与 ESP cont_check 同型问题的宿主版。
    // 判据向量的一性次 id 均为短 id，界内；仍按缓冲上限裁剪。
    if (g_has_oneshot) {
        strncpy(out, g_oneshot_mid, 36);
        out[36] = 0;
        g_has_oneshot = false;
        return;
    }
    snprintf(out, 37, "mid-%06ld", ++g_mid_counter);
}

static bool validate_bridge(uint8_t type, const uint8_t* p, uint16_t n) {
    return g_codec.validate(type, p, n);
}

static void hex_decode(const char* p, uint8_t* out, uint16_t cap, uint16_t* n) {
    int cnt = 0;
    while (*p && cnt < cap) {
        while (*p == ' ') ++p;
        if (!*p) break;
        char tmp[3] = {p[0], p[1], 0};
        out[cnt++] = (uint8_t)strtoul(tmp, 0, 16);
        p += 2;
    }
    *n = (uint16_t)cnt;
}

static void emit_obs() {
    printf("OBS fwd=%d busy=%d qcount=%u busydrop=%lu unmatched=%lu\n", g_fwd,
           (int)(g_router.busy() ? 1 : 0), (unsigned)g_q.count(),
           (unsigned long)g_stats.commands_discarded_busy,
           (unsigned long)g_stats.commands_unmatched_response);
}

static void router_reset(const char* self) {
    strncpy(g_self, self, sizeof(g_self) - 1);
    g_self[sizeof(g_self) - 1] = 0;
    g_q.reset();
    g_stats.reset();
    g_fwd = 0;
    g_fwd_map_n = 0; // 跨向量状态必须清零（全量复跑同一进程）
    g_mid_counter = 0;
    g_has_oneshot = false;
    g_up = 100;
    g_router.begin(fwd_capture, 0, &g_q, router_log_capture, 0, msgid_gen, ts_fixed,
                   uptime_walk, &g_codec, &g_stats, g_self);
}

// 经与产品一致的入口路径处理 command：validate_mqtt_command + submit
static void do_cmd(const char* topic, const uint8_t* payload, uint16_t len) {
    CommandValidation cv;
    bool proceed = validate_mqtt_command(topic, payload, len, g_self, &cv);
    if (!proceed && cv.outcome == CommandValidation::CV_DISCARD) {
        g_stats.commands_discarded_validation++;
        emit_obs();
        return;
    }
    g_router.submit(cv, payload, len, 0);
    emit_obs();
}

static void on_uart(uint8_t type, const uint8_t* payload, uint16_t len) {
    if (!g_codec.validate(type, payload, len)) {
        fprintf(stderr, "[on_uart] validate FAIL\n");
        emit_obs();
        return;
    }
    fprintf(stderr, "[on_uart] validate ok, dispatch\n");
    g_router.on_uart_frame(type, payload, len, 0);
    fprintf(stderr, "[on_uart] dispatch done\n");
    emit_obs();
}

int main() {
    setvbuf(stdout, NULL, _IONBF, 0);
    char line[8192];
    while (fgets(line, sizeof(line), stdin)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (n == 0 || line[0] == '#') continue;
        if (!strncmp(line, "RESET self=", 11)) {
            router_reset(line + 11);
            printf("RESETOK\n");
        } else if (!strncmp(line, "MID ", 4)) {
            strncpy(g_oneshot_mid, line + 4, sizeof(g_oneshot_mid) - 1);
            g_oneshot_mid[sizeof(g_oneshot_mid) - 1] = 0;
            g_has_oneshot = true;
            printf("MIDOK\n");
        } else if (!strncmp(line, "CMD ", 4)) {
            char* sp = strchr(line + 4, ' ');
            if (!sp) { printf("ERR bad cmd\n"); continue; }
            *sp = 0;
            uint8_t buf[2048];
            uint16_t blen = 0;
            hex_decode(sp + 1, buf, sizeof(buf), &blen);
            do_cmd(line + 4, buf, blen);
        } else if (!strncmp(line, "RESP ", 5)) {
            uint8_t buf[2048];
            uint16_t blen = 0;
            hex_decode(line + 5, buf, sizeof(buf), &blen);
            on_uart(MSG_RESPONSE, buf, blen);
        } else if (!strncmp(line, "INFO ", 5)) {
            uint8_t buf[2048];
            uint16_t blen = 0;
            hex_decode(line + 5, buf, sizeof(buf), &blen);
            on_uart(MSG_DEVICE_INFO, buf, blen);
        } else if (!strncmp(line, "SSTAT ", 6)) {
            uint8_t buf[2048];
            uint16_t blen = 0;
            hex_decode(line + 6, buf, sizeof(buf), &blen);
            on_uart(MSG_SENSOR_STATUS, buf, blen);
        } else if (!strncmp(line, "TICK ", 5)) {
            uint32_t t = (uint32_t)strtoul(line + 5, 0, 10);
            g_router.tick(t);
            emit_obs();
        } else if (!strcmp(line, "POP")) {
            const OutboundQueue::Entry* e = g_q.head();
            if (!e) {
                printf("POP -\n");
            } else {
                printf("POP ");
                for (uint16_t i = 0; i < e->len; ++i)
                    printf("%02X", (unsigned)(uint8_t)e->payload[i]);
                printf("\n");
                g_q.pop_head();
            }
            fflush(stdout);
        } else if (!strcmp(line, "FWDS")) {
            printf("FWDS");
            for (int i = 0; i < g_fwd_map_n; ++i)
                printf(" %s=%d", g_fwd_map[i].cid, g_fwd_map[i].n);
            printf("\n");
        } else if (!strcmp(line, "CACHESIZE")) {
            printf("CACHESIZE %u\n", (unsigned)g_router.cache_size());
        } else if (!strncmp(line, "PAIR ", 5)) {
            char result_s[16];
            int code = 0;
            sscanf(line + 5, "%15s %d", result_s, &code);
            ResultEnum r;
            bool known = true;
            if (!strcmp(result_s, "success")) r = RES_SUCCESS;
            else if (!strcmp(result_s, "rejected")) r = RES_REJECTED;
            else if (!strcmp(result_s, "error")) r = RES_ERROR;
            else if (!strcmp(result_s, "timeout")) r = RES_TIMEOUT;
            else known = false;
            printf("PAIRRES %d\n",
                   (known && result_code_pair_ok(r, code, true)) ? 1 : 0);
        } else if (!strncmp(line, "CACHED ", 7)) {
            printf("CACHEDRES %d\n", g_router.cache_contains(line + 7) ? 1 : 0);
        } else if (!strcmp(line, "CONSTS")) {
            printf("CONST attempt_wait=%lu resend_gap=%lu max_attempts=%u "
                   "interval_min=%ld interval_max=%ld\n",
                   (unsigned long)GW_CMD_ATTEMPT_WAIT_MS,
                   (unsigned long)GW_CMD_RESEND_GAP_MS,
                   (unsigned)GW_CMD_MAX_ATTEMPTS, (long)GW_INTERVAL_MIN_MS,
                   (long)GW_INTERVAL_MAX_MS);
        } else {
            printf("ERR unknown command\n");
        }
    }
    return 0;
}
