# 系统总体架构

**版本：** 1.0.1 | **状态：** Frozen Baseline | **范围：** V1.0 单采集节点

> 协议细节的权威来源是 `docs/protocol/`（v1.2）与 `docs/database/`；本文与协议文档冲突时以协议文档为准。v1.0.1：§7 幂等表述补充 status 例外（ADR-0003）。

## 1. 系统目标
STM32 负责传感器采集与设备侧控制；ESP8266 作为独立网络网关负责 Wi-Fi、MQTT；EMQX 提供本地消息代理；Qt 桌面程序负责数据接收、展示、查询、控制和持久化。V1.0 只部署一个节点，但协议、Topic、数据库和领域模型必须保留 device_id。

## 2. 技术基线

| 层级 | 技术 | 本机相关开发环境 |
|---|---|---|
| MCU | STM32F103C8T6 |  |
| STM32 | Keil MDK 5、STM32CubeMX、CMSIS、HAL | Keil5`E:\keil5\UV4`,STM32CubeMX-6.18.1`E:\STM32CubeMX-6.18.1\STM32CubeMX.exe` |
| 无线模块 | ESP8266 ESP-01S | ESP8266 Arduino Core`E:\keil5\esp8266-3.1.2` |
| ESP 固件 | 自定义固件、ESP8266 Arduino Core、PlatformIO | VSCode(PlatformIO插件)`D:\Microsoft VS Code\Code.exe` |
| 传感器 | DHT22、BH1750FVI |
| MCU—网关 | UART 115200 8N1 |
| 消息 | MQTT 3.1.1 | MQTTX_CLI`D:\BuildRequire\MQTT\MQTTX_CLI_BIN\mqttx.exe` |
| Broker | 本地 EMQX | EMQX_desk`D:\BuildRequire\MQTT\EMQX_Desktop\MQTTX.exe`,emqx`D:\BuildRequire\MQTT\emqx` |
| 桌面端 | Qt 6.0 Widgets / C++ | QT_Creator`D:\BuildRequire\Qt`,VisualStudio`D:\Visual Studio 2026\VS\Common7\IDE` |
| 数据库 | SQLite | SQLite系`D:\BuildRequire\SQLite` |
| 调试 | MQTTX、ST-Link、串口工具 | XCOM`E:\keil5\XCOM V2.6\XCOM V2.6.exe` |

## 3. 系统上下文

```mermaid
%%{init: {"theme":"base","themeVariables":{"background":"#000000","primaryColor":"#000000","primaryTextColor":"#ffffff","primaryBorderColor":"#ffffff","lineColor":"#ffffff","secondaryColor":"#000000","secondaryTextColor":"#ffffff","secondaryBorderColor":"#ffffff","tertiaryColor":"#000000","tertiaryTextColor":"#ffffff","tertiaryBorderColor":"#ffffff","clusterBkg":"#000000","clusterBorder":"#ffffff","edgeLabelBackground":"#000000","titleColor":"#ffffff"}}}%%
flowchart LR
    S["DHT22 / BH1750FVI"] --> M["STM32F103C8T6"]
    M <-->|"UART framed JSON"| E["ESP8266 ESP-01S"]
    E <-->|"Wi-Fi / MQTT 3.1.1"| B["Local EMQX"]
    B <-->|"MQTT"| Q["Qt 6.0 Widgets"]
    Q --> DB[("SQLite")]
    X["MQTTX"] <-->|"MQTT test client"| B
    O["Operator"] --> Q
```

## 4. 端到端数据流

```mermaid
%%{init: {"theme":"base","themeVariables":{"background":"#000000","primaryColor":"#000000","primaryTextColor":"#ffffff","primaryBorderColor":"#ffffff","lineColor":"#ffffff","secondaryColor":"#000000","secondaryTextColor":"#ffffff","secondaryBorderColor":"#ffffff","tertiaryColor":"#000000","tertiaryTextColor":"#ffffff","tertiaryBorderColor":"#ffffff","clusterBkg":"#000000","clusterBorder":"#ffffff","edgeLabelBackground":"#000000","titleColor":"#ffffff"}}}%%
sequenceDiagram
    participant S as Sensors
    participant M as STM32
    participant E as ESP8266
    participant B as EMQX
    participant Q as Qt Desktop
    participant D as SQLite
    S->>M: Read measurement
    M->>M: Validate / sequence
    M->>E: UART frame
    E->>E: Frame and CRC validation
    E->>B: Publish telemetry QoS 1
    B->>Q: Deliver telemetry
    Q->>Q: Parse / validate / deduplicate
    Q->>D: Persist measurement
    Q->>Q: Update dashboard and charts
```

## 5. 控制链路

```mermaid
%%{init: {"theme":"base","themeVariables":{"background":"#000000","primaryColor":"#000000","primaryTextColor":"#ffffff","primaryBorderColor":"#ffffff","lineColor":"#ffffff","secondaryColor":"#000000","secondaryTextColor":"#ffffff","secondaryBorderColor":"#ffffff","tertiaryColor":"#000000","tertiaryTextColor":"#ffffff","tertiaryBorderColor":"#ffffff","clusterBkg":"#000000","clusterBorder":"#ffffff","edgeLabelBackground":"#000000","titleColor":"#ffffff"}}}%%
sequenceDiagram
    participant U as Operator
    participant Q as Qt
    participant B as EMQX
    participant E as ESP8266
    participant M as STM32
    U->>Q: Change sampling interval
    Q->>B: Publish command QoS 1
    B->>E: Deliver command
    E->>E: Validate topic and payload
    E->>M: UART COMMAND frame
    M->>M: Validate and apply
    M-->>E: UART RESPONSE frame
    E-->>B: Publish response
    B-->>Q: Deliver response
    Q-->>U: Show result
```

## 6. 职责边界

### STM32
传感器驱动、采样调度、数据有效性判断、设备运行时间和序列号、UART 编解码/CRC、命令执行与响应。不实现 Wi-Fi、MQTT、SQLite 或 Qt。

### ESP8266
Wi-Fi 连接和重连、UART 帧解析、CRC 校验、UART JSON 与 MQTT JSON 转换、MQTT 发布订阅、LWT、命令转发、网络时间补充。不负责传感器采样，Qt 关闭时仍应独立运行。

### EMQX
MQTT 接入、认证、Topic ACL 和消息路由。V1.0 不依赖 EMQX 专有 API 或规则引擎，保证 Broker 可替换。

### Qt
MQTT 接收、JSON 校验、数据模型转换、幂等处理、SQLite、历史查询、实时仪表盘、曲线、告警和命令交互。不直接访问 STM32 UART。

## 7. 可靠性和安全
- telemetry QoS 1、retain=false；status QoS 1、retain=true。
- ESP8266 设置 LWT offline，连接后发布 retained online。
- QoS 1 允许重复投递，接收端必须幂等：Qt 对 telemetry/event/response 按 message_id 幂等；status 不做 message_id 去重（遗嘱 message_id 在一次会话内固定），以最后到达者为准。
- Wi-Fi/MQTT 使用指数退避重连。
- UART 错帧后必须重新同步。
- SQLite 批量事务写入，失败必须记录。
- EMQX 使用专用 MQTT 账号和 Topic ACL；不在公网开放无认证 MQTT。
- V1.0 不承诺无限离线缓存，ESP8266 队列有界；队列满策略由 ADR 明确。

## 8. V1.0 范围
**Must Have：** DHT22/BH1750 采集、UART 双向通信、ESP Wi-Fi/MQTT、EMQX、Qt 实时监控、SQLite 历史、采集周期远程修改、设备在线状态、CSV 导出、断线恢复和日志。

**Out of Scope：** 多节点 UI、云端、手机 App、Web 平台、OTA、复杂自动化规则、多租户。不得因此破坏多设备扩展接口。

## 9. 系统验收
真实硬件完成：传感器 → STM32 → UART → ESP8266 → Wi-Fi → EMQX → Qt → SQLite → UI。模拟器用于模块开发，不能代替最终硬件验收。
