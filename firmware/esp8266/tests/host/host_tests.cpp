// ============================================================================
// host_tests.cpp — 宿主单元测试（SIMULATED；MSVC 编译同一份产品 core 代码）。
//
// 覆盖：TV-CRC 全组（字面值来自 tests/vectors/TV-CRC/tv-crc.json）、v1.2 重同步
// 场景（REVIEW_T05-001 §6 TV-FRAME-021～024 预期）、整数字面量/位宽规则、
// 六类 payload 校验（v1.2 语义）、envelope 金样、command 八步校验、命令管线
// （闸门/串行/幂等/时序 4200 ms/查询关联）、事件限频边界、心跳看门狗边界、
// 队列满载策略（ADR-0004）、错帧率滚动窗口。
// ============================================================================
#include "../../src/core/crc16.h"
#include "../../src/core/frame_parser.h"
#include "../../src/core/payload_codec.h"
#include "../../src/core/envelope.h"
#include "../../src/core/command_router.h"
#include "../../src/core/event_bus.h"
#include "../../src/core/heartbeat_monitor.h"
#include "../../src/core/outbound_queue.h"
#include "../../src/core/gateway_state.h"
#include "../../src/core/mqtt_plan.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

using namespace gw;

static int g_pass = 0, g_fail = 0;
static const char* g_cur_section = "";

static void section(const char* name) { g_cur_section = name; }

static void check(bool ok, const char* what) {
    if (ok) {
        g_pass++;
    } else {
        g_fail++;
        printf("FAIL [%s] %s\n", g_cur_section, what);
    }
}

static void check_eq(long got, long want, const char* what) {
    if (got == want) g_pass++;
    else {
        g_fail++;
        printf("FAIL [%s] %s: got %ld want %ld\n", g_cur_section, what, got, want);
    }
}

static void check_str(const char* got, const char* want, const char* what) {
    if (!strcmp(got, want)) g_pass++;
    else {
        g_fail++;
        printf("FAIL [%s] %s:\n  got  %s\n  want %s\n", g_cur_section, what, got, want);
    }
}

// ---- 帧构造工具（测试专用）-------------------------------------------------
static uint16_t build_frame(uint8_t* out, uint8_t type, uint16_t seq,
                            const char* payload, uint16_t plen, uint8_t version = 1,
                            const uint8_t* crc_override = 0) {
    uint16_t flen = (uint16_t)(9 + plen + 2);
    out[0] = 0xAA; out[1] = 0x55;
    out[2] = version; out[3] = type; out[4] = 0;
    out[5] = (uint8_t)(seq & 0xFF); out[6] = (uint8_t)(seq >> 8);
    out[7] = (uint8_t)(plen & 0xFF); out[8] = (uint8_t)(plen >> 8);
    memcpy(out + 9, payload, plen);
    if (crc_override) {
        out[9 + plen] = crc_override[0];
        out[9 + plen + 1] = crc_override[1];
    } else {
        uint16_t crc = crc16_modbus(out + 2, (uint16_t)(7 + plen));
        out[9 + plen] = (uint8_t)(crc & 0xFF);
        out[9 + plen + 1] = (uint8_t)((crc >> 8) & 0xFF);
    }
    return flen;
}

// 解析器事件收集器
struct EventLog {
    FrameEvent events[64];
    int n;
    void reset() { n = 0; }
};
static EventLog g_log;

static void log_events(void* /*ctx*/, const FrameEvent& ev) {
    if (g_log.n < 64) g_log.events[g_log.n++] = ev;
}

static bool validate_bridge(uint8_t type, const uint8_t* p, uint16_t n) {
    static PayloadCodec codec;
    return codec.validate(type, p, n);
}

static uint16_t feed_frame(FrameParser& p, uint8_t type, uint16_t seq,
                           const char* payload, uint32_t at_ms,
                           uint8_t version = 1, const uint8_t* crc_override = 0) {
    static uint8_t buf[600];
    uint16_t flen = build_frame(buf, type, seq, payload, (uint16_t)strlen(payload),
                                version, crc_override);
    g_log.reset();
    p.feed(buf, flen, at_ms);
    return flen;
}

static const char HB_PAYLOAD[] = "{\"device_id\":\"stm32_001\",\"uptime_ms\":123}";
static const char TEL_PAYLOAD[] =
    "{\"device_id\":\"stm32_001\",\"sequence\":1001,\"uptime_ms\":1234567,"
    "\"sensors\":[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\","
    "\"status\":\"ok\",\"values\":{\"temperature_c\":25.6,\"humidity_rh\":62.3}}]}";

// ---- CRC（TV-CRC 全组）------------------------------------------------------
static void test_crc() {
    section("TV-CRC");
    check(crc16_self_test(), "self-test (TV-CRC-001 + empty + dual impl)");

    check_eq(crc16_modbus_bitwise((const uint8_t*)"123456789", 9), 0x4B37, "TV-CRC-001 bitwise");
    check_eq(crc16_modbus_table((const uint8_t*)"123456789", 9), 0x4B37, "TV-CRC-001 table");
    check_eq(crc16_modbus_table(0, 0), 0xFFFF, "TV-CRC-002 empty");
    const uint8_t b0 = 0x00, b1 = 0x01;
    check_eq(crc16_modbus_table(&b0, 1), 0x40BF, "TV-CRC-003 byte 0x00");
    check_eq(crc16_modbus_table(&b1, 1), 0x807E, "TV-CRC-004 byte 0x01");

    // TV-CRC-005：帧范围（字面帧来自向量）
    const uint8_t frame5[] = {
        0xAA, 0x55, 0x01, 0x01, 0x00, 0xE9, 0x03, 0x19, 0x00,
        '{', '"', 'd', 'e', 'v', 'i', 'c', 'e', '_', 'i', 'd', '"', ':',
        '"', 's', 't', 'm', '3', '2', '_', '0', '0', '1', '"', '}',
        0x8B, 0x20};
    uint16_t crc_scope = crc16_modbus(frame5 + 2, (uint16_t)(7 + 25));
    check_eq(crc_scope, 0x208B, "TV-CRC-005 scope version..payload");
    check_eq(frame5[9 + 25], 0x8B, "TV-CRC-005/006 wire LSB first");
    check_eq(frame5[9 + 25 + 1], 0x20, "TV-CRC-006 wire MSB second");
    // 错误范围（含 SOF）必须不同
    uint8_t tmp[64];
    memcpy(tmp, frame5, sizeof(frame5));
    uint16_t crc_wrong = crc16_modbus(tmp, (uint16_t)(2 + 7 + 25));
    check(crc_wrong != crc_scope, "TV-CRC-005 wrong-scope differs");
    check(crc_wrong == 0x45AF, "TV-CRC-005 wrong-scope literal 0x45AF");

    // TV-CRC-007：LCG 512 字节双实现等价
    uint8_t lcg[512];
    uint32_t x = 1;
    for (int i = 0; i < 512; ++i) {
        lcg[i] = (uint8_t)(x % 256);
        x = (13 * x + 7) % 251;
    }
    check_eq(crc16_modbus_bitwise(lcg, 512), (long)crc16_modbus_table(lcg, 512),
             "TV-CRC-007 dual impl equal");

    // TV-CRC-008：512 B payload 满帧
    char p512[513];
    int n = snprintf(p512, sizeof(p512),
                     "{\"device_id\":\"stm32_001\",\"sequence\":1001,"
                     "\"uptime_ms\":1234567,\"sensors\":[{\"sensor_id\":\"sensor_001\","
                     "\"sensor_type\":\"DHT22\",\"status\":\"ok\",\"values\":"
                     "{\"temperature_c\":25.6,\"humidity_rh\":62.3}}],\"pad\":\"");
    for (int i = 0; i < 316; ++i) p512[n++] = 'x';
    p512[n++] = '"'; p512[n++] = '}'; p512[n] = 0;
    check_eq(n, 512, "TV-CRC-008 payload length 512");
    // 经判据字面 CRC：0x4BC6（LSB C6 4B）
    uint8_t f523[600];
    uint16_t flen = build_frame(f523, MSG_TELEMETRY, 0, p512, 512);
    check_eq(flen, 523, "TV-CRC-008 frame length 523");
    // 用字面 CRC 喂入并解码
    {
        FrameParser p;
        p.begin(log_events, 0, validate_bridge);
        uint8_t crc_lit[2] = {0xC6, 0x4B};
        uint16_t flen2 = build_frame(f523, MSG_TELEMETRY, 0, p512, 512, 1, crc_lit);
        (void)flen2;
        g_log.reset();
        p.feed(f523, 523, 0);
        check_eq(g_log.n, 1, "TV-CRC-008 decoded 1 frame");
        check_eq((long)p.counters().crc_errors, 0, "TV-CRC-008 counters zero (crc)");
    }
}

// ---- v1.2 重同步场景（TV-FRAME-021～024 预期）------------------------------
static void test_resync_v12() {
    section("TV-FRAME-v12-resync");
    FrameParser p;
    p.begin(log_events, 0, validate_bridge);

    // 021：假 SOF ×1 紧邻真实帧 → ['crc_error','frame']，crc_errors=1
    {
        uint8_t real[600];
        uint16_t rlen = build_frame(real, MSG_HEARTBEAT, 7, HB_PAYLOAD,
                                    (uint16_t)strlen(HB_PAYLOAD));
        uint8_t stream[700];
        stream[0] = 0xAA; stream[1] = 0x55;
        memcpy(stream + 2, real, rlen);
        g_log.reset();
        p.feed(stream, (uint16_t)(rlen + 2), 0);
        check_eq(g_log.n, 2, "TV-FRAME-021 events count");
        check(g_log.n >= 2 && g_log.events[0].kind == EV_CRC_ERROR, "TV-FRAME-021 ev[0]=crc_error");
        check(g_log.n >= 2 && g_log.events[1].kind == EV_FRAME &&
                  g_log.events[1].sequence == 7 && g_log.events[1].message_type == MSG_HEARTBEAT,
              "TV-FRAME-021 ev[1]=frame(hb seq7)");
        check_eq((long)p.counters().crc_errors, 1, "TV-FRAME-021 crc_errors=1");
        check_eq((long)p.counters().dropped_frames, 0, "TV-FRAME-021 dropped=0");
    }
    p.counters().reset();

    // 022：假 SOF ×2 → ['crc_error','crc_error','frame']，crc_errors=2
    {
        uint8_t real[600];
        uint16_t rlen = build_frame(real, MSG_HEARTBEAT, 7, HB_PAYLOAD,
                                    (uint16_t)strlen(HB_PAYLOAD));
        uint8_t stream[700];
        stream[0] = 0xAA; stream[1] = 0x55; stream[2] = 0xAA; stream[3] = 0x55;
        memcpy(stream + 4, real, rlen);
        g_log.reset();
        p.feed(stream, (uint16_t)(rlen + 4), 0);
        check_eq(g_log.n, 3, "TV-FRAME-022 events count");
        check(g_log.events[0].kind == EV_CRC_ERROR && g_log.events[1].kind == EV_CRC_ERROR,
              "TV-FRAME-022 two crc_error");
        check(g_log.events[2].kind == EV_FRAME && g_log.events[2].sequence == 7,
              "TV-FRAME-022 ev[2]=frame");
        check_eq((long)p.counters().crc_errors, 2, "TV-FRAME-022 crc_errors=2");
    }
    p.counters().reset();

    // 023：RX overrun 模拟（TELEMETRY 中段丢 6 字节 @cut=40）+ HEARTBEAT
    //     → ['crc_error','frame']，后继帧帧头 seq 正确
    {
        uint8_t A[600], B[600], stream[1400];
        uint16_t alen = build_frame(A, MSG_TELEMETRY, 10, TEL_PAYLOAD,
                                    (uint16_t)strlen(TEL_PAYLOAD));
        uint16_t blen = build_frame(B, MSG_HEARTBEAT, 11, HB_PAYLOAD,
                                    (uint16_t)strlen(HB_PAYLOAD));
        int k = 0;
        memcpy(stream + k, A, 40); k += 40;
        memcpy(stream + k, A + 46, (size_t)(alen - 46)); k += alen - 46;
        memcpy(stream + k, B, blen); k += blen;
        g_log.reset();
        p.feed(stream, (uint16_t)k, 0);
        check_eq(g_log.n, 2, "TV-FRAME-023 events count");
        check(g_log.events[0].kind == EV_CRC_ERROR, "TV-FRAME-023 ev[0]=crc_error");
        check(g_log.events[1].kind == EV_FRAME && g_log.events[1].sequence == 11 &&
                  g_log.events[1].message_type == MSG_HEARTBEAT,
              "TV-FRAME-023 recovered frame seq=11");
        check_eq((long)p.counters().crc_errors, 1, "TV-FRAME-023 crc_errors=1");
    }
    p.counters().reset();

    // 024：AA55×40 洪泛 + 真实帧 @t=0 → 无 frame（length_error 为主）；新帧
    // @t=60000 → ['timeout_drop','frame']，dropped_frames=1
    {
        uint8_t stream[1200];
        int k = 0;
        for (int i = 0; i < 40; ++i) { stream[k++] = 0xAA; stream[k++] = 0x55; }
        uint8_t real[600];
        uint16_t rlen = build_frame(real, MSG_HEARTBEAT, 7, HB_PAYLOAD,
                                    (uint16_t)strlen(HB_PAYLOAD));
        memcpy(stream + k, real, rlen); k += rlen;
        g_log.reset();
        p.feed(stream, (uint16_t)k, 0);
        int len_err_first = (int)p.counters().length_errors;
        bool has_frame = false;
        for (int i = 0; i < g_log.n; ++i)
            if (g_log.events[i].kind == EV_FRAME) has_frame = true;
        check(!has_frame, "TV-FRAME-024 first feed: no frame");
        check(len_err_first > 0, "TV-FRAME-024 length_errors occur");
        printf("  [info] TV-FRAME-024 first-feed length_errors=%d (judgement: >0, reference 37)\n",
               len_err_first);
        g_log.reset();
        p.feed(real, rlen, 60000);
        check_eq(g_log.n, 2, "TV-FRAME-024 second feed events");
        check(g_log.events[0].kind == EV_TIMEOUT_DROP, "TV-FRAME-024 ev[0]=timeout_drop");
        check(g_log.events[1].kind == EV_FRAME && g_log.events[1].sequence == 7,
              "TV-FRAME-024 ev[1]=frame");
        check_eq((long)p.counters().dropped_frames, 1, "TV-FRAME-024 dropped=1");
    }
    p.counters().reset();

    // 超时边界（TV-FRAME-014/015 语义）：恰 100 ms 不触发；100.01 ms 触发
    {
        FrameParser q;
        q.begin(log_events, 0, validate_bridge);
        static uint8_t fbuf[600];
        uint16_t flen = build_frame(fbuf, MSG_HEARTBEAT, 8, HB_PAYLOAD,
                                    (uint16_t)strlen(HB_PAYLOAD));
        g_log.reset();
        q.feed(fbuf, 10, 0);
        q.feed(fbuf + 10, (uint16_t)(flen - 10), 100);
        check_eq(g_log.n, 1, "timeout 100ms exact: no drop");
        check_eq((long)q.counters().dropped_frames, 0, "timeout 100ms exact counter");
        FrameParser r;
        r.begin(log_events, 0, validate_bridge);
        g_log.reset();
        r.feed(fbuf, 10, 0);
        r.feed(fbuf + 10, (uint16_t)(flen - 10), 101);
        check(g_log.n >= 1 && g_log.events[0].kind == EV_TIMEOUT_DROP,
              "timeout 101ms: drop");
    }
}


#include "host_tests_part2.inc"
#include "host_tests_part3.inc"

int main() {
    setvbuf(stdout, NULL, _IONBF, 0); // 崩溃时保留已输出内容（调试用）
    test_crc();
    test_resync_v12();
    test_scanner();
    test_payload_validate();
    test_envelope_golden();
    test_command_validation();
    test_command_pipeline();
    test_command_completion();
    test_event_bus_and_watchdog();
    test_error_window();
    test_queue_policy();
    test_mqtt_plan();
    printf("\n==== host tests: PASS=%d FAIL=%d ====\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
