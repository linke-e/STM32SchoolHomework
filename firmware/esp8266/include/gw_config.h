#pragma once
// ============================================================================
// gw_config.h — 网关配置（非密钥可调项）。
//
// 密钥（Wi-Fi SSID/密码、MQTT 主机/账号/密码）一律放 gw_secrets.h（.gitignore，
// 从 gw_secrets.sample.h 复制填写）。本文件可无条件编译：无 gw_secrets.h 时以
// 占位符构建（此时严禁连网），保证宿主测试与无密钥分发可构建。
//
// 依据：MQTT_PROTOCOL.md v1.2、UART_PROTOCOL.md v1.2、DATA_SCHEMA.md v1.2、
//       ADR-0004（出站队列策略，Proposed）、docs/KICKOFF_CONFIRMATION.md（R10 预算）
// ============================================================================

// ---- 密钥装载（gw_secrets.h 不入库） -------------------------------------
#if __has_include("gw_secrets.h")
#define GW_HAVE_SECRETS 1
#include "gw_secrets.h"
#else
#define GW_HAVE_SECRETS 0
// 占位符：仅为可构建性。真实值必须由 gw_secrets.h 提供。
#define GW_WIFI_SSID "CHANGE_ME_SSID"   
#define GW_WIFI_PASS "CHANGE_ME_PASSWORD"   
#define GW_MQTT_HOST "192.168.0.102" // PC 局域网 IP；禁止 localhost/127.0.0.1（MQTT §1）
#define GW_MQTT_PORT 1883
#define GW_MQTT_USER "CHANGE_ME_USER"
#define GW_MQTT_PASS "CHANGE_ME_PASSWORD"
#endif

// ---- 设备身份 --------------------------------------------------------------
// V1.0 单节点，但实现不得硬编码单设备假设（MQTT §2）；device_id 必须符合
// DATA_SCHEMA §1：^[a-z0-9_][a-z0-9_-]{0,31}$ 精确整串匹配。
#ifndef GW_DEVICE_ID
#define GW_DEVICE_ID "stm32_001"
#endif
#ifndef GW_DEVICE_MODEL
#define GW_DEVICE_MODEL "ESP8266-GW-01" // 网关自身型号（status.firmware_version 用）
#endif
#ifndef GW_FIRMWARE_VERSION
#define GW_FIRMWARE_VERSION "1.0.0"
#endif

// ---- UART（STM32 链路，UART_PROTOCOL §1）----------------------------------
#define GW_UART_BAUD 115200 // 8N1，3.3V；UART0 = GPIO1(TX)/GPIO3(RX)，与烧录共用
// 诊断日志走 UART1 TX-only（GPIO2），避免污染 STM32 帧流（开工记录 O2/O6）。
#define GW_LOG_UART1_BAUD 115200

// ---- MQTT（MQTT_PROTOCOL §1/§2）-------------------------------------------
#define GW_MQTT_KEEPALIVE_S 30   // 默认 30 s，可配 15–120 s
#define GW_MQTT_CLEAN_SESSION true // 冻结（两端）
// PubSubClient socket 超时（CONNACK/packet 读等待，CR-T02-5 自查项）：
// 局域网 CONNACK 毫秒级；取小值缩短 Broker 半开（TCP 通但无响应）时的
// 主循环阻塞窗口（R12 观测项的伴随缓解）。
#define GW_MQTT_SOCKET_TIMEOUT_S 4
// status 刷新：60 s，可配 10–3600 s（MQTT §1）
#define GW_STATUS_PERIOD_MS 60000UL
#ifndef GW_STATUS_PERIOD_MS_LIMIT_CHECK
static_assert(GW_STATUS_PERIOD_MS >= 10000UL && GW_STATUS_PERIOD_MS <= 3600000UL,
              "status period must be 10-3600 s");
#endif

// ---- 心跳看门狗（MQTT §9）-------------------------------------------------
#define GW_HEARTBEAT_TIMEOUT_MS 30000UL // 严格大于才触发；可配置

// ---- 命令时序（UART §7 / MQTT §11，冻结）----------------------------------
#define GW_CMD_ATTEMPT_WAIT_MS 1200UL // 自 COMMAND 发送完毕起算
#define GW_CMD_RESEND_GAP_MS 300UL    // 上次等待超时后到重发之间
#define GW_CMD_MAX_ATTEMPTS 3         // 同一 command_id 最多 3 次（重发 2 次）
// 最坏 3*1200 + 2*300 = 4200 ms < Qt 超时 5000 ms（INTERFACE_CONTRACTS）

// ---- Wi-Fi/MQTT 重连退避（MQTT §10）---------------------------------------
#define GW_BACKOFF_INITIAL_MS 1000UL
#define GW_BACKOFF_MAX_MS 60000UL

// ---- 采样周期命令范围（MQTT §8，冻结含端点）--------------------------------
#define GW_INTERVAL_MIN_MS 2000L
#define GW_INTERVAL_MAX_MS 3600000L

// ---- 事件限频（MQTT §6.2，冻结）-------------------------------------------
#define GW_EVENT_RATELIMIT_MS 60000UL

// ---- UART 错帧率窗口（MQTT §6.2，冻结）------------------------------------
#define GW_ERR_WINDOW_BUCKETS 60   // 60 秒滚动窗口，1 秒一桶
#define GW_ERR_RATE_THRESHOLD 10   // 窗口错帧数 ≥10 → uart_error_rate_high

// ---- 缓冲与队列（R10 预算 + ADR-0004；实测 RAM 报告后修剪，见测试报告）----
#define GW_RING_SIZE 2048            // UART 接收环形缓冲（≥1024，UART §2）
#define GW_FEED_CHUNK_MAX 256        // 每次 feed 给解析器的最大字节数（限制回扫 pending）
#define GW_PENDING_SIZE 1024         // 解析器回扫待处理队列
#define GW_STAGED_CAP 525            // 单帧暂存上限（最大帧 523 + 余量）
#define GW_TXQ_DEPTH 8               // 出站队列深度（ADR-0004 §3.1）
#define GW_TXQ_ENTRY_CAP 1024        // 单条目预算：最大 envelope ≈170+515=685 B，1.5× 余量
#define GW_TXQ_TELEMETRY_SLOTS 6     // telemetry 可占槽数（保留 2 槽给关键类，ADR-0004）
#define GW_CMDCACHE_DEPTH 16         // command_id 幂等缓存（MQTT §11，冻结 16 条）
// 查询响应 data 缓存池（R10 修订，见 RPT-T02-003 §CR-T02-1）：元数据 16 条全缓存，
// data 存入 4 槽独立 LRU 池——近期完成的查询可重发（TV-CMD-023 语义）；被逐出
// 或超 512 B 的条目按 §11"否则丢弃并记录"处理（重复到达不再转发 UART）。
#define GW_CMDCACHE_DATA_CAP 512     // 单条 data 上限
#define GW_CMDCACHE_DATA_SLOTS 4     // data 池槽数（4×512=2048 B）
#define GW_MQTT_BUF_SIZE 1280        // PubSubClient 缓冲（最大发布 ≈700 B + Topic/QoS 开销）
#define GW_HEAP_WATERMARK_LOW 8000   // 堆水位闸门（ADR-0004 §3.3；按实测余量校准）
#define GW_HEAP_WATERMARK_OK 10000
#define GW_CMD_INBOX_DEPTH 3         // MQTT 回调 → 主循环的命令收件箱（有界）

// 发布放弃规则（ADR-0004 §3.2）：MQTT §6.1 publish_failed 的网关侧定义
#define GW_PUB_MAX_ATTEMPTS 3
#define GW_PUB_MAX_AGE_MS 15000UL

// ---- NTP ------------------------------------------------------------------
#ifndef GW_NTP_SERVER_1
#define GW_NTP_SERVER_1 "pool.ntp.org"
#endif
#ifndef GW_NTP_SERVER_2
#define GW_NTP_SERVER_2 "time.nist.gov"
#endif
// 局域网无外网时 NTP 不可达 → timestamp_utc_ms 必须为 null（MQTT §3.1，不得伪造）。
