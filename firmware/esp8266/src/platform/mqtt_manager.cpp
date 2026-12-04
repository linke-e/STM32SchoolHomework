// ============================================================================
// mqtt_manager.cpp — MQTT 连接/订阅/发布管理。
// ============================================================================
#include "mqtt_manager.h"
#include <Arduino.h>
#ifdef ESP8266
#include <ESP8266WiFi.h>
#endif
#include <PubSubClient.h>
#include <string.h>
#include <stdio.h>

#include "gw_config.h"
#include "mqtt_plan.h"
#include "diag_log.h"
#include "envelope.h"

#ifdef ESP8266
#include <ESP8266WiFi.h>
#endif

namespace gw {

static MqttManager* g_active_mgr = 0; // PubSubClient 回调无 ctx，单实例指针
static PubSubClient* g_mqtt = 0;
static WiFiClient g_wifi_client;

void MqttManager::begin(const char* host, uint16_t port, const char* user,
                        const char* pass, const char* device_id,
                        OutboundQueue* queue, PublishEventFn pub_event,
                        void* pub_event_ctx, CommandInboxFn inbox, void* inbox_ctx,
                        int64_t (*ts_fn)(), uint32_t (*uptime_fn)(),
                        void (*msgid_fn)(char*)) {
    strncpy(host_, host, sizeof(host_) - 1);
    host_[sizeof(host_) - 1] = 0;
    port_ = port;
    strncpy(user_, user, sizeof(user_) - 1);
    user_[sizeof(user_) - 1] = 0;
    strncpy(pass_, pass, sizeof(pass_) - 1);
    pass_[sizeof(pass_) - 1] = 0;
    strncpy(device_id_, device_id, sizeof(device_id_) - 1);
    device_id_[sizeof(device_id_) - 1] = 0;
    snprintf(client_id_, sizeof(client_id_), "gateway_%s", device_id_); // MQTT §1
    snprintf(status_topic_, sizeof(status_topic_), "%s%s/status", TOPIC_ROOT,
             device_id_);
    snprintf(command_topic_, sizeof(command_topic_), "%s%s/command", TOPIC_ROOT,
             device_id_);
    queue_ = queue;
    pub_event_ = pub_event;
    pub_event_ctx_ = pub_event_ctx;
    inbox_ = inbox;
    inbox_ctx_ = inbox_ctx;
    ts_fn_ = ts_fn;
    uptime_fn_ = uptime_fn;
    msgid_fn_ = msgid_fn;
    state_ = ST_DISCONNECTED;
    next_try_ms_ = 0;
    backoff_ms_ = GW_BACKOFF_INITIAL_MS;
    ever_connected_ = false;
    lwt_registered_ = false;
    lwt_payload_[0] = 0;
    if (!g_mqtt) {
        g_mqtt = new PubSubClient(g_wifi_client);
        g_mqtt->setBufferSize(GW_MQTT_BUF_SIZE); // 最大 telemetry envelope
        g_mqtt->setKeepAlive(GW_MQTT_KEEPALIVE_S);
        g_mqtt->setSocketTimeout(GW_MQTT_SOCKET_TIMEOUT_S);
        g_mqtt->setCallback(MqttManager::mqtt_callback_trampoline);
    }
    // CR-T02-5 结构性对策：链路配置收敛为计划对象并在 begin 时 fail-fast 校验。
    // 计划无效（含 host 空/"0.0.0.0"/localhost——即本次事故类别）→ 拒绝进入
    // 连接循环（此前缺失 setServer 时 PubSubClient 静默连 0.0.0.0：rc=-2 且
    // 链路零包，Broker 永远无连接尝试）。
    plan_ = mqtt_build_link_plan(host_, port_, device_id_, user_, pass_,
                                 GW_MQTT_KEEPALIVE_S, GW_MQTT_BUF_SIZE,
                                 GW_MQTT_SOCKET_TIMEOUT_S,
                                 GW_MQTT_CLEAN_SESSION == true);
    plan_valid_ = mqtt_link_plan_valid(plan_);
    if (plan_valid_) {
        char sum[128];
        mqtt_plan_summary(plan_, sum, sizeof(sum));
        logport::printf_line("[mqtt] plan ok: %s", sum);
    } else {
        char sum[128];
        mqtt_plan_summary(plan_, sum, sizeof(sum));
        logport::printf_line("[mqtt] FATAL invalid link plan: %s", sum);
        logport::line("[mqtt] FATAL refusing all connect attempts (check gw_secrets.h GW_MQTT_HOST)");
    }
    g_active_mgr = this;
}

const char* MqttManager::topic_for(QClass cls) {
    // 五 Topic 共享 device 前缀；leaf 由类别映射（MQTT §2 冻结矩阵）
    static const char* LEAF[4] = {"status", "response", "event", "telemetry"};
    static char buf[4][64];
    static bool inited[4] = {false, false, false, false};
    if (!inited[cls]) {
        snprintf(buf[cls], 64, "%s%s/%s", TOPIC_ROOT, device_id_, LEAF[cls]);
        inited[cls] = true;
    }
    return buf[cls];
}

void MqttManager::attempt_connect(uint32_t now_ms) {
    // CR-T02-5 门：计划无效 → 永不尝试连接（避免任何形式的静默错配）
    if (!plan_valid_) {
        next_try_ms_ = now_ms + GW_BACKOFF_MAX_MS; // 不做退避递增；等待人工修正
        return;
    }
    // LWT：每次连接生成新 message_id（会话内固定，MQTT §1/§5）
    char mid[37];
    if (msgid_fn_) msgid_fn_(mid);
    bool ok = build_status_envelope(lwt_payload_, sizeof(lwt_payload_), device_id_,
                                    mid, TS_NULL, uptime_fn_ ? uptime_fn_() : 0,
                                    "offline", NULL /*fw=null*/, -9999 /*rssi=null*/,
                                    false /*broker_connected=false*/);
    if (!ok) {
        logport::line("[mqtt] WARNING LWT envelope build failed");
        return;
    }
    lwt_registered_ = true;
    // CR-T02-5 修复本体：每次尝试前从计划执行 setServer（此前全树缺失本调用，
    // PubSubClient 静默使用默认 0.0.0.0 → lwIP 本地即败、链路零包）。逐次重设
    // 使"服务器配置"与"connect 调用"结构上不可分离。
    g_mqtt->setServer(plan_.host, plan_.port);
    bool connected = g_mqtt->connect(client_id_, user_, pass_, status_topic_, 1,
                                     true, lwt_payload_, true /*CleanSession 冻结*/);
    if (connected) {
        state_ = ST_CONNECTED;
        // CR-T02-5 复测发现的第二个缺陷（曾长期被 rc=-2 遮蔽）：本函数原先
        // 无人调用——CleanSession=true 下"每次连接必须重新订阅"（MQTT §1/§10）
        // 从未发生，网关收不到任何 command。必须在返回前完成订阅（先于主循环
        // 的 connected_edge 回调与队列倾泻，ADR-0004 §3.2 顺序）。
        on_connected(now_ms);
    } else {
        state_ = ST_DISCONNECTED;
        next_try_ms_ = now_ms + backoff_ms_;
        backoff_ms_ = backoff_ms_ >= GW_BACKOFF_MAX_MS ? GW_BACKOFF_MAX_MS
                                                       : backoff_ms_ * 2;
        // 诊断行（CR-T02-5 §5.1）：携带网络上下文，区分 lwIP 错配/路由/接口态
        logport::printf_line("[mqtt] connect failed rc=%d, backoff %lu ms",
                             g_mqtt->state(), (unsigned long)backoff_ms_);
#ifdef ESP8266
        {
            char net[168];
            snprintf(net, sizeof(net),
                     "[mqtt] net: ip=%u.%u.%u.%u gw=%u.%u.%u.%u mask=%u.%u.%u.%u st=%d",
                     WiFi.localIP()[0], WiFi.localIP()[1], WiFi.localIP()[2],
                     WiFi.localIP()[3], WiFi.gatewayIP()[0], WiFi.gatewayIP()[1],
                     WiFi.gatewayIP()[2], WiFi.gatewayIP()[3], WiFi.subnetMask()[0],
                     WiFi.subnetMask()[1], WiFi.subnetMask()[2], WiFi.subnetMask()[3],
                     (int)WiFi.status());
            logport::line(net);
            char srv[128];
            snprintf(srv, sizeof(srv),
                     "[mqtt] target: %s:%u (plan_valid=%d)",
                     plan_.host, (unsigned)plan_.port, plan_valid_ ? 1 : 0);
            logport::line(srv);
        }
#endif
    }
}

void MqttManager::on_connected(uint32_t now_ms) {
    (void)now_ms;
    backoff_ms_ = GW_BACKOFF_INITIAL_MS;
    // CleanSession=true：每次连接必须重新订阅（§1/§10）
    bool sub_ok = g_mqtt->subscribe(command_topic_, 1);
    logport::printf_line("[mqtt] connected, subscribe %s -> %s", command_topic_,
                         sub_ok ? "ok" : "FAIL");
    // retained online status 与 gateway_started 事件由 Gateway 统一构造发布
    //（保持 RSSI 来源单一、先于队列倾泻，ADR-0004 §3.2）
    ever_connected_ = true;
}

void MqttManager::poll(uint32_t now_ms, bool wifi_up, bool* connected_edge,
                       bool* disconnected_edge) {
    if (connected_edge) *connected_edge = false;
    if (disconnected_edge) *disconnected_edge = false;
    if (!wifi_up) {
        if (state_ == ST_CONNECTED) {
            state_ = ST_DISCONNECTED;
            if (disconnected_edge) *disconnected_edge = true;
        }
        return;
    }
    if (state_ == ST_CONNECTED) {
        if (!g_mqtt->loop()) {
            state_ = ST_DISCONNECTED;
            lwt_registered_ = false;
            if (disconnected_edge) *disconnected_edge = true;
            next_try_ms_ = now_ms + backoff_ms_;
            backoff_ms_ = backoff_ms_ >= GW_BACKOFF_MAX_MS ? GW_BACKOFF_MAX_MS
                                                           : backoff_ms_ * 2;
            return;
        }
        flush_queue(now_ms);
        return;
    }
    // 未连接
    if ((int32_t)(now_ms - next_try_ms_) >= 0) {
        attempt_connect(now_ms);
        if (state_ == ST_CONNECTED) {
            if (connected_edge) *connected_edge = true;
        }
    }
}

void MqttManager::flush_queue(uint32_t now_ms) {
    while (queue_ && !queue_->empty() && state_ == ST_CONNECTED) {
        const OutboundQueue::Entry* e = queue_->head();
        if (!e) break;
        bool retain = (e->cls == QC_STATUS); // 仅 status retain（§2 冻结矩阵）
        bool ok = g_mqtt->publish(topic_for(e->cls), (const uint8_t*)e->payload,
                                  e->len, retain);
        if (ok) {
            queue_->counters.tx_published++;
            queue_->pop_head();
            continue;
        }
        // 发布失败：本次不重试；按尝试次数/年龄放弃（ADR-0004 §3.2）
        queue_->mark_head_attempt();
        const OutboundQueue::Entry* e2 = queue_->head();
        bool exhaust = e2->attempts >= GW_PUB_MAX_ATTEMPTS ||
                       (uint32_t)(now_ms - e2->enq_ms) > GW_PUB_MAX_AGE_MS;
        if (exhaust) {
            queue_->counters.tx_publish_failed_exhausted++;
            queue_->pop_head();
            if (pub_event_) {
                char msg[96];
                snprintf(msg, sizeof(msg),
                         "publish failed after retries (cls=%u len=%u)",
                         (unsigned)e2->cls, (unsigned)e2->len);
                pub_event_(pub_event_ctx_, EV_TYPE_PUBLISH_FAILED, msg);
            }
        }
        break; // 同一循环周期不对队首重复尝试
    }
}

bool MqttManager::publish_direct(QClass cls, const char* payload, uint16_t len) {
    if (state_ != ST_CONNECTED || !g_mqtt) return false;
    bool ok = g_mqtt->publish(topic_for(cls), (const uint8_t*)payload, len,
                              cls == QC_STATUS);
    if (ok) queue_->counters.tx_published++;
    return ok;
}

void MqttManager::mqtt_callback_trampoline(char* topic, uint8_t* payload,
                                           unsigned int len) {
    if (g_active_mgr)
        g_active_mgr->on_mqtt_message(topic, payload, (uint16_t)len);
}

void MqttManager::on_mqtt_message(const char* topic, const uint8_t* payload,
                                  uint16_t len) {
    // 回调内只做轻量前置与入队（MQTT §11：回调不得等待 MCU 命令完成）
    if (len > MAX_PAYLOAD) {
        logport::printf_line("[mqtt] WARNING command payload oversize (%u)", len);
        return;
    }
    if (!inbox_) return;
    inbox_(inbox_ctx_, topic, payload, len);
}

} // namespace gw
