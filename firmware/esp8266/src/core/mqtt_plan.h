#pragma once
// ============================================================================
// mqtt_plan.h — MQTT 链路配置计划（CR-T02-5 整改：结构性防再犯）。
//
// 背景：mqtt_manager 曾缺失 PubSubClient::setServer()，PubSubClient 静默使用
// 默认服务器 0.0.0.0 → 每次连接在 lwIP 本地即败（无 SYN），表现为 rc=-2 且
// Broker 永远无连接尝试（CR-T02-5，HARDWARE 取证）。宿主测试不编译平台层，
// 该缺陷从未被任何用例触达（与 CR-T01-4 同型判据盲区）。
//
// 结构性对策：
//   1. 链路配置（host/port/client_id/keepalive/buffer/timeout/clean）收敛为
//      本模块的**计划对象**——唯一事实来源；
//   2. `mqtt_link_plan_valid()` 在 begin() 时 fail-fast 校验（含本 CR 精确
//      命中的类别：host 为空 / "0.0.0.0" / "localhost" / "127.0.0.1" 一律
//      无效——MQTT_PROTOCOL §1 禁止 localhost，且 0.0.0.0 即本次事故形态）；
//   3. mqtt_manager 每次 attempt_connect 前从计划执行 setServer（逐次重设，
//      结构上不可能"配了计划却没执行"）；
//   4. 本模块零 Arduino 依赖 → 宿主单测直接锁定校验规则（见 host_tests）。
// ============================================================================
#include "gw_types.h"

namespace gw {

struct MqttLinkPlan {
    const char* host;      // 点分十进制或主机名；禁止空/"0.0.0.0"/localhost/127.*
    uint16_t port;         // 1..65535
    char client_id[48];    // "gateway_<device_id>"（MQTT §1）
    const char* user;
    const char* pass;
    uint16_t keepalive_s;  // MQTT §1：15..120
    uint16_t buffer_size;  // ≥ 最大 envelope（gw_config）
    uint16_t socket_timeout_s;
    bool clean_session;    // 冻结 true
};

// 从原始参数构造计划（client_id 按 MQTT §1 生成 gateway_<device_id>）
MqttLinkPlan mqtt_build_link_plan(const char* host, uint16_t port,
                                  const char* device_id, const char* user,
                                  const char* pass, uint16_t keepalive_s,
                                  uint16_t buffer_size, uint16_t socket_timeout_s,
                                  bool clean_session);

// 校验（begin 时 fail-fast）：
//  - host：非空、精确不等于 "0.0.0.0"、"localhost"、"127.0.0.1"（大小写不敏感
//    比较 localhost），不以 "." 结尾；
//  - port：1..65535；
//  - client_id：非空、长度 <47、"gateway_" 前缀、后缀符合 device_id 字符集；
//  - keepalive_s：15..120（MQTT §1 冻结范围）；
//  - buffer_size：≥ 512 且 ≤ 4096；
//  - user/pass：可为空（EMQX 匿名仅限开发；校验不强制）。
// 全过返回 true；任一失败返回 false（调用方必须 FATAL，不得尝试连接）。
bool mqtt_link_plan_valid(const MqttLinkPlan& plan);

// 供诊断日志的单行摘要（"host=… port=… client=… ka=… buf=…"；写入 out，NUL 结尾）
void mqtt_plan_summary(const MqttLinkPlan& plan, char* out, uint16_t cap);

} // namespace gw
