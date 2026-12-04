#pragma once
// ============================================================================
// mqtt_manager.h — MQTT 3.1.1 管理（PubSubClient；MQTT_PROTOCOL §1/§2/§10）。
//
// - CleanSession=true（冻结）；KeepAlive 30 s。
// - LWT：status Topic retained offline envelope（message_id 每次连接新生成、
//   会话内固定；gateway_uptime_ms 为连接时刻值）。
// - 连接成功：重新订阅 command（CleanSession 必须）→ 直接发布 retained
//   online status（先于队列倾泻，ADR-0004 §3.2）→ gateway_started 事件
//   （仅首次）。
// - 出站队列倾泻 + publish 放弃策略（ADR-0004 §3.2：3 次尝试或 15 s 年龄）。
// ============================================================================
#include "gw_types.h"
#include "outbound_queue.h"
#include "mqtt_plan.h"
#include <stdint.h>

namespace gw {

class MqttManager {
public:
    enum State : uint8_t { ST_DISCONNECTED = 0, ST_CONNECTING, ST_CONNECTED };

    // publish_failed 事件经 gateway 回调发布（限频由 EventBus 负责）
    typedef void (*PublishEventFn)(void* ctx, EventTypeId type, const char* message);
    typedef void (*CommandInboxFn)(void* ctx, const char* topic,
                                   const uint8_t* payload, uint16_t len);

    void begin(const char* host, uint16_t port, const char* user, const char* pass,
               const char* device_id, OutboundQueue* queue,
               PublishEventFn pub_event, void* pub_event_ctx,
               CommandInboxFn inbox, void* inbox_ctx,
               int64_t (*ts_fn)(), uint32_t (*uptime_fn)(),
               void (*msgid_fn)(char*));

    // poll：非阻塞。wifi_up 为 Wi-Fi 当前是否可用。
    void poll(uint32_t now_ms, bool wifi_up, bool* connected_edge,
              bool* disconnected_edge);

    bool connected() const { return state_ == ST_CONNECTED; }

    // 已连接状态下的直发（用于连接后的 retained online status，先于队列倾泻）
    bool publish_direct(QClass cls, const char* payload, uint16_t len);

private:
    void attempt_connect(uint32_t now_ms);
    void on_connected(uint32_t now_ms);
    void flush_queue(uint32_t now_ms);
    const char* topic_for(QClass cls);

    static void mqtt_callback_trampoline(char* topic, uint8_t* payload,
                                         unsigned int len);
    void on_mqtt_message(const char* topic, const uint8_t* payload, uint16_t len);

    char host_[64];
    uint16_t port_;
    char user_[33];
    char pass_[65];
    char device_id_[36];
    char client_id_[48];
    char status_topic_[64];
    char command_topic_[64];

    OutboundQueue* queue_;
    PublishEventFn pub_event_;
    void* pub_event_ctx_;
    CommandInboxFn inbox_;
    void* inbox_ctx_;
    int64_t (*ts_fn_)();
    uint32_t (*uptime_fn_)();
    void (*msgid_fn_)(char*);

    State state_;
    uint32_t next_try_ms_;
    uint32_t backoff_ms_;
    bool ever_connected_;
    bool lwt_registered_; // 本次连接会话的 LWT 已生成
    char lwt_payload_[512];
    MqttLinkPlan plan_;       // CR-T02-5：链路配置计划（唯一事实来源）
    bool plan_valid_;         // begin 时 fail-fast 校验结果
};

} // namespace gw
