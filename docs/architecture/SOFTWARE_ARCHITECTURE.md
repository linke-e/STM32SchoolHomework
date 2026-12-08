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

**联调中确认的实现约定（2026-12-08 补充）：**

- **传感器样本交给发送函数之前，必须先拷贝到连续的数组**（`smgr_snapshot()`）。`smgr_sample()` 返回的是各传感器条目内部的地址，彼此不相邻，不能当作数组使用。把它的返回值当数组基址，会让每帧里第二个传感器的数据出错（CR-T01-54）。宿主测试里有两道检查防止改回这种写法。
- **出站检查**（`entry_integrity`）：传感器条目的标识或状态不合法时，改写为合法的占位条目后再发送（ADR-0007）。
- **栈水位设施**（`app_stack_guard`）：启动时把 2560 字节的栈区填成 0xA5，运行后读出内存，从栈底向上找到第一个不是 0xA5 的字节，它到栈顶的距离就是历史最深用量。目前实测 696 字节。
- **调试串口**（PA2，115200）：只发送、不接收，输出启动自检结果和少量事件日志。

扩展接口建议使用 C 函数表/统一结构；跨模块输出必须符合 DATA_SCHEMA.md。避免大型 JSON 库，使用有界序列化。

## 3. ESP8266 模块
WiFiManager、UartTransport、FrameParser、PayloadCodec、MqttManager、CommandRouter、GatewayState。网络回调只做轻量校验和入队，不等待 UART 命令完成。主循环必须规律执行 MQTT 网络循环并避免长时间阻塞。

**联调中确认的实现约束（2026-12-08 补充）：**

- **延续栈只有 4 KB**。遥测从 UART 帧到 MQTT 发布的这条路径调用较深，途中使用大的局部数组会导致栈溢出、网关反复重启（CR-T02-7）。把延续栈加大到 8 KB 的做法实测会导致 Wi-Fi 连不上，所以只能靠减少这条路径上的栈用量来解决。
- **静态内存占用约为 80%**，新增静态缓冲区之前要先核算。
- **心跳看门狗**（`heartbeat_monitor`）：超过 30 秒收不到 STM32 的心跳就报告链路丢失。比较时间时必须使用当场读取的时钟，并防止无符号数回绕造成的误判（CR-T02-8）。
- **MQTT 客户端开始工作前必须设置 Broker 的地址和端口**，否则会去连接 0.0.0.0，而且没有任何报错（CR-T02-5）。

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
- **Qt 的 MQTT 客户端对象必须在它的使用线程里创建**，创建之后不能再转给别的线程。构造之后再转线程时，连接过程不会发出任何数据，程序也不会报错（CR-T03-4）。
- **页面对服务对象的持有方式由对象的生存期决定**：在界面组装函数里创建的临时对象，不能被页面长期引用，否则程序会在运行中崩溃（CR-T03-3）。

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

**验证结果（ADR-0005）**：实际使用 Qt 6.11.2，工具集为 MSVC 14.52；Qt MQTT 6.11.2 由本项目自行构建后装入 Qt 目录；SQLite 驱动可用。

## 8. 启动配置（Qt 程序）

Qt 程序启动时读取 Broker 的地址、端口和账号。读取位置是 `C:\Users\<用户名>\AppData\Local\stm32-iot\qt-app\qt-app.ini`；也可以在启动时用 `--config <文件路径>` 指定。找不到配置文件时，程序会弹出"配置错误"对话框并退出，对话框里写明了它查找的路径（2026-12-08 更新；此前程序会用默认账号去连接，界面上只显示"未连接"）。

数据库的位置由配置里的 `database/path` 决定，默认是 `data/telemetry.db`。相对路径一律按**程序所在的目录**解析，与程序是从哪个目录启动的无关（2026-12-08 更新，CR-T03-7）。没有配置日志文件时，日志默认写到 `C:\Users\<用户名>\AppData\Local\stm32-iot\qt-app\logs\qt-app.log`。

程序的状态栏显示收到的消息数、丢弃数、入库数和失败数。
