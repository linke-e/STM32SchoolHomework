// debug_crash7.cpp — 复现 cmd_cli 在 INFO 完成路径的崩溃（临时调试件）
#include "../src/core/payload_codec.h"
#include "../src/core/envelope.h"
#include "../src/core/command_router.h"
#include "../src/core/outbound_queue.h"
#include "../src/core/gateway_state.h"
#include "../include/gw_config.h"
#include <stdio.h>
#include <string.h>

using namespace gw;

static OutboundQueue q;
static PayloadCodec codec;
static GatewayStats stats;
static CommandRouter router;

static void fwd(void*, const uint8_t*, uint16_t) { printf("  [fwd]\n"); }
static void rlog(void*, const char* line) { printf("  [log] %s\n", line); }
static int64_t ts() { return 1795750000000LL; }
static uint32_t up = 100;
static uint32_t uptime() { return ++up; }
static void msgid(char* out) { static long c = 0; snprintf(out, 37, "mid-%06ld", ++c); }

static const char CANONICAL_DI_JSON[] =
    "{\"device_id\":\"stm32_001\",\"device_model\":\"STM32F103C8T6\","
    "\"firmware_version\":\"1.0.0\",\"protocol_version\":\"1.0\","
    "\"capabilities\":{\"sampling_interval_min_ms\":2000,"
    "\"sampling_interval_max_ms\":3600000,\"sampling_interval_default_ms\":5000},"
    "\"sensors\":[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\"}]}";

int main() {
    setvbuf(stdout, NULL, _IONBF, 0);
    router.begin(fwd, 0, &q, rlog, 0, msgid, ts, uptime, &codec, &stats, "stm32_001");

    // 1) submit get_device_info（经与产品一致的八步入口）
    const char* env1 =
        "{\"schema_version\":\"1.0\",\"message_id\":\"cm23a\",\"timestamp_utc_ms\":"
        "1795750000000,\"command_id\":\"cmd-023\",\"device_id\":\"stm32_001\","
        "\"type\":\"command\",\"command\":\"get_device_info\",\"parameters\":{}}";
    printf("step1: validate_mqtt_command\n");
    CommandValidation cv;
    bool ok = validate_mqtt_command("iot/v1/devices/stm32_001/command",
                                    (const uint8_t*)env1, (uint16_t)strlen(env1),
                                    "stm32_001", &cv);
    printf("  ok=%d outcome=%d\n", ok, (int)cv.outcome);
    printf("step2: submit\n");
    router.submit(cv, (const uint8_t*)env1, (uint16_t)strlen(env1), 0);
    printf("  done, busy=%d qcount=%u\n", (int)router.busy(), q.count());

    printf("step3: codec.validate DEVICE_INFO\n");
    ok = codec.validate(MSG_DEVICE_INFO, (const uint8_t*)CANONICAL_DI_JSON,
                        (uint16_t)strlen(CANONICAL_DI_JSON));
    printf("  valid=%d warn=%u\n", ok, codec.last.warn_count);

    printf("step4: on_uart_frame DEVICE_INFO\n");
    router.on_uart_frame(MSG_DEVICE_INFO, (const uint8_t*)CANONICAL_DI_JSON,
                         (uint16_t)strlen(CANONICAL_DI_JSON), 100);
    printf("  done, busy=%d qcount=%u\n", (int)router.busy(), q.count());

    printf("step5: inspect head payload\n");
    const OutboundQueue::Entry* e = q.head();
    if (e) {
        printf("  len=%u\n  %.200s...\n", e->len, e->payload);
        q.pop_head();
    }
    printf("step6: duplicate submit (republish_cached path)\n");
    router.submit(cv, (const uint8_t*)env1, (uint16_t)strlen(env1), 10000);
    printf("  done, qcount=%u\n", q.count());
    e = q.head();
    if (e) {
        printf("  len=%u\n  %.200s...\n", e->len, e->payload);
        q.pop_head();
    }
    printf("ALL STEPS COMPLETED\n");
    return 0;
}
