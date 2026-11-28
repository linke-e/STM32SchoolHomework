// ============================================================================
// gw_secrets.sample.h — 密钥配置样例（无密钥）。
//
// 使用：复制本文件为 gw_secrets.h 并填入真实值。gw_secrets.h 已加入 .gitignore，
// 严禁提交真实凭据（AGENTS.md：凭据不提交 Git）。
//
// Broker 主机必须是运行 EMQX 的 PC 局域网 IP（如 192.168.1.100），
// 禁止 localhost / 127.0.0.1（MQTT_PROTOCOL §1、deploy/emqx/README.md）。
// 账号使用 deploy/emqx 规划的专用业务账号（非 Dashboard 管理账号）。
// ============================================================================

#define GW_WIFI_SSID "your-wifi-ssid"
#define GW_WIFI_PASS "your-wifi-password"

#define GW_MQTT_HOST "192.168.1.100" // ← 改为 PC 局域网 IP
#define GW_MQTT_PORT 1883            // 开发 1883；跨不可信网络/生产规划 TLS 8883
#define GW_MQTT_USER "gateway01"     // ← EMQX 专用业务账号（带 Topic ACL）
#define GW_MQTT_PASS "change-me-broker-password"
