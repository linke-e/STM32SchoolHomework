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
#include "diag_log.h"
#include "envelope.h"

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
        g_mqtt->setSocketTimeout(15);
        g_mqtt->setCallback(MqttManager::mqtt_callback_trampoline);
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
    bool connected = g_mqtt->connect(client_id_, user_, pass_, status_topic_, 1,
                                     true, lwt_payload_, true /*CleanSession 冻结*/);
    if (connected) {
        state_ = ST_CONNECTED;
    } else {
        state_ = ST_DISCONNECTED;
        next_try_ms_ = now_ms + backoff_ms_;
        backoff_ms_ = backoff_ms_ >= GW_BACKOFF_MAX_MS ? GW_BACKOFF_MAX_MS
                                                       : backoff_ms_ * 2;
        logport::printf_line("[mqtt] connect failed rc=%d, backoff %lu ms",
                             g_mqtt->state(), (unsigned long)backoff_ms_);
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
