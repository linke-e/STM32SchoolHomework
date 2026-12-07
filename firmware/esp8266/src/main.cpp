// ============================================================================
// main.cpp — ESP8266 网关编排层（T-02 / Agent 02）。
//
// 职责拼装：UART ↔ 解析器/编解码/命令路由 ↔ 出站队列 ↔ PubSubClient/EMQX，
// Wi-Fi/MQTT 重连退避、LWT、retained status、NTP 时间、心跳看门狗、错帧率
// 窗口、堆水位闸门。全部非阻塞（AGENTS.md：回调不等待、主循环规律执行）。
//
// 协议依据：UART_PROTOCOL / MQTT_PROTOCOL / DATA_SCHEMA v1.2（冻结基线）；
// 队列策略：docs/decisions/ADR/ADR-0004（Proposed）；内存预算见
// docs/KICKOFF_CONFIRMATION.md §4（R10）。
// ============================================================================
#include <Arduino.h>
#ifdef ESP8266
#include <ESP8266WiFi.h>
#endif

#include "gw_config.h"
#include "core/gw_types.h"
#include "core/crc16.h"
#include "core/frame_parser.h"
#include "core/payload_codec.h"
#include "core/envelope.h"
#include "core/command_router.h"
#include "core/event_bus.h"
#include "core/heartbeat_monitor.h"
#include "core/outbound_queue.h"
#include "core/gateway_state.h"
#include "platform/diag_log.h"
#include "platform/msg_ids.h"
#include "platform/ntp_clock.h"
#include "platform/wifi_manager.h"
#include "platform/mqtt_manager.h"
#include "platform/uart_transport.h"

using namespace gw;

// ---- 全局对象（单线程主循环；静态存储，R10 预算内）------------------------
static PayloadCodec g_codec;
static FrameParser g_parser;
static UartTransport g_uart;
static WifiManager g_wifi;
static OutboundQueue g_txq;
static CommandRouter g_router;
static EventBus g_bus;
static HeartbeatMonitor g_hb;
static GatewayStats g_stats;
static MqttManager g_mqtt;

// ---- 命令收件箱（MQTT 回调 → 主循环；有界，§11）---------------------------
struct CmdMsg {
    char topic[64];
    uint16_t len;
    uint8_t payload[MAX_PAYLOAD + 1];
};
static CmdMsg g_inbox[GW_CMD_INBOX_DEPTH];
static uint8_t g_inbox_head = 0;
static uint8_t g_inbox_count = 0;

// ---- 周期任务上次时刻 ------------------------------------------------------
static uint32_t g_last_sec_ms = 0;
static uint32_t g_last_status_ms = 0;
static uint32_t g_last_heap_ms = 0;
static uint32_t g_last_diag_ms = 0;
static bool g_heap_emergency_prev = false;
static bool g_crc_ok = false;
static uint32_t g_cont_min_free = 0xFFFFFFFFu; // CR-T02-7：遥测链 CONT 栈最小余量
static bool g_gateway_started_published = false;

// ---- 桥接函数（前置声明）--------------------------------------------------
static int64_t ts_bridge();
static uint32_t uptime_bridge();
static void msgid_bridge(char* out);

// ---- 回调桥 ----------------------------------------------------------------
static bool parser_validate_bridge(uint8_t type, const uint8_t* payload, uint16_t len) {
    return g_codec.validate(type, payload, len);
}

static void frame_dispatch(const FrameEvent& ev) {
    uint32_t now = millis();
    if (ev.kind != EV_FRAME) {
        char line[96];
        snprintf(line, sizeof(line), "[uart] %s", frame_event_name(ev.kind));
        logport::line(line);
        return;
    }
    switch (ev.message_type) {
        case MSG_TELEMETRY: {
            // 槽内直拼装（零拷贝）：槽缓冲 = [envelope 前缀（open + ,"data":）]
            // [data 原样透传]['}']
#ifdef ESP8266
            {
                // CR-T02-7 验收观测：遥测转发链（本 CR 崩溃点）最深处的
                // CONT 栈余量，运行最小值入 60s 诊断行
                uint32_t fcs = ESP.getFreeContStack();
                if (fcs < g_cont_min_free) g_cont_min_free = fcs;
            }
#endif
            static char mid[37];        // CR-T02-7 降栈深（遥测转发链，单线程）
            static char prefix[288];
            msgid_bridge(mid);
            uint16_t pn = 0;
            if (!build_telemetry_prefix(prefix, sizeof(prefix), &pn, GW_DEVICE_ID,
                                        mid, ts_bridge(), uptime_bridge())) {
                logport::line("[tel] WARNING telemetry envelope build failed");
                return;
            }
            char* slot = g_txq.push_begin(QC_TELEMETRY, now);
            if (!slot) {
                logport::line("[tel] telemetry dropped by queue policy");
                return;
            }
            uint16_t cap_left = (uint16_t)(GW_TXQ_ENTRY_CAP - pn);
            uint16_t dlen = g_codec.build_telemetry_data(
                ev.payload, ev.payload_len, g_codec.tel, slot + pn, cap_left);
            if (dlen == 0 || (uint16_t)(pn + dlen + 1) > GW_TXQ_ENTRY_CAP) {
                g_txq.push_abort();
                logport::line("[tel] WARNING telemetry data rebuild failed/oversize");
                return;
            }
            memcpy(slot, prefix, pn); // 前缀就位（data 已重建在槽内偏移 pn 处）
            slot[pn + dlen] = '}';
            if (g_txq.push_commit((uint16_t)(pn + dlen + 1)))
                g_stats.telemetry_published++;
            return;
        }
        case MSG_HEARTBEAT: {
            bool recovered = false;
            g_hb.on_valid_heartbeat(now, &recovered);
            if (recovered)
                g_bus.publish(EV_TYPE_STM32_HEARTBEAT_RECOVERED,
                              "stm32 heartbeat recovered", now);
            return;
        }
        case MSG_DEVICE_INFO:
        case MSG_SENSOR_STATUS:
        case MSG_RESPONSE:
        case MSG_COMMAND:
            g_router.on_uart_frame(ev.message_type, ev.payload, ev.payload_len, now);
            return;
        default:
            return;
    }
}

static void uart_route_bridge(void* /*ctx*/, const FrameEvent& ev) {
    frame_dispatch(ev);
}

static void router_send_uart_bridge(void* /*ctx*/, const uint8_t* frame, uint16_t len) {
    g_uart.send(frame, len);
}

static void router_log_bridge(void* /*ctx*/, const char* line) {
    logport::line(line);
}

static void bus_publish_bridge(void* /*ctx*/, EventTypeId type, const char* message) {
    const EventRegEntry& reg = event_registry(type);
    // A1（ADR-0004 §11）：成对 recovered 优先置换排队中的 lost 条目（同类置换、
    // 不计丢失）；无排队 lost → 按现行关键类路径入队。
    if (reg.is_recovered) {
        static char mid_a1[37];     // CR-T02-7 降栈深（单线程）
        EventTypeId lost;
        if (event_recovery_reset(type, &lost)) {
            char* slot = g_txq.replace_event_begin((uint8_t)lost);
            if (slot) {
                char* mid = mid_a1;
                msgid_bridge(mid);
                if (build_event_envelope(slot, GW_TXQ_ENTRY_CAP, GW_DEVICE_ID, mid,
                                         ts_bridge(), uptime_bridge(), type,
                                         message) &&
                    g_txq.replace_event_commit((uint16_t)strlen(slot),
                                               (uint8_t)type))
                    return; // 置换成功
                g_txq.replace_event_abort(); // 构造失败 → 回退正常入队
            }
        }
    }
    static char mid[37];        // CR-T02-7 降栈深（事件发布链，单线程）
    static char envelope[512];
    msgid_bridge(mid);
    if (!build_event_envelope(envelope, sizeof(envelope), GW_DEVICE_ID, mid,
                              ts_bridge(), uptime_bridge(), type, message)) {
        logport::line("[evt] WARNING event envelope build failed");
        return;
    }
    g_txq.push(QC_EVENT, envelope, (uint16_t)strlen(envelope), millis(),
               (uint8_t)type); // event_meta：A1 置换定位用
}

static void mqtt_pub_event_bridge(void* /*ctx*/, EventTypeId type, const char* message) {
    g_bus.publish(type, message, millis());
}

static void mqtt_inbox_bridge(void* ctx, const char* topic,
                              const uint8_t* payload, uint16_t len) {
    // §11：回调只做轻量前置与入队；串行闸门在此拦截（busy → 丢弃不响应）
    (void)ctx;
    if (g_router.busy()) {
        g_stats.commands_discarded_busy++;
        logport::line("[mqtt] WARNING command discarded (pipeline busy)");
        return;
    }
    if (g_inbox_count >= GW_CMD_INBOX_DEPTH) {
        g_stats.commands_discarded_busy++;
        logport::line("[mqtt] WARNING command discarded (inbox full)");
        return;
    }
    CmdMsg& m = g_inbox[(uint8_t)((g_inbox_head + g_inbox_count) % GW_CMD_INBOX_DEPTH)];
    strncpy(m.topic, topic, sizeof(m.topic) - 1);
    m.topic[sizeof(m.topic) - 1] = 0;
    m.len = len;
    memcpy(m.payload, payload, len);
    m.payload[len] = 0;
    g_inbox_count++;
}

// ---- 时间/ID 桥 ------------------------------------------------------------
static int64_t ts_bridge() {
    return ntpclock::timestamp_utc_ms();
}
static uint32_t uptime_bridge() {
    return millis(); // uint32 回绕容忍（DATA_SCHEMA §4）
}
static void msgid_bridge(char* out) {
    msgid::generate(out);
}

// CR-T02-7 降栈深：status envelope 构建共享 scratch（连接沿与周期刷新顺序
// 使用，单线程主循环）
static char s_status_mid[37];
static char s_status_payload[512];

// ---- 连接沿处理 ------------------------------------------------------------
static void on_wifi_connected(uint32_t now) {
    g_stats.wifi_reconnects++;
    g_bus.publish(EV_TYPE_WIFI_CONNECTED, "wifi association established", now);
}

static void on_wifi_disconnected(uint32_t now) {
    g_bus.publish(EV_TYPE_WIFI_DISCONNECTED, "wifi association lost", now);
}

static void on_mqtt_connected(uint32_t now) {
    g_stats.mqtt_reconnects++;
    g_bus.publish(EV_TYPE_MQTT_CONNECTED, "broker connection established", now);
    // retained online status：直发，先于队列倾泻（ADR-0004 §3.2）
    char* mid = s_status_mid;
    char* payload = s_status_payload;
    msgid_bridge(mid);
    if (build_status_envelope(payload, sizeof(s_status_payload), GW_DEVICE_ID, mid,
                              ts_bridge(), uptime_bridge(), "online",
                              GW_FIRMWARE_VERSION, g_wifi.rssi_dbm(), true)) {
        if (!g_mqtt.publish_direct(QC_STATUS, payload, (uint16_t)strlen(payload)))
            logport::line("[mqtt] WARNING online status direct publish failed");
    }
    if (!g_gateway_started_published) {
        g_gateway_started_published = true;
        g_bus.publish(EV_TYPE_GATEWAY_STARTED,
                      "esp8266 gateway started, mqtt session established", now);
    }
}

static void on_mqtt_disconnected(uint32_t now) {
    g_bus.publish(EV_TYPE_MQTT_DISCONNECTED, "broker connection lost", now);
}

// ---- 收件箱处理（八步校验 + §7.4 路由）-------------------------------------
static void process_inbox(uint32_t now) {
    while (g_inbox_count > 0) {
        CmdMsg& m = g_inbox[g_inbox_head];
        CommandValidation cv;
        bool proceed =
            validate_mqtt_command(m.topic, m.payload, m.len, GW_DEVICE_ID, &cv);
        if (!proceed && cv.outcome == CommandValidation::CV_DISCARD) {
            g_stats.commands_discarded_validation++;
            if (cv.schema_mismatch) {
                g_stats.schema_mismatches++;
                char msg[112];
                snprintf(msg, sizeof(msg), "command rejected: %s", cv.reason);
                g_bus.publish(EV_TYPE_SCHEMA_MISMATCH, msg, now);
            }
            char line[192];
            snprintf(line, sizeof(line), "[mqtt] WARNING command discarded: %s",
                     cv.reason);
            logport::line(line);
        } else {
            g_router.submit(cv, m.payload, m.len, now);
        }
        g_inbox_head = (uint8_t)((g_inbox_head + 1) % GW_CMD_INBOX_DEPTH);
        g_inbox_count--;
    }
}

// ---- retained status 周期刷新（60 s，可配 10–3600 s，MQTT §1）--------------
static void status_refresh(uint32_t now) {
    if (!g_mqtt.connected()) return;
    if ((uint32_t)(now - g_last_status_ms) < GW_STATUS_PERIOD_MS) return;
    g_last_status_ms = now;
    char* mid = s_status_mid;
    char* payload = s_status_payload;
    msgid_bridge(mid);
    if (build_status_envelope(payload, sizeof(s_status_payload), GW_DEVICE_ID, mid,
                              ts_bridge(), uptime_bridge(), "online",
                              GW_FIRMWARE_VERSION, g_wifi.rssi_dbm(), true)) {
        if (!g_txq.push(QC_STATUS, payload, (uint16_t)strlen(payload), now))
            logport::line("[mqtt] WARNING status refresh dropped");
    }
}

// ---- 堆水位闸门（ADR-0004 §3.3）-------------------------------------------
static void heap_gate(uint32_t now) {
    if ((uint32_t)(now - g_last_heap_ms) < 5000) return;
    g_last_heap_ms = now;
#ifdef ESP8266
    uint32_t free_heap = ESP.getFreeHeap();
#else
    uint32_t free_heap = 1 << 20;
#endif
    bool emergency = free_heap < GW_HEAP_WATERMARK_LOW;
    g_txq.set_heap_emergency(emergency);
    if (emergency != g_heap_emergency_prev) {
        g_heap_emergency_prev = emergency;
        char line[96];
        snprintf(line, sizeof(line), "[heap] %s (free=%lu)",
                 emergency ? "EMERGENCY: telemetry shed enabled" : "recovered",
                 (unsigned long)free_heap);
        logport::line(line);
    }
}

// ---- setup / loop ----------------------------------------------------------
void setup() {
    logport::begin(GW_LOG_UART1_BAUD);
    logport::printf_line("ESP8266 gateway %s (device=%s) fw=%s",
                         GW_HAVE_SECRETS ? "[secrets loaded]"
                                         : "[NO SECRETS - will not connect]",
                         GW_DEVICE_ID, GW_FIRMWARE_VERSION);
    logport::printf_line(
        "buffers: ring=%u staged=%u pending=%u txq=%ux%u cache=%ux%u mqttbuf=%u",
        (unsigned)GW_RING_SIZE, (unsigned)GW_STAGED_CAP, (unsigned)GW_PENDING_SIZE,
        (unsigned)GW_TXQ_DEPTH, (unsigned)GW_TXQ_ENTRY_CAP, (unsigned)GW_CMDCACHE_DEPTH,
        (unsigned)GW_CMDCACHE_DATA_CAP, (unsigned)GW_MQTT_BUF_SIZE);

    g_crc_ok = crc16_self_test(); // TV-CRC-001：验签 0x4B37 + 双实现等价
    logport::printf_line("crc16 self-test (TV-CRC-001): %s", g_crc_ok ? "PASS (0x4B37)"
                                                                       : "FAIL - HALT");
    if (!g_crc_ok) {
        while (true) {
            delay(1000);
            logport::line("[fatal] crc16 self-test failed; firmware halted");
        }
    }

    uint32_t now = millis();
    g_stats.reset();
    g_txq.reset();
    g_codec.begin();
    g_parser.begin(uart_route_bridge, 0, parser_validate_bridge);
    g_uart.begin(GW_UART_BAUD, uart_route_bridge, 0, &g_parser);
    g_hb.begin(now, GW_HEARTBEAT_TIMEOUT_MS);
    g_bus.begin(bus_publish_bridge, 0);
    g_router.begin(router_send_uart_bridge, 0, &g_txq, router_log_bridge, 0,
                   msgid_bridge, ts_bridge, uptime_bridge, &g_codec, &g_stats,
                   GW_DEVICE_ID);
    g_wifi.begin(GW_WIFI_SSID, GW_WIFI_PASS, now);
    ntpclock::begin();
    g_mqtt.begin(GW_MQTT_HOST, GW_MQTT_PORT, GW_MQTT_USER, GW_MQTT_PASS, GW_DEVICE_ID,
                 &g_txq, mqtt_pub_event_bridge, 0, mqtt_inbox_bridge, 0, ts_bridge,
                 uptime_bridge, msgid_bridge);
    g_last_sec_ms = now;
    g_last_status_ms = now;
    logport::printf_line("setup complete; mqtt=%s:%u keepalive=%us", GW_MQTT_HOST,
                         (unsigned)GW_MQTT_PORT, (unsigned)GW_MQTT_KEEPALIVE_S);
#if !GW_HAVE_SECRETS
    logport::line("[boot] gw_secrets.h missing: copy include/gw_secrets.sample.h, "
                  "fill credentials, rebuild");
#endif
}

void loop() {
    uint32_t now = millis();
    if (!g_crc_ok) {
        delay(10);
        return;
    }

    // 1) UART：ring → 解析器 → 分发（telemetry/心跳/响应/查询帧）
    g_uart.poll(now);

    // 2) Wi-Fi 状态机（指数退避）
    bool wc_edge = false, wd_edge = false;
    g_wifi.poll(now, &wc_edge, &wd_edge);
    if (wc_edge) on_wifi_connected(now);
    if (wd_edge) on_wifi_disconnected(now);

    // 3) MQTT：连接/订阅/队列倾泻/回调
    bool mc_edge = false, md_edge = false;
    g_mqtt.poll(now, g_wifi.connected(), &mc_edge, &md_edge);
    if (mc_edge) on_mqtt_connected(now);
    if (md_edge) on_mqtt_disconnected(now);

    // 4) 命令收件箱 + 命令管线（重发/超时）
    process_inbox(now);
    g_router.tick(now);

    // 5) 心跳看门狗（lost 边沿 → 事件）
    // CR-T02-8：必须用**新鲜**时间戳巡检——上面的 g_uart.poll() 可能刚分发过
    // HEARTBEAT 并把 last_valid 更新到 now 之后，沿用本轮起始的 now 会回绕误判
    // （真机现象：每 10 s 一对 recovered/lost 抖动）。
    bool lost_edge = false;
    g_hb.tick(millis(), &lost_edge);
    if (lost_edge)
        g_bus.publish(EV_TYPE_STM32_HEARTBEAT_LOST,
                      "stm32 heartbeat timeout exceeded", now);

    // 6) 1 Hz：错帧率滚动窗口桶（§6.2）
    if ((uint32_t)(now - g_last_sec_ms) >= 1000) {
        g_last_sec_ms += 1000;
        g_bus.on_second_tick(g_parser.counters().frame_errors(), now);
    }
    // 7) 每 60 s：错帧率评估（high / recovered）
    g_bus.eval_error_rate(now);

    // 8) retained status 刷新（60 s）
    status_refresh(now);

    // 9) 堆水位闸门（5 s 采样）
    heap_gate(now);

    // 10) 每 60 s 诊断行（计数快照）
    if ((uint32_t)(now - g_last_diag_ms) >= 60000) {
        g_last_diag_ms = now;
        char line[256];
        g_stats.diag_line(line, sizeof(line), now);
        logport::line(line);
        char ctr[128];
        const UartCounters& c = g_parser.counters();
        snprintf(ctr, sizeof(ctr),
                 "[uart-counters] crc=%lu len=%lu unk=%lu drop=%lu bo=%lu ringof=%lu",
                 (unsigned long)c.crc_errors, (unsigned long)c.length_errors,
                 (unsigned long)c.unknown_type, (unsigned long)c.dropped_frames,
                 (unsigned long)c.buffer_overflow,
                 (unsigned long)g_uart.ring_overflow_events());
        logport::line(ctr);
        // ADR-0004 §3.4：队列丢弃/失败计数经诊断行上报
        const TxQueueCounters& q = g_txq.counters;
        char qc[224];
        snprintf(qc, sizeof(qc),
                 "[txq] pub=%lu tel=%lu evt=%lu rsp=%lu stat=%lu statrep=%lu "
                 "rec_rep=%lu oversize=%lu exhaust=%lu depth=%u",
                 (unsigned long)q.tx_published,
                 (unsigned long)q.tx_dropped_telemetry,
                 (unsigned long)q.tx_dropped_event,
                 (unsigned long)q.tx_dropped_response,
                 (unsigned long)q.tx_dropped_status,
                 (unsigned long)q.tx_dropped_status_replaced,
                 (unsigned long)q.tx_recovered_replaces_lost,
                 (unsigned long)q.tx_dropped_oversize,
                 (unsigned long)q.tx_publish_failed_exhausted,
                 (unsigned)g_txq.count());
        logport::line(qc);
#ifdef ESP8266
        char stk[96];
        snprintf(stk, sizeof(stk), "[cont] min-free-cont-stack=%lu (telemetry path)",
                 (unsigned long)g_cont_min_free);
        logport::line(stk);
#endif
    }
}
