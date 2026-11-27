# ADR-0001：V1.0 技术基线与模块职责

- Status: Accepted
- Date: 2026-11-27
- Decision Owner: Project Owner / Agent 00

## Context
需要构建 STM32 传感器采集、ESP8266 Wi-Fi 网关、MQTT Broker、Qt 桌面端和本地数据库。V1.0 单节点，后续可扩展。

## Decisions
1. 主控 STM32F103C8T6。
2. STM32 使用 Keil MDK 5 + STM32CubeMX + HAL/CMSIS。
3. ESP8266 使用 ESP-01S，自定义固件，ESP8266 Arduino Core。
4. STM32 与 ESP8266 为独立采集/网关架构，通过 UART 通信。
5. ESP8266 负责 Wi-Fi/MQTT，STM32 不实现 MQTT。
6. Broker 使用本地 EMQX。
7. 上位机 Qt 6.0 Widgets。
8. 数据库 SQLite。
9. MQTTX 作为独立调试客户端。
10. Git Monorepo + 多 Agent 文件所有权。

## Consequences
UART/MQTT 协议必须先冻结；STM32、ESP 和 Qt 可独立模拟测试；Qt 不直接访问 UART；Broker 可替换；Qt MQTT/Charts/SQLite driver 需在 M0 验证；ESP-01S 转接板电气能力需实物核对。

## Revisit
只有实测证明工具链、硬件资源或明确需求导致现方案不可行时，才通过新 ADR 修改。
