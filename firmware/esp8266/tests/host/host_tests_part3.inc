// ============================================================================
// host_tests_part3.inc — mqtt_plan 校验规则锁定（CR-T02-5 结构性对策的判据）。
//
// 该测试组直接回应 CR-T02-5 §3.1 的判据盲区：平台层（mqtt_manager）不被宿主
// 编译，其 PubSubClient 配置从未被用例触达。本组把"链路配置必须有效"的规则
// 收敛进可宿主编译的核心模块（mqtt_plan），用例锁定：
//   - 事故类别（host 空 / "0.0.0.0"）必须 invalid；
//   - MQTT §1 禁止的 localhost/127.0.0.1 必须 invalid；
//   - 现场配置形态（点分十进制 broker IP）必须 valid；
//   - port/keepalive/buffer 越界必须 invalid；
//   - client_id 必须带 gateway_ 前缀且后缀符合 ID 格式；
//   - summary 单行、字段齐全。
// ============================================================================

static void test_mqtt_plan() {
    section("mqtt-plan");

    // 现场配置形态（M3：broker=192.168.0.102:1883，device=stm32_001）必须 valid
    MqttLinkPlan ok = mqtt_build_link_plan("192.168.0.102", 1883, "stm32_001",
                                           "gateway01", "pw", 30,
                                           GW_MQTT_BUF_SIZE, 4, true);
    check(mqtt_link_plan_valid(ok), "field config shape valid");
    check_str(ok.client_id, "gateway_stm32_001", "client_id generated per MQTT 1");

    // CR-T02-5 事故类别：host 空 / 0.0.0.0 必须拒绝（原缺陷 PubSubClient 默认值）
    {
        MqttLinkPlan p = ok;
        p.host = "";
        check(!mqtt_link_plan_valid(p), "empty host invalid");
        p.host = 0;
        check(!mqtt_link_plan_valid(p), "null host invalid");
        p.host = "0.0.0.0";
        check(!mqtt_link_plan_valid(p), "0.0.0.0 host invalid (CR-T02-5 class)");
    }
    // MQTT §1：localhost / 127.0.0.1 禁止（大小写不敏感）
    {
        MqttLinkPlan p = ok;
        p.host = "localhost";
        check(!mqtt_link_plan_valid(p), "localhost invalid (MQTT 1)");
        p.host = "LOCALHOST";
        check(!mqtt_link_plan_valid(p), "LOCALHOST invalid (ci)");
        p.host = "127.0.0.1";
        check(!mqtt_link_plan_valid(p), "127.0.0.1 invalid");
        p.host = "::1";
        check(!mqtt_link_plan_valid(p), "::1 invalid");
        p.host = "192.168.0.102.";
        check(!mqtt_link_plan_valid(p), "trailing dot invalid");
    }
    // port
    {
        MqttLinkPlan p = ok;
        p.port = 0;
        check(!mqtt_link_plan_valid(p), "port 0 invalid");
        p.port = 8883;
        check(mqtt_link_plan_valid(p), "port 8883 valid (TLS range)");
        p.port = 65535;
        check(mqtt_link_plan_valid(p), "port 65535 valid");
    }
    // client_id：前缀 + 后缀 ID 格式
    {
        MqttLinkPlan p = ok;
        strcpy(p.client_id, "desktop_abc");
        check(!mqtt_link_plan_valid(p), "non-gateway prefix invalid");
        strcpy(p.client_id, "gateway_");
        check(!mqtt_link_plan_valid(p), "empty suffix invalid");
        strcpy(p.client_id, "gateway_stm32 001");
        check(!mqtt_link_plan_valid(p), "suffix charset enforced");
        strcpy(p.client_id, "gateway_stm32_001");
        check(mqtt_link_plan_valid(p), "canonical client_id valid");
    }
    // keepalive：MQTT §1 冻结 15..120
    {
        MqttLinkPlan p = ok;
        p.keepalive_s = 14;
        check(!mqtt_link_plan_valid(p), "keepalive 14 invalid");
        p.keepalive_s = 15;
        check(mqtt_link_plan_valid(p), "keepalive 15 valid");
        p.keepalive_s = 120;
        check(mqtt_link_plan_valid(p), "keepalive 120 valid");
        p.keepalive_s = 121;
        check(!mqtt_link_plan_valid(p), "keepalive 121 invalid");
    }
    // buffer 区间
    {
        MqttLinkPlan p = ok;
        p.buffer_size = 511;
        check(!mqtt_link_plan_valid(p), "buffer 511 invalid");
        p.buffer_size = 512;
        check(mqtt_link_plan_valid(p), "buffer 512 valid");
        p.buffer_size = 4097;
        check(!mqtt_link_plan_valid(p), "buffer 4097 invalid");
    }
    // summary：单行、含关键字段
    {
        char sum[128];
        mqtt_plan_summary(ok, sum, sizeof(sum));
        check(strstr(sum, "host=192.168.0.102") != 0, "summary has host");
        check(strstr(sum, "port=1883") != 0, "summary has port");
        check(strstr(sum, "gateway_stm32_001") != 0, "summary has client_id");
        for (const char* s = sum; *s; ++s) {
            unsigned char c = (unsigned char)*s;
            if (c < 0x20 || c > 0x7E) {
                check(false, "summary printable single-line");
                break;
            }
        }
    }
    // user/pass 允许为空（EMQX 匿名仅限开发；校验不强制）
    {
        MqttLinkPlan p = mqtt_build_link_plan("192.168.0.102", 1883, "d1", "", "",
                                              30, GW_MQTT_BUF_SIZE, 4, true);
        check(mqtt_link_plan_valid(p), "empty credentials accepted (dev)");
    }
}
