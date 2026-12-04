/**
 * esp_diag_sketch — CR-T02-5 取证固件（Agent 06 集成工具）
 *
 * 每 5 秒输出一轮：
 *   [cfg]  目标 Broker IP:PORT
 *   [net]  WiFi.status / localIP / gateway / mask / DNS / RSSI / freeHeap
 *   [tcp]  两路 connect 结果：broker:1883 与 router:80（区分"全 TCP 坏"与"目标特定坏"）
 *
 * 通过 UART0 (GPIO1) 115200 输出——诊断固件专用，与网关固件（日志走 GPIO2）不同。
 * 烧录与观察同口：CH340 TX->RXD、RX<-TXD。
 */
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include "gw_secrets.h"

static const uint32_t kBrokerIp = 0;   // 由 GW_MQTT_HOST 解析
static uint32_t broker_ip_u32 = 0;
static uint32_t router_ip_u32 = 0;     // 网关地址 = 路由器（用于对照 TCP）

static uint8_t broker_oct[4] = {192, 168, 0, 102};
static uint8_t router_oct[4] = {192, 168, 0, 1};

static void parse_ipv4(const char *s, uint8_t *out) {
    unsigned int a, b, c, d;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) == 4) {
        out[0] = (uint8_t)a; out[1] = (uint8_t)b;
        out[2] = (uint8_t)c; out[3] = (uint8_t)d;
    }
}

void print_net_block(uint32_t now) {
    wl_status_t st = WiFi.status();
    Serial.printf("[%8lu] status=%d ip=%s gw=%s mask=%s dns=%s rssi=%d heap=%lu\n",
                  now, (int)st,
                  WiFi.localIP().toString().c_str(),
                  WiFi.gatewayIP().toString().c_str(),
                  WiFi.subnetMask().toString().c_str(),
                  WiFi.dnsIP().toString().c_str(),
                  WiFi.RSSI(), (unsigned long)ESP.getFreeHeap());
}

void try_tcp(const char *label, const uint8_t *oct, uint16_t port) {
    IPAddress ip(oct[0], oct[1], oct[2], oct[3]);
    WiFiClient c;
    c.setTimeout(4000);
    unsigned long t0 = millis();
    bool ok = c.connect(ip, port);
    unsigned long dt = millis() - t0;
    Serial.printf("[%8lu] tcp %s %u.%u.%u.%u:%u -> %s (%lu ms)\n",
                  millis(), label, oct[0], oct[1], oct[2], oct[3], port,
                  ok ? "CONNECTED" : "FAIL", dt);
    if (ok) {
        c.stop();
    }
}

void setup() {
    Serial.begin(115200);
    delay(100);
    parse_ipv4(GW_MQTT_HOST, broker_oct);
    Serial.printf("\n[diag] ssid=%s broker=%s:%u\n", GW_WIFI_SSID, GW_MQTT_HOST, GW_MQTT_PORT);
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(GW_WIFI_SSID, GW_WIFI_PASS);
}

void loop() {
    static uint32_t t_next = 0;
    uint32_t now = millis();
    if (now < t_next) { delay(50); return; }
    t_next = now + 5000;

    wl_status_t st = WiFi.status();
    if (st != WL_CONNECTED) {
        Serial.printf("[%8lu] wifi not connected (status=%d), waiting...\n", now, (int)st);
        return;
    }
    {
        String gw = WiFi.gatewayIP().toString();
        char gwb[20];
        gw.toCharArray(gwb, sizeof(gwb));
        parse_ipv4(gwb, router_oct);
    }

    print_net_block(now);
    try_tcp("router:80", router_oct, 80);
    try_tcp("broker:1883", broker_oct, GW_MQTT_PORT);
}
