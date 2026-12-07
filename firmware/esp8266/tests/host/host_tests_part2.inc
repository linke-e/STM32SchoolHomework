// ============================================================================
// host_tests_part2.inc — host_tests.cpp 的后半部分（被 #include）。
// 扫描器 / payload 校验 / envelope 金样 / command 八步 / 命令管线 / 事件 /
// 心跳 / 队列 / 错帧率窗口 测试。
// ============================================================================

// ---- json_strict 扫描器：整数字面量规则（DATA_SCHEMA §4）-------------------
static void test_scanner() {
    section("json-strict");
    static const char* CASES_OK[] = {
        "{\"uptime_ms\":1234567}",
        "{\"sequence\":4294967295}",
        "{\"error_code\":0}",
        "{\"timestamp_utc_ms\":1795750000000}",
    };
    for (int i = 0; i < 4; ++i) {
        JsonScanResult r;
        check(json_scan((const uint8_t*)CASES_OK[i], (uint16_t)strlen(CASES_OK[i]), &r),
              CASES_OK[i]);
    }
    static const char* CASES_BAD[] = {
        "{\"uptime_ms\":1234567.0}",  // 1.0 形态（v1.2 字面量规则）
        "{\"uptime_ms\":1e3}",
        "{\"sequence\":true}",
        "{\"uptime_ms\":\"1\"}",
        "{\"sequence\":4294967296}",  // > uint32
        "{\"uptime_ms\":-1}",
        "{\"timestamp_utc_ms\":null}", // 整数字段不接受 null（command 矩阵）
        "{1:2}",                       // 键必须是字符串
        "{\"a\":1,}",                  // 尾逗号
        "NaN",
        "{\"a\":01}",                  // 前导零
        "{\"a\":1} x",                 // 尾随垃圾
        "[]",                          // 顶层必须 object
        "{\"a\":\"\\x\"}",             // 坏转义
    };
    for (int i = 0; i < 14; ++i) {
        JsonScanResult r;
        check(!json_scan((const uint8_t*)CASES_BAD[i], (uint16_t)strlen(CASES_BAD[i]), &r),
              CASES_BAD[i]);
    }
    // 字节层
    const uint8_t bom[] = {0xEF, 0xBB, 0xBF, '{', '}'};
    check(has_bom(bom, 5), "BOM detected");
    const uint8_t nul[] = {'{', 0x00, '}'};
    check(has_nul(nul, 3), "NUL detected");
    uint16_t bad_off = 0;
    const uint8_t bad_utf8[] = {'"', 0xC0, 0x80, '"'};
    check(!utf8_valid(bad_utf8, 4, &bad_off), "overlong UTF-8 rejected");
}

// ---- payload 校验（v1.2 语义）----------------------------------------------
static void test_payload_validate() {
    section("payload-validate");
    PayloadCodec c;
    c.begin();

    check(c.validate(MSG_TELEMETRY, (const uint8_t*)TEL_PAYLOAD,
                     (uint16_t)strlen(TEL_PAYLOAD)),
          "telemetry valid");
    check_eq((long)c.tel.sequence, 1001, "telemetry sequence extracted");
    check_eq((long)c.tel.uptime_ms, 1234567, "telemetry uptime extracted");

    char out[640];
    uint16_t n = c.build_telemetry_data((const uint8_t*)TEL_PAYLOAD,
                                        (uint16_t)strlen(TEL_PAYLOAD), c.tel, out,
                                        sizeof(out));
    check(n > 0, "telemetry rebuild ok");
    check(strstr(out, "\"mcu_uptime_ms\":1234567") != 0, "rebuild renamed uptime");
    check(strstr(out, "device_id") == 0, "rebuild dropped device_id");
    check(strstr(out, "25.6") != 0, "rebuild passthrough float literal");

    {
        const char* s =
            "{\"device_id\":\"stm32_001\",\"sequence\":1,\"uptime_ms\":1,"
            "\"sensors\":[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\","
            "\"status\":\"error\",\"error_code\":0,\"values\":{}}]}";
        check(!c.validate(MSG_TELEMETRY, (const uint8_t*)s, (uint16_t)strlen(s)),
              "telemetry error+code0 rejected (v1.2 CR-05-02)");
    }
    {
        const char* s =
            "{\"device_id\":\"stm32_001\",\"sequence\":1,\"uptime_ms\":1,"
            "\"sensors\":[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\","
            "\"status\":\"unavailable\",\"error_code\":9999,\"values\":{}}]}";
        check(!c.validate(MSG_TELEMETRY, (const uint8_t*)s, (uint16_t)strlen(s)),
              "telemetry unavailable!=2003 rejected (v1.2)");
    }
    {
        const char* s =
            "{\"device_id\":\"stm32_001\",\"sequence\":1,\"uptime_ms\":1,"
            "\"sensors\":[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\","
            "\"status\":\"error\",\"values\":{}}]}";
        check(!c.validate(MSG_TELEMETRY, (const uint8_t*)s, (uint16_t)strlen(s)),
              "telemetry error without code rejected");
    }
    {
        const char* s =
            "{\"device_id\":\"stm32_001\\n\",\"sequence\":1,\"uptime_ms\":1,"
            "\"sensors\":[]}";
        check(!c.validate(MSG_TELEMETRY, (const uint8_t*)s, (uint16_t)strlen(s)),
              "device_id trailing newline rejected (v1.2 CR-05-01)");
    }
    {
        const char* s =
            "{\"device_id\":\"d\",\"sequence\":4294967296,\"uptime_ms\":1,\"sensors\":[]}";
        check(!c.validate(MSG_TELEMETRY, (const uint8_t*)s, (uint16_t)strlen(s)),
              "sequence 2^32 rejected (uint32 width)");
        const char* s2 =
            "{\"device_id\":\"d\",\"sequence\":4294967295,\"uptime_ms\":1,\"sensors\":[]}";
        check(c.validate(MSG_TELEMETRY, (const uint8_t*)s2, (uint16_t)strlen(s2)),
              "sequence 4294967295 accepted");
    }
    {
        char big[1600];
        int n2 = snprintf(big, sizeof(big),
                          "{\"device_id\":\"d\",\"sequence\":1,\"uptime_ms\":1,"
                          "\"sensors\":[");
        for (int i = 0; i < 9; ++i)
            n2 += snprintf(big + n2, sizeof(big) - (size_t)n2,
                           "%s{\"sensor_id\":\"s%d\",\"sensor_type\":\"DHT22\","
                           "\"status\":\"ok\",\"values\":{}}",
                           i ? "," : "", i);
        n2 += snprintf(big + n2, sizeof(big) - (size_t)n2, "]}");
        check(!c.validate(MSG_TELEMETRY, (const uint8_t*)big, (uint16_t)n2),
              "sensors 9 elements rejected (v1.2)");
    }

    // RESPONSE：message 必填（v1.2 Q3）、timeout 不允许、applied 规则
    {
        const char* s =
            "{\"command_id\":\"c1\",\"result\":\"success\",\"error_code\":0}";
        check(!c.validate(MSG_RESPONSE, (const uint8_t*)s, (uint16_t)strlen(s)),
              "RESPONSE without message rejected (v1.2)");
        const char* s2 =
            "{\"command_id\":\"c1\",\"result\":\"success\",\"error_code\":0,"
            "\"message\":\"ok\",\"applied\":{\"interval_ms\":5000}}";
        check(c.validate(MSG_RESPONSE, (const uint8_t*)s2, (uint16_t)strlen(s2)),
              "RESPONSE success+applied ok");
        check(c.resp.has_applied && c.resp.applied_interval == 5000, "applied extracted");
        const char* s3 =
            "{\"command_id\":\"c1\",\"result\":\"success\",\"error_code\":0,"
            "\"message\":\"ok\",\"applied\":{\"interval_ms\":5000,\"extra\":1}}";
        check(!c.validate(MSG_RESPONSE, (const uint8_t*)s3, (uint16_t)strlen(s3)),
              "applied extra key rejected");
        const char* s4 =
            "{\"command_id\":\"c1\",\"result\":\"rejected\",\"error_code\":1002,"
            "\"message\":\"bad\",\"applied\":{\"interval_ms\":1}}";
        check(!c.validate(MSG_RESPONSE, (const uint8_t*)s4, (uint16_t)strlen(s4)),
              "applied with rejected rejected (UART 4.5)");
        const char* s5 =
            "{\"command_id\":\"c1\",\"result\":\"timeout\",\"error_code\":1006,"
            "\"message\":\"late\"}";
        check(!c.validate(MSG_RESPONSE, (const uint8_t*)s5, (uint16_t)strlen(s5)),
              "result=timeout rejected at UART layer");
        const char* s6 =
            "{\"command_id\":\"c1\",\"result\":\"rejected\",\"error_code\":1005,"
            "\"message\":\"x\"}";
        check(!c.validate(MSG_RESPONSE, (const uint8_t*)s6, (uint16_t)strlen(s6)),
              "rejected+1005 violates class mapping");
    }

    // HEARTBEAT stats 全有或全无
    {
        const char* ok5 =
            "{\"device_id\":\"d\",\"uptime_ms\":1,\"stats\":{\"crc_errors\":0,"
            "\"length_errors\":0,\"unknown_type\":0,\"dropped_frames\":0,"
            "\"buffer_overflow\":0}}";
        check(c.validate(MSG_HEARTBEAT, (const uint8_t*)ok5, (uint16_t)strlen(ok5)),
              "heartbeat full stats ok");
        const char* part =
            "{\"device_id\":\"d\",\"uptime_ms\":1,\"stats\":{\"crc_errors\":0}}";
        check(!c.validate(MSG_HEARTBEAT, (const uint8_t*)part, (uint16_t)strlen(part)),
              "heartbeat partial stats rejected (all-or-nothing)");
    }

    // SENSOR_STATUS：error_code 必填、unavailable⇔2003
    {
        const char* s =
            "{\"device_id\":\"d\",\"uptime_ms\":1,\"sensors\":[{\"sensor_id\":\"s1\","
            "\"sensor_type\":\"BH1750\",\"status\":\"error\",\"error_code\":2001,"
            "\"error_message\":\"i2c nack\"}]}";
        check(c.validate(MSG_SENSOR_STATUS, (const uint8_t*)s, (uint16_t)strlen(s)),
              "sensor_status error+2001 ok");
        const char* s2 =
            "{\"device_id\":\"d\",\"uptime_ms\":1,\"sensors\":[{\"sensor_id\":\"s1\","
            "\"sensor_type\":\"BH1750\",\"status\":\"ok\",\"error_code\":0}]}";
        check(c.validate(MSG_SENSOR_STATUS, (const uint8_t*)s2, (uint16_t)strlen(s2)),
              "sensor_status ok+0 ok");
        const char* s3 =
            "{\"device_id\":\"d\",\"uptime_ms\":1,\"sensors\":[{\"sensor_id\":\"s1\","
            "\"sensor_type\":\"BH1750\",\"status\":\"unavailable\",\"error_code\":2003}]}";
        check(c.validate(MSG_SENSOR_STATUS, (const uint8_t*)s3, (uint16_t)strlen(s3)),
              "sensor_status unavailable+2003 ok");
        const char* s4 =
            "{\"device_id\":\"d\",\"uptime_ms\":1,\"sensors\":[{\"sensor_id\":\"s1\","
            "\"sensor_type\":\"BH1750\",\"status\":\"ok\"}]}";
        check(!c.validate(MSG_SENSOR_STATUS, (const uint8_t*)s4, (uint16_t)strlen(s4)),
              "sensor_status missing error_code rejected (required)");
    }

    // DEVICE_INFO：protocol_version 固定 1.0；平铺重建
    {
        const char* s =
            "{\"device_id\":\"d\",\"device_model\":\"M\",\"firmware_version\":\"1.0.0\","
            "\"protocol_version\":\"1.0\",\"capabilities\":{\"sampling_interval_min_ms\":2000,"
            "\"sampling_interval_max_ms\":3600000,\"sampling_interval_default_ms\":5000},"
            "\"sensors\":[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\"}]}";
        check(c.validate(MSG_DEVICE_INFO, (const uint8_t*)s, (uint16_t)strlen(s)),
              "device_info valid");
        char data[640];
        uint16_t n3 = c.build_device_info_data((const uint8_t*)s, (uint16_t)strlen(s),
                                               c.di, data, sizeof(data));
        check(n3 > 0 && strstr(data, "device_id") == 0,
              "device_info flat rebuild drops device_id");
        check(strstr(data, "\"capabilities\":") != 0 && strstr(data, "\"sensors\":") != 0,
              "device_info flat rebuild keys");
        const char* s2 =
            "{\"device_id\":\"d\",\"device_model\":\"M\",\"firmware_version\":\"1.0.0\","
            "\"protocol_version\":\"2.0\",\"capabilities\":{\"sampling_interval_min_ms\":2000,"
            "\"sampling_interval_max_ms\":3600000,\"sampling_interval_default_ms\":5000},"
            "\"sensors\":[{\"sensor_id\":\"s1\",\"sensor_type\":\"DHT22\"}]}";
        check(!c.validate(MSG_DEVICE_INFO, (const uint8_t*)s2, (uint16_t)strlen(s2)),
              "device_info protocol_version != 1.0 rejected (frozen)");
    }

    check(!c.validate(MSG_HEARTBEAT, (const uint8_t*)"", 0), "empty payload rejected");
}

// ---- envelope 金样 ----------------------------------------------------------
static void test_envelope_golden() {
    section("envelope-golden");
    char out[640];
    check(build_status_envelope(out, sizeof(out), "stm32_001", "mid-1", TS_NULL, 123456,
                                "offline", NULL, -9999, false),
          "status offline build");
    check_str(
        out,
        "{\"schema_version\":\"1.0\",\"message_id\":\"mid-1\",\"device_id\":\"stm32_001\","
        "\"timestamp_utc_ms\":null,\"gateway_uptime_ms\":123456,\"type\":\"status\","
        "\"data\":{\"state\":\"offline\",\"firmware_version\":null,\"wifi_rssi_dbm\":null,"
        "\"broker_connected\":false}}",
        "LWT golden");
    check(build_response_envelope(out, sizeof(out), "stm32_001", "m2", 1795750000000LL, 42,
                                  "cmd-1", RES_TIMEOUT, 1006,
                                  "stm32 no response after retries exhausted", false, 0,
                                  NULL),
          "response timeout build");
    check(strstr(out, "\"type\":\"response\"") != 0 &&
              strstr(out, "\"timestamp_utc_ms\":1795750000000") != 0 &&
              strstr(out, "\"gateway_uptime_ms\":42") != 0 &&
              strstr(out, "\"result\":\"timeout\"") != 0 &&
              strstr(out, "\"error_code\":1006") != 0,
          "timeout response fields (both time fields present, MQTT 3.2 matrix)");
    check(build_event_envelope(out, sizeof(out), "stm32_001", "m3", TS_NULL, 7,
                               EV_TYPE_UART_ERROR_RATE_HIGH, "errs: 12"),
          "event build");
    check(strstr(out, "\"event_type\":\"uart_error_rate_high\"") != 0 &&
              strstr(out, "\"severity\":\"warning\"") != 0,
          "event severity equals registry value");
    check(build_event_envelope(out, sizeof(out), "d", "m4", TS_NULL, 1,
                               EV_TYPE_SCHEMA_MISMATCH, "bad \"schema\"\\x"),
          "escape build");
    check(strstr(out, "bad \\\"schema\\\"\\\\x") != 0, "json escaping applied");
}

// ---- command 八步校验 -------------------------------------------------------
static OutboundQueue* g_q_for_cmd = 0; // 管线测试共用队列

static void test_command_validation() {
    section("cmd-validation");
    char topic_self[] = "iot/v1/devices/stm32_001/command";
    CommandValidation cv;

    // 合法 command（Qt 形态：顶层 timestamp，无 gateway_uptime/data）
    {
        const char* s =
            "{\"schema_version\":\"1.0\",\"message_id\":\"cmd-msg-1\","
            "\"timestamp_utc_ms\":1795750000000,\"command_id\":\"cmd-1\","
            "\"device_id\":\"stm32_001\",\"type\":\"command\","
            "\"command\":\"set_sampling_interval\",\"parameters\":{\"interval_ms\":5000}}";
        check(validate_mqtt_command(topic_self, (const uint8_t*)s, (uint16_t)strlen(s),
                                    "stm32_001", &cv) &&
                  cv.outcome == CommandValidation::CV_OK,
              "valid command accepted");
        check_str(cv.command_id, "cmd-1", "command_id extracted");
        check_str(cv.command, "set_sampling_interval", "command extracted");
    }
    // schema_version 三步判定
    {
        const char* bad[] = {"\"1\"", "\"1.x\"", "\"01.0\"", "\" 1.0\"", "\"2.0\""};
        for (int i = 0; i < 5; ++i) {
            char msg[256];
            snprintf(msg, sizeof(msg),
                     "{\"schema_version\":%s,\"message_id\":\"m\","
                     "\"timestamp_utc_ms\":1,\"command_id\":\"c1\","
                     "\"device_id\":\"stm32_001\",\"type\":\"command\","
                     "\"command\":\"get_device_info\",\"parameters\":{}}",
                     bad[i]);
            bool r = validate_mqtt_command(topic_self, (const uint8_t*)msg,
                                           (uint16_t)strlen(msg), "stm32_001", &cv);
            check(!r && cv.outcome == CommandValidation::CV_DISCARD &&
                      cv.schema_mismatch,
                  bad[i]);
        }
        const char* ok[] = {"\"1.0\"", "\"1.9\""};
        for (int i = 0; i < 2; ++i) {
            char msg[256];
            snprintf(msg, sizeof(msg),
                     "{\"schema_version\":%s,\"message_id\":\"m\","
                     "\"timestamp_utc_ms\":1,\"command_id\":\"c1\","
                     "\"device_id\":\"stm32_001\",\"type\":\"command\","
                     "\"command\":\"get_device_info\",\"parameters\":{}}",
                     ok[i]);
            check(validate_mqtt_command(topic_self, (const uint8_t*)msg,
                                        (uint16_t)strlen(msg), "stm32_001", &cv),
                  ok[i]);
        }
    }
    // message_id 字符集（TV-MQTT-030 口径）
    {
        const char* mids[] = {"\"a b\"", "\"a/b#c\"", "\"m\\n\""};
        for (int i = 0; i < 3; ++i) {
            char msg[256];
            snprintf(msg, sizeof(msg),
                     "{\"schema_version\":\"1.0\",\"message_id\":%s,"
                     "\"timestamp_utc_ms\":1,\"command_id\":\"c1\","
                     "\"device_id\":\"stm32_001\",\"type\":\"command\","
                     "\"command\":\"get_device_info\",\"parameters\":{}}",
                     mids[i]);
            check(!validate_mqtt_command(topic_self, (const uint8_t*)msg,
                                         (uint16_t)strlen(msg), "stm32_001", &cv),
                  mids[i]);
        }
    }
    // command 缺 timestamp / timestamp null → 拒绝（TV-MQTT-028）
    {
        const char* s =
            "{\"schema_version\":\"1.0\",\"message_id\":\"m\","
            "\"command_id\":\"c1\",\"device_id\":\"stm32_001\",\"type\":\"command\","
            "\"command\":\"get_device_info\",\"parameters\":{}}";
        check(!validate_mqtt_command(topic_self, (const uint8_t*)s, (uint16_t)strlen(s),
                                     "stm32_001", &cv),
              "command without timestamp rejected");
        const char* s2 =
            "{\"schema_version\":\"1.0\",\"message_id\":\"m\",\"timestamp_utc_ms\":null,"
            "\"command_id\":\"c1\",\"device_id\":\"stm32_001\",\"type\":\"command\","
            "\"command\":\"get_device_info\",\"parameters\":{}}";
        check(!validate_mqtt_command(topic_self, (const uint8_t*)s2, (uint16_t)strlen(s2),
                                     "stm32_001", &cv),
              "command timestamp null rejected");
        const char* s3 =
            "{\"schema_version\":\"1.0\",\"message_id\":\"m\",\"timestamp_utc_ms\":1,"
            "\"command_id\":\"c1\",\"device_id\":\"stm32_001\",\"type\":\"command\","
            "\"gateway_uptime_ms\":99,\"data\":{},"
            "\"command\":\"get_device_info\",\"parameters\":{}}";
        check(validate_mqtt_command(topic_self, (const uint8_t*)s3, (uint16_t)strlen(s3),
                                    "stm32_001", &cv),
              "command carrying gateway_uptime/data ignored (matrix)");
    }
    // Topic / device 一致性与 1004 定位
    {
        char topic_other[] = "iot/v1/devices/stm32_999/command";
        const char* s =
            "{\"schema_version\":\"1.0\",\"message_id\":\"m\",\"timestamp_utc_ms\":1,"
            "\"command_id\":\"c9\",\"device_id\":\"stm32_999\",\"type\":\"command\","
            "\"command\":\"get_device_info\",\"parameters\":{}}";
        check(validate_mqtt_command(topic_other, (const uint8_t*)s, (uint16_t)strlen(s),
                                    "stm32_001", &cv) &&
                  cv.outcome == CommandValidation::CV_REJECT_1004,
              "foreign device routes 1004");
        check_str(cv.command_id_echo, "c9", "1004 command_id echo");
        // envelope device_id 与 Topic 段不一致 → 丢弃（非 1004）
        const char* s2 =
            "{\"schema_version\":\"1.0\",\"message_id\":\"m\",\"timestamp_utc_ms\":1,"
            "\"command_id\":\"c1\",\"device_id\":\"stm32_999\",\"type\":\"command\","
            "\"command\":\"get_device_info\",\"parameters\":{}}";
        check(!validate_mqtt_command(topic_self, (const uint8_t*)s2, (uint16_t)strlen(s2),
                                     "stm32_001", &cv),
              "device_id/topic mismatch discarded");
        // type 与 Topic 末段不一致 → 丢弃
        const char* s3 =
            "{\"schema_version\":\"1.0\",\"message_id\":\"m\",\"timestamp_utc_ms\":1,"
            "\"command_id\":\"c1\",\"device_id\":\"stm32_001\",\"type\":\"telemetry\","
            "\"command\":\"get_device_info\",\"parameters\":{}}";
        check(!validate_mqtt_command(topic_self, (const uint8_t*)s3, (uint16_t)strlen(s3),
                                     "stm32_001", &cv),
              "type/leaf mismatch discarded");
        // command_id 缺失/非法 → 丢弃不响应（§7.4 步 1）
        const char* s4 =
            "{\"schema_version\":\"1.0\",\"message_id\":\"m\",\"timestamp_utc_ms\":1,"
            "\"device_id\":\"stm32_001\",\"type\":\"command\","
            "\"command\":\"get_device_info\",\"parameters\":{}}";
        check(!validate_mqtt_command(topic_self, (const uint8_t*)s4, (uint16_t)strlen(s4),
                                     "stm32_001", &cv),
              "missing command_id discarded");
        const char* s5 =
            "{\"schema_version\":\"1.0\",\"message_id\":\"m\",\"timestamp_utc_ms\":1,"
            "\"command_id\":\"CMD-1\",\"device_id\":\"stm32_001\",\"type\":\"command\","
            "\"command\":\"get_device_info\",\"parameters\":{}}";
        check(!validate_mqtt_command(topic_self, (const uint8_t*)s5, (uint16_t)strlen(s5),
                                     "stm32_001", &cv),
              "uppercase command_id rejected (ID charset)");
    }
}

// ---- 命令管线（路由器 + 虚拟时钟）------------------------------------------
static uint16_t g_fwd_count = 0;
static uint16_t g_fwd_seq[8];
static uint8_t g_fwd_last[600];
static uint16_t g_fwd_last_len = 0;
static void fwd_capture(void* /*ctx*/, const uint8_t* frame, uint16_t len) {
    if (g_fwd_count < 8) g_fwd_seq[g_fwd_count] = (uint16_t)(frame[5] | (frame[6] << 8));
    g_fwd_count++;
    memcpy(g_fwd_last, frame, len);
    g_fwd_last_len = len;
}
static char g_router_log[8][160];
static int g_router_log_n = 0;
static void router_log_capture(void* /*ctx*/, const char* line) {
    if (g_router_log_n < 8) {
        strncpy(g_router_log[g_router_log_n], line, 159);
        g_router_log[g_router_log_n][159] = 0;
        g_router_log_n++;
    }
}
static int64_t g_ts_now = 1795750000000LL;
static int64_t ts_fixed() { return g_ts_now; }
static uint32_t up_fixed_counter = 100;
static uint32_t uptime_walk() { return ++up_fixed_counter; }
static void msgid_seq(char* out) {
    static long counter = 0;
    snprintf(out, 37, "test-msgid-%06lx", ++counter);
}

// 构造一条 MQTT command envelope（合法形态）
static uint16_t make_command(uint8_t* out, const char* command_id, const char* command,
                             const char* params_json, const char* message_id) {
    return (uint16_t)snprintf((char*)out, 600,
                              "{\"schema_version\":\"1.0\",\"message_id\":\"%s\","
                              "\"timestamp_utc_ms\":1795750000000,\"command_id\":\"%s\","
                              "\"device_id\":\"stm32_001\",\"type\":\"command\","
                              "\"command\":\"%s\",\"parameters\":%s}",
                              message_id, command_id, command, params_json);
}

static void test_command_pipeline() {
    section("cmd-pipeline");
    OutboundQueue q;
    q.reset();
    PayloadCodec codec;
    codec.begin();
    GatewayStats stats;
    stats.reset();
    FrameParser parser;
    parser.begin(0, 0, 0); // 路由器测试不经解析器
    CommandRouter router;
    router.begin(fwd_capture, 0, &q, router_log_capture, 0, msgid_seq, ts_fixed,
                 uptime_walk, &codec, &stats, "stm32_001");

    // 未知命令 → 1001
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c1001", "reboot_now", "{}", "m1001");
        CommandValidation cv;
        check(validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n,
                                    "stm32_001", &cv),
              "c1001 validate");
        router.submit(cv, msg, n, 0);
        const OutboundQueue::Entry* e = q.head();
        check(e != 0 && strstr(e->payload, "\"error_code\":1001") != 0 &&
                  strstr(e->payload, "\"result\":\"rejected\"") != 0,
              "unknown command rejected/1001");
        q.pop_head();
        check_eq(g_fwd_count, 0, "unknown command not forwarded");
    }
    // 键集精确匹配（J5）：set_sampling_interval 多余键 → 1002（TV-CMD-021）
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c1002", "set_sampling_interval",
                                  "{\"interval_ms\":5000,\"extra\":1}", "m1002");
        CommandValidation cv;
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n, "stm32_001", &cv);
        router.submit(cv, msg, n, 0);
        const OutboundQueue::Entry* e = q.head();
        check(e != 0 && strstr(e->payload, "\"error_code\":1002") != 0,
              "extra key rejected/1002");
        q.pop_head();
        uint16_t n2 = make_command(msg, "c1002b", "set_sampling_interval", "{}", "m1002b");
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n2, "stm32_001", &cv);
        router.submit(cv, msg, n2, 0);
        e = q.head();
        check(e != 0 && strstr(e->payload, "\"error_code\":1002") != 0,
              "missing key rejected/1002");
        q.pop_head();
        uint16_t n3 = make_command(msg, "c1002c", "set_sampling_interval",
                                   "{\"interval_ms\":\"5000\"}", "m1002c");
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n3, "stm32_001", &cv);
        router.submit(cv, msg, n3, 0);
        e = q.head();
        check(e != 0 && strstr(e->payload, "\"error_code\":1002") != 0,
              "string literal interval rejected/1002 (type)");
        q.pop_head();
        uint16_t n4 = make_command(msg, "c1002d", "get_device_info",
                                   "{\"interval_ms\":5000}", "m1002d");
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n4, "stm32_001", &cv);
        router.submit(cv, msg, n4, 0);
        e = q.head();
        check(e != 0 && strstr(e->payload, "\"error_code\":1002") != 0,
              "no-arg command with params rejected/1002 (J5)");
        q.pop_head();
    }
    // 越界 → 1003（不执行不截断）
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c1003", "set_sampling_interval",
                                  "{\"interval_ms\":1999}", "m1003");
        CommandValidation cv;
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n, "stm32_001", &cv);
        router.submit(cv, msg, n, 0);
        const OutboundQueue::Entry* e = q.head();
        check(e != 0 && strstr(e->payload, "\"error_code\":1003") != 0,
              "interval 1999 rejected/1003");
        q.pop_head();
        uint16_t n2 = make_command(msg, "c1003b", "set_sampling_interval",
                                   "{\"interval_ms\":3600001}", "m1003b");
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n2, "stm32_001", &cv);
        router.submit(cv, msg, n2, 0);
        e = q.head();
        check(e != 0 && strstr(e->payload, "\"error_code\":1003") != 0,
              "interval 3600001 rejected/1003");
        q.pop_head();
        check_eq(g_fwd_count, 0, "out-of-range not forwarded");
    }
    // 端点接受 + 转发 + 时序预算（4200 ms，TV-CMD-024）
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c-timing", "set_sampling_interval",
                                  "{\"interval_ms\":3600000}", "mtiming");
        CommandValidation cv;
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n, "stm32_001", &cv);
        router.submit(cv, msg, n, 0); // t=0 发送 attempt1
        check_eq(g_fwd_count, 1, "valid command forwarded");
        check_eq((long)g_fwd_seq[0], 0, "first frame transport seq=0");
        // UART COMMAND 帧结构校验（含 CRC 与 payload 内容）
        check(g_fwd_last_len >= 11 && g_fwd_last[0] == 0xAA && g_fwd_last[1] == 0x55 &&
                  g_fwd_last[2] == 0x01 && g_fwd_last[3] == 0x10,
              "UART frame header");
        uint16_t plen = (uint16_t)(g_fwd_last[7] | (g_fwd_last[8] << 8));
        uint16_t crc_calc = crc16_modbus(g_fwd_last + 2, (uint16_t)(7 + plen));
        uint16_t crc_rx = (uint16_t)(g_fwd_last[9 + plen] | (g_fwd_last[10 + plen] << 8));
        check_eq((long)crc_calc, (long)crc_rx, "UART frame CRC valid");
        g_fwd_last[9 + plen] = 0;
        check(strstr((const char*)g_fwd_last + 9, "\"command_id\":\"c-timing\"") != 0 &&
                  strstr((const char*)g_fwd_last + 9, "\"interval_ms\":3600000") != 0,
              "UART COMMAND payload content");

        router.tick(1199); // 未到 1200
        check_eq(g_fwd_count, 1, "no resend before 1200ms");
        router.tick(1200); // 进入 300ms 间隔
        check_eq(g_fwd_count, 1, "no resend during gap");
        router.tick(1499);
        check_eq(g_fwd_count, 1, "no resend before gap end");
        router.tick(1500); // attempt2（seq=1）
        check_eq(g_fwd_count, 2, "resend at 1500ms");
        check_eq((long)g_fwd_seq[1], 1, "resend increments transport seq (UART 2.1)");
        router.tick(2700); // attempt2 超时 → 间隔
        check_eq(g_fwd_count, 2, "no resend2 before 2700+300");
        router.tick(3000); // attempt3（seq=2）
        check_eq(g_fwd_count, 3, "resend at 3000ms");
        check_eq((long)g_fwd_seq[2], 2, "attempt3 seq=2");
        router.tick(4199);
        check(q.empty(), "no timeout before 4200ms");
        router.tick(4200); // 耗尽 → timeout/1006
        const OutboundQueue::Entry* e = q.head();
        check(e != 0 && strstr(e->payload, "\"result\":\"timeout\"") != 0 &&
                  strstr(e->payload, "\"error_code\":1006") != 0 &&
                  strstr(e->payload, "\"command_id\":\"c-timing\"") != 0,
              "timeout/1006 published at 4200ms");
        check(strstr(e->payload, "\"timestamp_utc_ms\":1795750000000") != 0 &&
                  strstr(e->payload, "\"gateway_uptime_ms\":") != 0,
              "timeout response carries both time fields (3.2 matrix)");
        q.pop_head();
        check(!router.busy(), "pipeline released after timeout");
        check(router.cache_contains("c-timing"), "timeout response cached (TV-CMD-023)");
        check_eq((long)stats.timeout_responses, 1, "timeout counter");

        // 幂等：重复 c-timing → 重发缓存响应（同一 message_id），不再转发 UART
        uint16_t n2 = make_command(msg, "c-timing", "set_sampling_interval",
                                   "{\"interval_ms\":3600000}", "mtiming-dup");
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n2, "stm32_001", &cv);
        router.submit(cv, msg, n2, 10000);
        check_eq(g_fwd_count, 3, "duplicate command NOT re-forwarded (MQTT 11)");
        e = q.head();
        check(e != 0 && strstr(e->payload, "\"result\":\"timeout\"") != 0,
              "duplicate republishes cached response");
        char mid_a[128];
        const char* m1 = strstr(e->payload, "\"message_id\":\"");
        strncpy(mid_a, m1 ? m1 + 14 : "?", 60);
        mid_a[m1 && strstr(mid_a, "\"") ? (size_t)(strstr(mid_a, "\"") - mid_a) : 63] = 0;
        char mid_b[128];
        q.pop_head();
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n2, "stm32_001", &cv);
        router.submit(cv, msg, n2, 20000);
        e = q.head();
        const char* m2 = e ? strstr(e->payload, "\"message_id\":\"") : 0;
        strncpy(mid_b, m2 ? m2 + 14 : "?", 60);
        mid_b[m2 && strstr(mid_b, "\"") ? (size_t)(strstr(mid_b, "\"") - mid_b) : 63] = 0;
        check_str(mid_b, mid_a, "duplicate republish keeps same message_id");
        if (e) q.pop_head();
    }
}

// ---- 正常完成路径（RESPONSE 直传 + applied + 查询关联 + 串行丢弃）-----------
static void test_command_completion() {
    section("cmd-completion");
    g_fwd_count = 0; // 上一个测试段的全局计数清零
    OutboundQueue q;
    q.reset();
    PayloadCodec codec;
    codec.begin();
    GatewayStats stats;
    stats.reset();
    CommandRouter router;
    router.begin(fwd_capture, 0, &q, router_log_capture, 0, msgid_seq, ts_fixed,
                 uptime_walk, &codec, &stats, "stm32_001");

    // set_sampling 成功：applied 直传
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c-ok", "set_sampling_interval",
                                  "{\"interval_ms\":8000}", "mok");
        CommandValidation cv;
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n, "stm32_001", &cv);
        router.submit(cv, msg, n, 0);
        check_eq(g_fwd_count, 1, "forwarded once");
        const char* resp =
            "{\"command_id\":\"c-ok\",\"result\":\"success\",\"error_code\":0,"
            "\"message\":\"sampling interval updated\",\"applied\":{\"interval_ms\":8000}}";
        check(codec.validate(MSG_RESPONSE, (const uint8_t*)resp, (uint16_t)strlen(resp)),
              "UART RESPONSE valid");
        router.on_uart_frame(MSG_RESPONSE, (const uint8_t*)resp, (uint16_t)strlen(resp),
                             100);
        const OutboundQueue::Entry* e = q.head();
        check(e != 0 && strstr(e->payload, "\"result\":\"success\"") != 0 &&
                  strstr(e->payload, "\"applied\":{\"interval_ms\":8000}") != 0 &&
                  strstr(e->payload, "\"command_id\":\"c-ok\"") != 0,
              "success response with applied passthrough");
        q.pop_head();
        check(!router.busy(), "released");
    }
    // STM32 rejected（1003）直传
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c-rej", "set_sampling_interval",
                                  "{\"interval_ms\":2500}", "mrej");
        CommandValidation cv;
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n, "stm32_001", &cv);
        router.submit(cv, msg, n, 0);
        const char* resp =
            "{\"command_id\":\"c-rej\",\"result\":\"rejected\",\"error_code\":1003,"
            "\"message\":\"interval_ms=2500 out of range\"}";
        codec.validate(MSG_RESPONSE, (const uint8_t*)resp, (uint16_t)strlen(resp));
        router.on_uart_frame(MSG_RESPONSE, (const uint8_t*)resp, (uint16_t)strlen(resp),
                             100);
        const OutboundQueue::Entry* e = q.head();
        check(e != 0 && strstr(e->payload, "\"error_code\":1003") != 0 &&
                  strstr(e->payload, "\"result\":\"rejected\"") != 0,
              "STM32 rejection passthrough");
        q.pop_head();
    }
    // 查询关联：get_device_info → DEVICE_INFO 平铺 data
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c-q1", "get_device_info", "{}", "mq1");
        CommandValidation cv;
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n, "stm32_001", &cv);
        router.submit(cv, msg, n, 0);
        const char* di =
            "{\"device_id\":\"stm32_001\",\"device_model\":\"STM32F103C8T6\","
            "\"firmware_version\":\"1.0.0\",\"protocol_version\":\"1.0\","
            "\"capabilities\":{\"sampling_interval_min_ms\":2000,"
            "\"sampling_interval_max_ms\":3600000,\"sampling_interval_default_ms\":5000},"
            "\"sensors\":[{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\"}]}";
        codec.validate(MSG_DEVICE_INFO, (const uint8_t*)di, (uint16_t)strlen(di));
        router.on_uart_frame(MSG_DEVICE_INFO, (const uint8_t*)di, (uint16_t)strlen(di),
                             100);
        const OutboundQueue::Entry* e = q.head();
        check(e != 0 && strstr(e->payload, "\"result\":\"success\"") != 0 &&
                  strstr(e->payload, "\"error_code\":0") != 0 &&
                  strstr(e->payload, "\"message\":\"ok\"") != 0,
              "query success envelope");
        check(strstr(e->payload, "\"data\":{\"device_model\":\"STM32F103C8T6\"") != 0 &&
                  strstr(e->payload, "\"mcu_uptime_ms\"") == 0 &&
                  strstr(e->payload, "\"device_id\":\"stm32_001\",\"device_model\"") == 0,
              "query data flat (device_id dropped, no uptime)");
        q.pop_head();
        check(!router.busy(), "query released");
    }
    // get_sensor_status → SENSOR_STATUS（uptime 更名 mcu_uptime_ms）
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c-q2", "get_sensor_status", "{}", "mq2");
        CommandValidation cv;
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n, "stm32_001", &cv);
        router.submit(cv, msg, n, 0);
        const char* ss =
            "{\"device_id\":\"stm32_001\",\"uptime_ms\":1234567,\"sensors\":["
            "{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\",\"status\":\"ok\","
            "\"error_code\":0}]}";
        codec.validate(MSG_SENSOR_STATUS, (const uint8_t*)ss, (uint16_t)strlen(ss));
        router.on_uart_frame(MSG_SENSOR_STATUS, (const uint8_t*)ss, (uint16_t)strlen(ss),
                             100);
        const OutboundQueue::Entry* e = q.head();
        check(e != 0 && strstr(e->payload, "\"data\":{\"mcu_uptime_ms\":1234567") != 0,
              "sensor_status data renamed mcu_uptime_ms");
        q.pop_head();
    }
    // 串行丢弃（§11 / TV-CMD-025）：busy 期间到达的命令不响应
    {
        uint8_t msg[600];
        uint16_t n = make_command(msg, "c-busy", "set_sampling_interval",
                                  "{\"interval_ms\":3000}", "mbusy");
        CommandValidation cv;
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n, "stm32_001", &cv);
        router.submit(cv, msg, n, 0);
        check(router.busy(), "pipeline busy");
        uint16_t n2 = make_command(msg, "c-busy2", "get_device_info", "{}", "mbusy2");
        validate_mqtt_command("iot/v1/devices/stm32_001/command", msg, n2, "stm32_001", &cv);
        router.submit(cv, msg, n2, 50); // busy 期间到达（含 device 不匹配同理）
        check_eq((long)stats.commands_discarded_busy, 1, "busy arrival discarded");
        check(q.empty(), "busy arrival not responded");
        // 完成 busy 命令
        const char* resp =
            "{\"command_id\":\"c-busy\",\"result\":\"success\",\"error_code\":0,"
            "\"message\":\"ok\",\"applied\":{\"interval_ms\":3000}}";
        codec.validate(MSG_RESPONSE, (const uint8_t*)resp, (uint16_t)strlen(resp));
        router.on_uart_frame(MSG_RESPONSE, (const uint8_t*)resp, (uint16_t)strlen(resp),
                             200);
        q.pop_head();
        // 之前被丢弃的 c-busy2 已不在缓存（未处理）
        check(!router.cache_contains("c-busy2"), "discarded command not cached");
    }
}

// ---- 事件限频 / 心跳看门狗 / 错帧率窗口 / 队列策略 --------------------------
struct BusCapture {
    EventTypeId types[32];
    char messages[32][128];
    int n;
    void reset() { n = 0; }
};
static BusCapture g_bus_log;
static void bus_capture(void* /*ctx*/, EventTypeId type, const char* message) {
    if (g_bus_log.n < 32) {
        g_bus_log.types[g_bus_log.n] = type;
        strncpy(g_bus_log.messages[g_bus_log.n], message, 127);
        g_bus_log.messages[g_bus_log.n][127] = 0;
        g_bus_log.n++;
    }
}

static void test_event_bus_and_watchdog() {
    section("event-watchdog");
    EventBus bus;
    bus.begin(bus_capture, 0);
    g_bus_log.reset();

    // 限频边界（TV-MQTT-035）：59999 抑制、60000 允许
    check(bus.publish(EV_TYPE_PUBLISH_FAILED, "p1", 0), "publish_failed t=0 allowed");
    check(!bus.publish(EV_TYPE_PUBLISH_FAILED, "p2", 59999), "59999 suppressed");
    check(bus.publish(EV_TYPE_PUBLISH_FAILED, "p3", 60000), "60000 allowed");
    check(!bus.publish(EV_TYPE_PUBLISH_FAILED, "p4", 119999), "119999 suppressed");
    check(bus.publish(EV_TYPE_PUBLISH_FAILED, "p5", 120000), "120000 allowed");
    // 非限频类型不受影响
    check(bus.publish(EV_TYPE_WIFI_CONNECTED, "w1", 1), "non-limited always allowed");
    // recovered 复位（uart_error_rate_recovered 复位 uart_error_rate_high）
    check(bus.publish(EV_TYPE_UART_ERROR_RATE_HIGH, "h1", 200000), "high allowed");
    bus.publish(EV_TYPE_UART_ERROR_RATE_RECOVERED, "rec", 250000); // 复位
    check(bus.publish(EV_TYPE_UART_ERROR_RATE_HIGH, "h2", 250001),
          "recovered resets limiter state");
    check_eq((long)g_bus_log.n, 7, "event count (suppressed triggers not published)");

    // 心跳看门狗（TV-MQTT-037）：恰 30000 不触发；30001 触发；恢复复位
    HeartbeatMonitor hb;
    hb.begin(0, 30000);
    bool edge = false;
    hb.tick(29999, &edge);
    check(!edge && !hb.is_lost(), "no lost at 29999");
    hb.tick(30000, &edge);
    check(!edge, "no lost at exactly 30000 (strict >)");
    hb.tick(30001, &edge);
    check(edge && hb.is_lost(), "lost at 30001");
    hb.tick(40000, &edge);
    check(!edge, "no duplicate lost edge");
    bool recovered = false;
    hb.on_valid_heartbeat(40001, &recovered);
    check(recovered, "recovered edge on next heartbeat");
    check(!hb.is_lost(), "monitor rearmed");

    // CR-T02-8（真机回归）：心跳到达后，同一轮循环用**较旧**的 now 快照巡检
    // 不得回绕误判。真机现象 = 每 10 s 一对 recovered/lost，遥测节拍正常。
    hb.tick(40000, &edge);
    check(!edge && !hb.is_lost(), "stale now snapshot after heartbeat: no lost");
    hb.tick(40001, &edge);
    check(!edge && !hb.is_lost(), "same-ms tick after heartbeat: no lost");
    hb.tick(40001 + 30000, &edge);
    check(!edge, "exactly timeout from heartbeat: still no lost");
    hb.tick(40001 + 30001, &edge);
    check(edge && hb.is_lost(), "lost only after timeout+1 from heartbeat");
}

static void test_error_window() {
    section("error-window");
    EventBus bus;
    bus.begin(bus_capture, 0);
    g_bus_log.reset();
    // 60 秒滚动窗口：某秒内灌 12 错帧 → 下一次评估（60s 处）触发 high
    uint32_t total = 0;
    bus.on_second_tick(total, 0); // 建立基线（秒 0）
    for (int s = 1; s < 60; ++s) {
        if (s == 30) total += 12;
        bus.on_second_tick(total, (uint32_t)(s * 1000));
    }
    bus.eval_error_rate(0); // 对齐（首个调用不评估）
    bus.eval_error_rate(60000);
    check_eq((long)g_bus_log.n, 1, "high published once");
    check(g_bus_log.types[0] == EV_TYPE_UART_ERROR_RATE_HIGH, "high event type");
    // 下一窗口恢复
    for (int s = 60; s < 120; ++s) bus.on_second_tick(total, (uint32_t)(s * 1000));
    bus.eval_error_rate(120000);
    check_eq((long)g_bus_log.n, 2, "recovered published");
    check(g_bus_log.types[1] == EV_TYPE_UART_ERROR_RATE_RECOVERED, "recovered type");
    // buffer_overflow 不计入（frame_errors 已排除——由调用方口径保证，见 gw_types）
}

static void test_queue_policy() {
    section("queue-policy");
    OutboundQueue q;
    q.reset();

    // oversize 拒绝
    static char big[GW_TXQ_ENTRY_CAP + 10];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    check(!q.push(QC_TELEMETRY, big, (uint16_t)strlen(big), 0), "oversize rejected");
    check_eq((long)q.counters.tx_dropped_oversize, 1, "oversize counter");

    // 6 槽 telemetry 上限：推 8 条 → 淘汰最旧 2 条，队列保持 6 条
    char small[16];
    strcpy(small, "{\"t\":1}");
    for (int i = 0; i < 8; ++i) check(q.push(QC_TELEMETRY, small, 8, (uint32_t)i), "tel push");
    check_eq((long)q.count(), 6, "telemetry capped at 6 slots");
    check_eq((long)q.counters.tx_dropped_telemetry, 2, "evicted 2 oldest telemetry");
    // FIFO 顺序：最旧两条已淘汰，队首为第 3 条（enq_ms=2）
    check_eq((long)q.head()->enq_ms, 2, "oldest surviving telemetry");

    // 关键类入队（有空位）：response/event 直接入队到保留槽
    check(q.push(QC_RESPONSE, "{\"r\":1}", 7, 100), "response enqueued (reserved slot)");
    check(q.push(QC_RESPONSE, "{\"r\":2}", 7, 101), "second response enqueued");
    check_eq((long)q.count(), 8, "queue now full");
    // 满载：关键类丢新
    check(!q.push(QC_RESPONSE, "{\"r\":3}", 7, 102), "response dropped when full");
    check_eq((long)q.counters.tx_dropped_response, 1, "response drop counter");
    check(!q.push(QC_EVENT, "{\"e\":1}", 7, 103), "event dropped when full");
    check_eq((long)q.counters.tx_dropped_event, 1, "event drop counter");
    // 满载：telemetry 淘汰最旧后入队（telemetry 槽仍 6）
    check(q.push(QC_TELEMETRY, small, 8, 104), "telemetry evicts oldest when full");
    check_eq((long)q.counters.tx_dropped_telemetry, 3, "one more tel evicted");
    check_eq((long)q.head()->enq_ms, 3, "oldest telemetry advanced");

    // status 合并：入队后再入队 → 替换且只 1 条
    OutboundQueue q2;
    q2.reset();
    check(q2.push(QC_STATUS, "{\"s\":1}", 7, 0), "status queued");
    uint16_t before = q2.count();
    check(q2.push(QC_STATUS, "{\"s\":2}", 7, 1), "status coalesced");
    check_eq((long)q2.count(), (long)before, "status merged to single slot");
    check_eq((long)q2.counters.tx_dropped_status_replaced, 1, "status replaced counter");
    check_eq(strncmp(q2.head()->payload, "{\"s\":2}", 7), 0, "status newest payload");

    // 堆应急闸门（ADR-0004 §3.3）：需要淘汰/满载时 telemetry 一律丢新
    OutboundQueue q3;
    q3.reset();
    for (int i = 0; i < 8; ++i) q3.push(QC_TELEMETRY, small, 8, (uint32_t)i);
    check_eq((long)q3.counters.tx_dropped_telemetry, 2, "baseline evictions");
    q3.set_heap_emergency(true);
    check(!q3.push(QC_TELEMETRY, small, 8, 99), "emergency telemetry drop-newest");
    check_eq((long)q3.counters.tx_dropped_telemetry, 3, "emergency drop counted");
    // 关键类不受应急影响（仍有空位即入队）
    check(q3.push(QC_RESPONSE, "{\"r\":4}", 7, 100), "critical enqueues in emergency (free slot)");
    q3.set_heap_emergency(false);
    check(q3.push(QC_TELEMETRY, small, 8, 101), "telemetry evicts again after emergency off");
    check_eq((long)q3.counters.tx_dropped_telemetry, 4, "post-emergency eviction counted");

    // A2（ADR-0004 §11）：满载且无既有 status → 新 status 丢弃计 tx_dropped_status
    //（真实丢失），tx_dropped_status_replaced 保持 0
    OutboundQueue q4;
    q4.reset();
    for (int i = 0; i < 6; ++i) q4.push(QC_TELEMETRY, small, 8, (uint32_t)i);
    q4.push(QC_RESPONSE, "{\"r\":1}", 7, 100);
    q4.push(QC_RESPONSE, "{\"r\":2}", 7, 101); // 满：6 tel + 2 rsp
    check_eq((long)q4.count(), 8, "q4 full for status test");
    check(!q4.push(QC_STATUS, "{\"s\":9}", 7, 102), "status dropped when full, no existing");
    check_eq((long)q4.counters.tx_dropped_status, 1, "A2 status real-drop counter");
    check_eq((long)q4.counters.tx_dropped_status_replaced, 0, "A2 replaced counter untouched");

    // A1（ADR-0004 §11）：recovered 置换排队中的 lost（同类置换、位置保留、
    // 不计丢失、计数 tx_recovered_replaces_lost）
    OutboundQueue q5;
    q5.reset();
    const char* lost_env = "{\"event_type\":\"stm32_heartbeat_lost\"}";
    const char* other_env = "{\"event_type\":\"wifi_connected\"}";
    check(q5.push(QC_EVENT, lost_env, (uint16_t)strlen(lost_env), 0,
                  (uint8_t)EV_TYPE_STM32_HEARTBEAT_LOST),
          "lost event queued with meta");
    check(q5.push(QC_EVENT, other_env, (uint16_t)strlen(other_env), 1,
                  (uint8_t)EV_TYPE_WIFI_CONNECTED),
          "other event queued");
    check_eq((long)q5.count(), 2, "two events queued");
    // 无损放弃路径
    char* rs = q5.replace_event_begin((uint8_t)EV_TYPE_STM32_HEARTBEAT_LOST);
    check(rs != 0, "replace begin finds queued lost");
    q5.replace_event_abort();
    check_eq((long)q5.count(), 2, "abort leaves queue intact");
    check(strstr(q5.head()->payload, "heartbeat_lost") != 0, "abort preserves lost entry");
    // 置换路径
    rs = q5.replace_event_begin((uint8_t)EV_TYPE_STM32_HEARTBEAT_LOST);
    check(rs != 0, "replace begin again");
    const char* rec_env = "{\"event_type\":\"stm32_heartbeat_recovered\"}";
    memcpy(rs, rec_env, strlen(rec_env));
    check(q5.replace_event_commit((uint16_t)strlen(rec_env),
                                  (uint8_t)EV_TYPE_STM32_HEARTBEAT_RECOVERED),
          "replace commit");
    check_eq((long)q5.count(), 2, "replace keeps count (in-place)");
    check_eq((long)q5.counters.tx_recovered_replaces_lost, 1, "A1 replace counter");
    check_eq((long)q5.counters.tx_dropped_event, 0, "A1 no loss counted");
    check(strstr(q5.head()->payload, "heartbeat_recovered") != 0,
          "replaced entry at original FIFO position");
    // 置换后 meta 更新为 recovered 类型（同对二次置换不可再命中 lost）
    check(q5.replace_event_begin((uint8_t)EV_TYPE_STM32_HEARTBEAT_LOST) == 0,
          "no stale lost meta after replace");
    // 无排队 lost → NULL（回退现行丢新路径）
    OutboundQueue q6;
    q6.reset();
    check(q6.replace_event_begin((uint8_t)EV_TYPE_STM32_HEARTBEAT_LOST) == 0,
          "replace begin returns NULL when absent");
}
