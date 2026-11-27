# 软件架构

## 1. 分层架构

```mermaid
%%{init: {"theme":"base","themeVariables":{"background":"#000000","primaryColor":"#000000","primaryTextColor":"#ffffff","primaryBorderColor":"#ffffff","lineColor":"#ffffff","secondaryColor":"#000000","secondaryTextColor":"#ffffff","secondaryBorderColor":"#ffffff","tertiaryColor":"#000000","tertiaryTextColor":"#ffffff","tertiaryBorderColor":"#ffffff","clusterBkg":"#000000","clusterBorder":"#ffffff","edgeLabelBackground":"#000000","titleColor":"#ffffff"}}}%%
flowchart TB
    subgraph MCU["STM32 Firmware / Keil"]
      APP["Application: acquisition / command"]
      SM["Sensor Manager"]
      DRV["DHT22 / BH1750 Drivers"]
      UART["UART Protocol + CRC"]
      APP --> SM --> DRV
      APP <--> UART
    end
    subgraph GW["ESP8266 Firmware / Arduino Core"]
      WIFI["WiFi Manager"]
      U["UART Frame Parser"]
      ROUTER["Gateway / Command Router"]
      MQTT["MQTT Client"]
      WIFI --> MQTT
      U <--> ROUTER
      ROUTER <--> MQTT
    end
    subgraph PC["Qt Desktop"]
      UI["Presentation: Widgets"]
      BIZ["Business / Use Cases"]
      DOMAIN["Domain Models"]
      INFRA["MQTT / SQLite / Config / Logging"]
      UI --> BIZ --> DOMAIN
      BIZ <--> INFRA
    end
    UART <-->|"UART"| U
    MQTT <-->|"MQTT"| INFRA
```

## 2. STM32 模块
- BSP：GPIO、I2C、UART、定时器。
- Sensor Drivers：DHT22、BH1750。
- Sensor Manager：传感器注册、采样、状态和统一接口。
- Acquisition Scheduler：非阻塞采样调度。
- UART Transport：DMA/中断、发送队列和有界接收缓冲。
- UART Protocol：帧编解码、长度校验、CRC。
- Command Handler：采样周期等设备命令。
- Device Manager：device_id、序列号和状态。

扩展接口建议使用 C 函数表/统一结构；跨模块输出必须符合 DATA_SCHEMA.md。避免大型 JSON 库，使用有界序列化。

## 3. ESP8266 模块
WiFiManager、UartTransport、FrameParser、PayloadCodec、MqttManager、CommandRouter、GatewayState。网络回调只做轻量校验和入队，不等待 UART 命令完成。主循环必须规律执行 MQTT 网络循环并避免长时间阻塞。

## 4. Qt 分层
- Presentation：MainWindow、Dashboard、Devices、History、Alarms、Settings。
- Business：TelemetryUseCase、DeviceStatusUseCase、CommandUseCase、HistoryQueryUseCase。
- Domain：Device、Sensor、Metric、Telemetry、Command、Alarm。
- Infrastructure：MqttService、ProtocolParser、Repositories、DatabaseManager、MigrationRunner、Config、Logger。

## 5. Qt 线程规则
- UI 在主线程。
- MQTT QObject 在所属线程中使用，跨线程通过 signals/slots 传递值对象。
- QSqlDatabase 连接按线程创建，不跨线程共享。
- 历史查询和 CSV 导出异步或分批执行。
- UI 更新使用 queued signal/slot 等线程安全机制。

## 6. Qt 目录建议
```text
desktop/qt-app/
├── CMakeLists.txt
├── src/
│   ├── main.cpp
│   ├── presentation/
│   ├── business/
│   ├── domain/
│   ├── infrastructure/
│   │   ├── mqtt/
│   │   ├── protocol/
│   │   ├── database/
│   │   ├── logging/
│   │   └── config/
│   └── common/
├── resources/
└── tests/
```

## 7. 依赖核查
Qt 6.0 的 Qt MQTT、Qt Charts 是需单独确认安装的模块；SQLite SQL driver 也必须在目标环境验证。Agent 03 在 M0 做兼容性构建验证，未经 ADR 不得擅自更换 MQTT 库。
