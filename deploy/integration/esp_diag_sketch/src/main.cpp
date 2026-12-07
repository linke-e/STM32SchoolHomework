/**
 * esp_diag_sketch — 阶梯负载诊断固件 v2（Agent 06 集成工具）
 *
 * 目的：定位"网关重启循环"的死亡机理（2026-12-05，模组/底板已排除后）。
 * 方法：阶梯式增加射频负载，每 2s 打一条带 uptime 的存活心跳；
 *       每次启动首先读 ESP.getResetReason()——上一次死亡的原因芯片自带记录：
 *         Brownout Detector = 掉电复位（供电塌陷实锤）
 *         Hardware Watchdog = 固件挂死
 *         External System   = RST 针脚被拉（EN/RST 链路噪声）
 *         Software/System   = 软件复位
 *
 * 阶梯：
 *   STAGE 0  WiFi.begin → 等关联（期间零 TCP）
 *   STAGE 1  仅关联保持 30s（零 TCP——隔离"关联后空闲射频"与"连接突发"）
 *   STAGE 2  TCP connect broker:1883 每 5s ×6（30s 小突发）
 *   STAGE 3  TCP connect 每 2s ×30（60s 中突发）
 *   STAGE 4  TCP connect 每 1s 持续（重载，直至死亡或人工停止）
 *
 * 通过 UART0 (GPIO1) 115200 输出——诊断固件专用，与网关固件（日志走 GPIO2）不同。
 * 观察接线：CH340 TX→底板RX、RX←底板TX（= 烧录接线），但 GPIO0 悬空/接高（正常启动）。
 * 烧录：GPIO0→GND + pio run -t upload -p <COM>；诊断运行：拔掉 GPIO0 跳线后上电。
 */
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include "gw_secrets.h"

static uint8_t broker_oct[4] = {192, 168, 0, 102};
static int stage = 0;
static uint32_t stage_t0 = 0;
static uint32_t next_beat = 0;
static uint32_t next_tcp = 0;
static int tcp_count = 0;

static void parse_ipv4(const char *s, uint8_t *out) {
    unsigned int a, b, c, d;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) == 4) {
        out[0] = (uint8_t)a; out[1] = (uint8_t)b;
        out[2] = (uint8_t)c; out[3] = (uint8_t)d;
    }
}

static void beat(const char *note) {
    Serial.printf("[%8lu] alive s%d rssi=%d heap=%lu %s\n",
                  millis(), stage, WiFi.RSSI(),
                  (unsigned long)ESP.getFreeHeap(), note);
}

static void try_tcp(const char *label) {
    IPAddress ip(broker_oct[0], broker_oct[1], broker_oct[2], broker_oct[3]);
    WiFiClient c;
    c.setTimeout(3000);
    unsigned long t0 = millis();
    bool ok = c.connect(ip, GW_MQTT_PORT);
    Serial.printf("[%8lu] tcp %s:%u -> %s (%lu ms)\n",
                  millis(), label, (unsigned)GW_MQTT_PORT,
                  ok ? "CONNECTED" : "FAIL", millis() - t0);
    if (ok) c.stop();
}

void setup() {
    Serial.begin(115200);
    delay(100);
    Serial.printf("\n[diag] boot reset_reason=%s | %s\n",
                  ESP.getResetReason().c_str(), ESP.getResetInfo().c_str());
    parse_ipv4(GW_MQTT_HOST, broker_oct);
    Serial.printf("[diag] ssid=%s broker=%s:%u stage_plan=0:assoc 1:idle30 2:tcp@5s 3:tcp@2s 4:tcp@1s\n",
                  GW_WIFI_SSID, GW_MQTT_HOST, (unsigned)GW_MQTT_PORT);
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(GW_WIFI_SSID, GW_WIFI_PASS);
    stage = 0;
    stage_t0 = millis();
    next_beat = millis() + 2000;
}

void loop() {
    uint32_t now = millis();

    // 2s 存活心跳（贯穿所有阶段）
    if ((int32_t)(now - next_beat) >= 0) {
        next_beat = now + 2000;
        wl_status_t st = WiFi.status();
        if (st != WL_CONNECTED) {
            beat("wifi=waiting");
        } else {
            beat("");
        }
    }

    switch (stage) {
    case 0: // 等关联
        if (WiFi.status() == WL_CONNECTED) {
            stage = 1; stage_t0 = now; next_tcp = now + 30000;
            Serial.printf("[%8lu] [STAGE 1] wifi ok ip=%s — idle hold 30s (no TCP)\n",
                          now, WiFi.localIP().toString().c_str());
        }
        break;

    case 1: // 仅关联保持 30s
        if (WiFi.status() != WL_CONNECTED) {
            stage = 0;
            Serial.printf("[%8lu] [STAGE 1] wifi LOST — back to stage 0\n", now);
            break;
        }
        if ((int32_t)(now - next_tcp) >= 0) {
            stage = 2; stage_t0 = now; tcp_count = 0; next_tcp = now + 5000;
            Serial.printf("[%8lu] [STAGE 2] 30s idle survived — tcp every 5s x6\n", now);
        }
        break;

    case 2: // TCP 每 5s ×6
        if (WiFi.status() != WL_CONNECTED) { stage = 0; break; }
        if ((int32_t)(now - next_tcp) >= 0) {
            try_tcp("broker");
            ++tcp_count;
            next_tcp = now + 5000;
            if (tcp_count >= 6) {
                stage = 3; stage_t0 = now; tcp_count = 0; next_tcp = now + 2000;
                Serial.printf("[%8lu] [STAGE 3] 6x5s survived — tcp every 2s x30\n", now);
            }
        }
        break;

    case 3: // TCP 每 2s ×30
        if (WiFi.status() != WL_CONNECTED) { stage = 0; break; }
        if ((int32_t)(now - next_tcp) >= 0) {
            try_tcp("broker");
            ++tcp_count;
            next_tcp = now + 2000;
            if (tcp_count >= 30) {
                stage = 4; stage_t0 = now; next_tcp = now + 1000;
                Serial.printf("[%8lu] [STAGE 4] 30x2s survived — tcp every 1s forever\n", now);
            }
        }
        break;

    case 4: // TCP 每 1s 持续
        if (WiFi.status() != WL_CONNECTED) { stage = 0; break; }
        if ((int32_t)(now - next_tcp) >= 0) {
            try_tcp("broker");
            next_tcp = now + 1000;
        }
        break;
    }
}
