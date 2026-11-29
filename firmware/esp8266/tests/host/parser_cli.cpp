// ============================================================================
// parser_cli.cpp — TV 向量适配器宿主端（stdin/stdout 协议）。
//
// 输入行协议（ASCII）：
//   CONFIG VALIDATE <0|1>      关/开 payload 校验（TV-FRAME-008 用）
//   T <ms>                     设置当前时间
//   F <hex bytes...>           按当前时间喂入字节块
//   RING <capacity>            创建接收环（容量）
//   RINGPUSH <hex bytes...>    推入环（满则丢最旧，计溢出事件/丢字节数）
//   RINGDRAIN                  将环内字节一次性喂入解析器（用当前时间）
//   END                        结束：输出计数器
// 输出行：
//   EV <event-name> [type seq]     事件（与判据事件类别同名）
//   CNT <crc> <len> <unk> <drop> <bo>
//   RINGOVF <events> ; RINGLOST <bytes>
// ============================================================================
#include "../../src/core/frame_parser.h"
#include "../../src/core/payload_codec.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

using namespace gw;

static PayloadCodec g_codec;
static bool g_validate = true;
static uint32_t g_now = 0;
static long g_ring_ovf = 0;
static long g_ring_lost = 0;

static bool cli_validate(uint8_t type, const uint8_t* payload, uint16_t len) {
    if (!g_validate) return true;
    return g_codec.validate(type, payload, len);
}

static void on_event(void* /*ctx*/, const FrameEvent& ev) {
    if (ev.kind == EV_FRAME)
        printf("EV frame %u %u\n", (unsigned)ev.message_type, (unsigned)ev.sequence);
    else
        printf("EV %s\n", frame_event_name(ev.kind));
}

// ---- 简易接收环（镜像判据 RxRing 模型：满则丢最旧；每次溢出 push 计 1）----
static uint8_t g_ring[4096];
static int g_ring_len = 0;
static int g_ring_cap = 1024;

static void ring_push(const uint8_t* bytes, int n) {
    bool overflowed = false;
    for (int i = 0; i < n; ++i) {
        if (g_ring_len >= g_ring_cap) {
            memmove(g_ring, g_ring + 1, (size_t)(g_ring_len - 1));
            g_ring_len--;
            g_ring_lost++;
            overflowed = true;
        }
        g_ring[g_ring_len++] = bytes[i];
    }
    if (overflowed) g_ring_ovf++;
}

int main() {
    static FrameParser parser;
    parser.begin(on_event, 0, cli_validate);
    char line[4096];
    while (fgets(line, sizeof(line), stdin)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (n == 0) continue;
        if (!strncmp(line, "RESET", 5)) {
            // 判据语义：每条向量在全新解析器上执行（计数器与状态机复位）
            parser = FrameParser();
            parser.begin(on_event, 0, cli_validate);
            g_now = 0;
            g_ring_len = 0;
            g_ring_ovf = 0;
            g_ring_lost = 0;
            g_ring_cap = 1024;
            g_validate = true;
            printf("RESETOK\n");
            fflush(stdout);
        } else if (!strncmp(line, "CONFIG VALIDATE ", 16)) {
            g_validate = atoi(line + 16) != 0;
        } else if (!strncmp(line, "T ", 2)) {
            g_now = (uint32_t)strtoul(line + 2, 0, 10);
        } else if (!strncmp(line, "RING ", 5)) {
            g_ring_cap = atoi(line + 5);
            g_ring_len = 0;
        } else if (!strncmp(line, "RINGPUSH ", 9)) {
            uint8_t buf[2048];
            int cnt = 0;
            const char* p = line + 9;
            while (*p && cnt < (int)sizeof(buf)) {
                while (*p == ' ') ++p;
                if (!*p) break;
                char tmp[3] = {p[0], p[1], 0};
                buf[cnt++] = (uint8_t)strtoul(tmp, 0, 16);
                p += 2;
            }
            ring_push(buf, cnt);
        } else if (!strncmp(line, "RINGDRAIN", 9)) {
            parser.feed(g_ring, (uint16_t)g_ring_len, g_now);
            g_ring_len = 0;
        } else if (!strncmp(line, "F ", 2)) {
            uint8_t buf[2048];
            int cnt = 0;
            const char* p = line + 2;
            while (*p && cnt < (int)sizeof(buf)) {
                while (*p == ' ') ++p;
                if (!*p) break;
                char tmp[3] = {p[0], p[1], 0};
                buf[cnt++] = (uint8_t)strtoul(tmp, 0, 16);
                p += 2;
            }
            parser.feed(buf, (uint16_t)cnt, g_now);
        } else if (!strncmp(line, "CNTQ", 4)) {
            // 两相位向量（TV-FRAME-024）中途读取计数器，不结束进程
            const UartCounters& c = parser.counters();
            printf("CNT %lu %lu %lu %lu %lu\n", (unsigned long)c.crc_errors,
                   (unsigned long)c.length_errors, (unsigned long)c.unknown_type,
                   (unsigned long)c.dropped_frames, (unsigned long)c.buffer_overflow);
            fflush(stdout);
        } else if (!strncmp(line, "END", 3)) {
            const UartCounters& c = parser.counters();
            printf("CNT %lu %lu %lu %lu %lu\n", (unsigned long)c.crc_errors,
                   (unsigned long)c.length_errors, (unsigned long)c.unknown_type,
                   (unsigned long)c.dropped_frames, (unsigned long)c.buffer_overflow);
            printf("RINGOVF %ld\n", g_ring_ovf);
            printf("RINGLOST %ld\n", g_ring_lost);
            fflush(stdout);
        }
    }
    return 0;
}
