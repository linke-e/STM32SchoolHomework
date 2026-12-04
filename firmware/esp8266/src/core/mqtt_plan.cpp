// ============================================================================
// mqtt_plan.cpp — MQTT 链路配置计划实现（见头注释：CR-T02-5 结构性对策）。
// ============================================================================
#include "mqtt_plan.h"
#include <string.h>
#include <stdio.h>

namespace gw {

MqttLinkPlan mqtt_build_link_plan(const char* host, uint16_t port,
                                  const char* device_id, const char* user,
                                  const char* pass, uint16_t keepalive_s,
                                  uint16_t buffer_size, uint16_t socket_timeout_s,
                                  bool clean_session) {
    MqttLinkPlan p;
    p.host = host;
    p.port = port;
    snprintf(p.client_id, sizeof(p.client_id), "gateway_%s", device_id);
    p.user = user;
    p.pass = pass;
    p.keepalive_s = keepalive_s;
    p.buffer_size = buffer_size;
    p.socket_timeout_s = socket_timeout_s;
    p.clean_session = clean_session;
    return p;
}

namespace {
bool streq_ci(const char* a, const char* b) {
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'b');
        if (ca != cb) return false;
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}
} // namespace

bool mqtt_link_plan_valid(const MqttLinkPlan& plan) {
    // host：非空字符串，且精确排除空地址/回环形式（CR-T02-5 事故类别）
    if (!plan.host || !plan.host[0]) return false;
    if (!strcmp(plan.host, "0.0.0.0")) return false;
    if (streq_ci(plan.host, "localhost")) return false;      // MQTT §1 禁止
    if (!strcmp(plan.host, "127.0.0.1")) return false;       // MQTT §1 禁止
    if (!strcmp(plan.host, "::1")) return false;
    {
        size_t n = strlen(plan.host);
        if (plan.host[n - 1] == '.') return false;
        if (n >= 64) return false;
    }
    // port：uint16_t 类型已排除 >65535；此处在语义上排除 0（"无端口"）
    if (plan.port == 0) return false;
    // client_id：gateway_ 前缀 + 合法 device_id 后缀（DATA_SCHEMA §1 字符集）
    {
        const char* suf = plan.client_id;
        if (!suf[0]) return false;
        if (strncmp(suf, "gateway_", 8) != 0) return false;
        suf += 8;
        if (!suf[0]) return false;
        if (!id_format_ok(suf)) return false;
    }
    // keepalive：MQTT §1 冻结范围 15..120
    if (plan.keepalive_s < 15 || plan.keepalive_s > 120) return false;
    // buffer：包络上限的合理工程区间
    if (plan.buffer_size < 512 || plan.buffer_size > 4096) return false;
    return true;
}

void mqtt_plan_summary(const MqttLinkPlan& plan, char* out, uint16_t cap) {
    snprintf(out, cap,
             "host=%s port=%u client=%s ka=%us buf=%u clean=%d",
             plan.host ? plan.host : "(null)", (unsigned)plan.port,
             plan.client_id, (unsigned)plan.keepalive_s,
             (unsigned)plan.buffer_size, plan.clean_session ? 1 : 0);
}

} // namespace gw
