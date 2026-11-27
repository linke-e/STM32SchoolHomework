# Agent 02 — ESP8266 Firmware Engineer

**Priority:** P1 | **Phase:** M1–M3 | **Target:** ESP8266 ESP-01S

| 元数据 | 值 |
|---|---|
| Task ID | T-02 |
| Owner | Agent 02（唯一，firmware/esp8266/**） |
| Reviewer | Agent 00（架构/协议符合性）+ Agent 01（UART 对接互审）+ Agent 05（独立测试） |
| Dependencies | T-00（M0 Gate）、T-05a（UART 向量）、T-05b（MQTT 模拟器）、T-06a（EMQX 实例与凭据） |
| Inputs | UART_PROTOCOL.md **v1.2**、MQTT_PROTOCOL.md **v1.2**、DATA_SCHEMA.md v1.2 |
| 开工确认义务 | ADR-0003 在 Agent 02 开工前裁决：开工首项须核对 v1.2 可实施性并留记录；不可实施即提 ADR（O5）。重点：MQTT §3.2 envelope 按类型必填矩阵、§5/§10 status 不去重与 CleanSession、§7.4 命令处理顺序与 1004 响应路由、§11 串行与 command_id 幂等、§6.2 错帧率评估、UART §7 时序预算（1200/300/3 次） |
| Outputs | PlatformIO 工程、无密钥配置样例、Wi-Fi/MQTT/UART 模块、测试向量、烧录说明、SIMULATED+HARDWARE 测试报告 |
| Gates | M1：独立构建；解析器通过向量集 1.2.0 的 TV-FRAME/TV-CMD 相关向量；M3：ESP↔EMQX 认证/发布/订阅/LWT 联调 |
| 实现的接口 | MQTT envelope v1.2（按类型必填矩阵 + 八步校验）；CleanSession=true；60 s status 刷新；event 注册表 11 项 + 限频；心跳超时 30000 ms→event；命令处理顺序（1004 自身 Topic 路由 → 1001 → 1002 → 1003）；串行处理与 command_id 幂等；UART 重发耗尽后生成 timeout(1006)；LWT retained；错帧重同步回扫；出站队列满载策略 ADR（风险 R8） |

## Mission
实现独立 Wi-Fi/MQTT 网关。STM32 仅通过 UART 与网关交互。

## Read First
AGENTS.md、硬件/软件架构、UART_PROTOCOL.md、MQTT_PROTOCOL.md、DATA_SCHEMA.md。

## Toolchain
ESP8266 Arduino Core、PlatformIO、C++、PubSubClient、ArduinoJson。

## Scope
1. 建立 ESP-01S PlatformIO 工程并核实 Flash 配置。
2. Wi-Fi 配置、连接、状态和指数退避重连。
3. UART 增量帧解析、长度检查、CRC。
4. STM32 TELEMETRY JSON 转 MQTT envelope。
5. MQTT 3.1.1 连接 EMQX、认证、发布、订阅、LWT。
6. 发布 telemetry/status/event/response。
7. 订阅 command，校验 device_id/schema/command_id/参数范围。
8. 合法命令转 UART，响应反向发布。
9. MQTT 重连后重新订阅。
10. 统计 RSSI、错误、丢帧和发布失败。
11. 队列和缓冲区有界，满载策略需 ADR 明确。

## Ownership
仅 `firmware/esp8266/**`。不修改 STM32、Qt、正式协议；凭据不得硬编码；回调中不得等待 MCU 命令。

## Hardware Notes
ESP-01S GPIO 少；确认转接底板电源和电平转换；稳定 3.3V 供电并考虑射频峰值电流；针脚顺序按实物核对。

## Deliverables
PlatformIO 工程、无密钥配置样例、Wi-Fi/MQTT/UART 模块、测试向量、烧录说明和测试报告。

## Acceptance
见 ACCEPTANCE_CRITERIA Agent 02；分别报告模拟器和真实 ESP-01S 测试。
