# 基于 STM32 的物联网数据采集上位机系统

STM32 采集温湿度和光照数据，经 ESP8266 通过 MQTT 发到本机的 EMQX，再由 Qt 桌面程序接收、入库、展示，并支持远程修改采集周期。

![仪表盘](desktop\qt-app\src\presentation\docs\screenshots\01_dashboard.png)

## 系统架构

```mermaid
flowchart LR
    S["DHT22 / BH1750"] --> M["STM32F103C8T6"]
    M <-->|UART| E["ESP8266<br/>ESP-01S"]
    E <-->|Wi-Fi / MQTT| B["EMQX"]
    B <-->|MQTT| Q["Qt 桌面程序"]
    Q --> DB[("SQLite")]
```

| 层 | 做法 |
|---|---|
| 采集节点 | STM32F103C8T6，Keil MDK 5 与 STM32CubeMX，C 语言 |
| 网关 | ESP8266 ESP-01S，自定义固件，ESP8266 Arduino Core 3.1.2，PlatformIO |
| 消息代理 | EMQX 6.3.3（Docker 部署），MQTT 3.1.1 |
| 上位机 | Qt 6 Widgets（实测 6.11.2），C++20，SQLite |

STM32 只负责采样、校验和串口收发。ESP8266 负责 Wi-Fi 和 MQTT，即使上位机关闭也能独立运行。Qt 程序不直接访问串口，所有数据都经过 MQTT。

## 功能

**采集节点（STM32）**

- 读取 DHT22 的温度和湿度、BH1750 的光照度，周期上报，默认 5 秒一次。
- 串口帧带有 CRC-16 校验，出错后能重新同步。
- 接收"修改采集周期"的命令并返回执行结果。
- 每隔一段时间发送心跳；某个传感器失效时，其余传感器的数据照常上报。

**网关（ESP8266）**

- 解析串口帧，校验 CRC，转换成 MQTT 消息后发布。
- 连接断开后自动重连，采用逐步延长间隔的重试方式。
- 上线时发布"在线"状态，并设置遗嘱消息，异常掉线时由 Broker 发布"离线"。
- 转发上位机的命令，把节点的应答发回上位机。

**上位机（Qt）**

- 仪表盘：温度、湿度、光照的实时数值和曲线，设备在线状态。
- 设备页：设备、固件版本、各传感器的状态。
- 历史页：按设备和时间段查询，支持表格、曲线和 CSV 导出。
- 命令页：修改采集周期，显示等待中、成功、被拒绝、超时四种结果。
- 事件页：网关上下线、链路中断和恢复等事件。
- 设置页：查看 Broker 连接状态，修改连接配置。
- 数据保存到 SQLite；重复收到的消息不会重复入库。

## 硬件与接线

| 器件 | 用途 |
|---|---|
| STM32F103C8T6 最小系统板 | 采集节点 |
| ESP-01S（ESP8266）及转接底板 | 网关 |
| DHT22 | 温湿度传感器 |
| BH1750 | 光照传感器 |
| ST-Link | 烧录和调试 STM32 |
| USB 转串口模块（CH340） | 查看日志、烧录 ESP8266 |

| 连接 | 说明 |
|---|---|
| STM32 PA9 → 底板 RX，底板 TX → STM32 PA10 | 串口，115200 8N1，3.3V 电平 |
| DHT22 DATA → STM32 PB0 | 单总线 |
| STM32 PB6 → BH1750 SCL，PB7 → SDA | I²C，100 kHz |
| STM32 5V → 底板 VCC | 网关供电，峰值电流按 500 mA 预留 |
| STM32 3.3V → DHT22、BH1750 | 传感器供电 |
| 所有模块共地 | 公共地 |

路由器需要使用 WPA2 加密。ESP8266 不支持 WPA3，而且连接失败时没有任何提示。

运行、测试、烧录三种状态的完整接线表见 [`firmware/接线表.md`](firmware/接线表.md)，接线总表和上电调试顺序见 [`docs/architecture/M3_WIRING_ASSEMBLY.md`](docs/architecture/M3_WIRING_ASSEMBLY.md)。

## 通信协议

**串口帧（STM32 与 ESP8266 之间）**

帧头 `AA 55`，随后是版本号、消息类型、帧序号、负载长度和 JSON 负载，末尾是 CRC-16/MODBUS 校验。负载最长 512 字节。详见 [`docs/protocol/UART_PROTOCOL.md`](docs/protocol/UART_PROTOCOL.md)。

**MQTT 主题**

根前缀是 `iot/v1/devices/{device_id}/`。

| 主题 | 方向 | 用途 |
|---|---|---|
| `telemetry` | 网关 → 上位机 | 遥测数据 |
| `status` | 网关 → 上位机 | 在线状态（保留消息） |
| `event` | 网关 → 上位机 | 网关和链路事件 |
| `command` | 上位机 → 网关 | 命令 |
| `response` | 网关 → 上位机 | 命令的应答 |

消息的 JSON 字段、错误码和数据库表结构见 [`docs/protocol/`](docs/protocol/) 和 [`docs/database/`](docs/database/)。协议中保留了 `device_id`，当前只部署一个节点。

## 目录结构

```
firmware/
├── stm32/          STM32 固件（Keil 工程）和宿主测试
├── esp8266/        ESP8266 网关固件（PlatformIO 工程）和测试
└── 接线表.md        运行、测试、烧录三种状态的接线表
desktop/qt-app/
├── src/
│   ├── infrastructure/  MQTT 连接、数据校验、SQLite、配置、日志
│   ├── business/        设备注册、遥测监控、历史查询、命令
│   └── presentation/    主窗口和六个页面、界面主题
├── config/              配置文件模板
└── tests/               Qt 自动测试
deploy/
├── emqx/                EMQX 的 Docker 部署和账号配置
├── integration/         联调和浸泡测试脚本
└── Qt_Deployment_Guide.md  Qt 程序的部署说明
docs/
├── architecture/        系统架构、软件架构、硬件架构、接线总表
├── protocol/            串口协议、MQTT 协议、数据结构定义
├── database/            数据库表结构
├── decisions/ADR/       架构决策记录（ADR）
├── development/         构建与调试说明
├── agents/              分工规则、任务书、验收标准
└── reports/             问题记录、复核记录和证据
tests/                   协议测试向量、测试运行脚本和测试报告
tools/simulators/        模拟器
```

## 构建与运行

1. **启动 EMQX**：按 [`deploy/emqx/README.md`](deploy/emqx/README.md) 用 Docker 启动，并创建 MQTT 账号。
2. **烧录 STM32 固件**：用 Keil MDK 5 打开 `firmware/stm32/` 下的工程，编译后通过 ST-Link 烧录。
3. **烧录网关固件**：在 `firmware/esp8266/include/` 下，把 `gw_secrets.sample.h` 复制为 `gw_secrets.h` 并填写 Wi-Fi 和 MQTT 的信息，然后用 PlatformIO 编译和烧录。步骤见 [`firmware/esp8266/docs/FLASHING.md`](firmware/esp8266/docs/FLASHING.md)。
4. **编译 Qt 程序**：需要 Qt 6（最低 6.2）和 CMake，Qt MQTT 模块需要单独构建。方法见 [`docs/development/BUILD_AND_DEBUG.md`](docs/development/BUILD_AND_DEBUG.md)。
5. **配置并运行 Qt 程序**：把 `desktop/qt-app/config/qt-app.ini.example` 复制为 `qt-app.ini`，放到 `%LOCALAPPDATA%\stm32-iot\qt-app\` 目录下并填写 Broker 的地址和账号，然后运行 `qt_app.exe`。详见 [`deploy/Qt_Deployment_Guide.md`](deploy/Qt_Deployment_Guide.md)。

构建环境和工具链版本的说明见 [`docs/architecture/SYSTEM_ARCHITECTURE.md`](docs/architecture/SYSTEM_ARCHITECTURE.md)。

## 测试

| 测试 | 规模 | 结果 |
|---|---|---|
| Qt 自动测试 | 16 项 | 全部通过 |
| STM32 宿主测试 | 29 项，另有 32 项协议测试向量 | 全部通过 |
| 网关宿主测试 | 269 项 | 全部通过 |
| 硬件联调 | 8 个步骤 | 全部通过 |
| 连续运行 | 9 小时，6484 帧遥测 | 没有丢帧 |

- 硬件联调的复核记录：[`docs/reports/REVIEW_M3-001_m3_gate_closure.md`](docs/reports/REVIEW_M3-001_m3_gate_closure.md)
- 连续运行测试报告：[`tests/reports/RPT-T05-006_soak9h_report.md`](tests/reports/RPT-T05-006_soak9h_report.md)
- 连续运行的复核记录：[`docs/reports/REVIEW_M4-001_soak9h.md`](docs/reports/REVIEW_M4-001_soak9h.md)

## 已知限制

- 目前只部署一个采集节点。
- 网关的空闲内存没有测量。
- 光照传感器做过短时验证，没有做长时间的验证。
- 连续运行测试只在夜间进行过，期间光照读数一直为 0。
- Qt 程序只在 Windows 10 上验证过。

## 文档

| 内容 | 位置 |
|---|---|
| 系统架构、软件架构、硬件架构 | [`docs/architecture/`](docs/architecture/) |
| 串口协议、MQTT 协议、数据结构定义 | [`docs/protocol/`](docs/protocol/) |
| 数据库表结构 | [`docs/database/`](docs/database/) |
| 架构决策记录（ADR） | [`docs/decisions/ADR/`](docs/decisions/ADR/) |
| 构建与调试说明 | [`docs/development/BUILD_AND_DEBUG.md`](docs/development/BUILD_AND_DEBUG.md) |
| 部署说明 | [`deploy/Qt_Deployment_Guide.md`](deploy/Qt_Deployment_Guide.md) |
| 验收标准 | [`docs/agents/ACCEPTANCE_CRITERIA.md`](docs/agents/ACCEPTANCE_CRITERIA.md) |
| 问题记录与复核记录 | [`docs/reports/`](docs/reports/) |
