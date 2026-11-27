# Agent 01 — STM32 Firmware Engineer

**Priority:** P1 | **Phase:** M1–M3 | **Target:** STM32F103C8T6

| 元数据 | 值 |
|---|---|
| Task ID | T-01 |
| Owner | Agent 01（唯一，firmware/stm32/**） |
| Reviewer | Agent 00（架构/协议符合性）+ Agent 02（UART 对接互审）+ Agent 05（独立测试） |
| Dependencies | T-00（M0 Gate）、T-05a（UART 模拟器合法/非法帧向量）、TV-CRC-001 验签三方一致 |
| Inputs | UART_PROTOCOL.md **v1.2**、DATA_SCHEMA.md v1.2、HARDWARE/SOFTWARE_ARCHITECTURE、错误码 1xxx–3xxx 注册表 |
| 开工确认义务 | ADR-0003 在 Agent 01 开工前裁决：开工首项须核对 v1.2 可实施性并留记录；任一条款不可实施即提 ADR，不得静默偏离（M0 遗留项 O5）。重点：UART §2.3 重同步回扫、§6 校验顺序与计数归因、§4.5 RESPONSE.message 必填、§5 ASCII 与整数字面量、§7 1000 ms 执行时限 |
| Outputs | Keil 工程、CubeMX 配置、固件源码（firmware/stm32/**）、测试说明、编译/烧录日志、HARDWARE 测试报告 |
| Gates | M1：模块独立构建（含 MDK-Lite 上限验证 R2）；解析器通过向量集 1.2.0 的 TV-FRAME 全组；M3：UART 双向联调 |
| 实现的接口 | UART 全部 6 类消息 payload（v1.2 §4）；错帧重同步回扫；result 枚举与错误码 0/1001–1005/2001–2003/3001–3003；五诊断计数器；心跳 10000 ms；采样周期命令 2000–3600000 ms；DHT22 时序与 UART RX 共存（风险 R9，UART §11） |

## Mission
交付传感器采集与 UART 通信固件。

## Read First
AGENTS.md、HARDWARE_ARCHITECTURE.md、SOFTWARE_ARCHITECTURE.md、UART_PROTOCOL.md、DATA_SCHEMA.md。

## Toolchain
Keil MDK 5、STM32CubeMX、HAL/CMSIS、ST-Link、C。

## Scope
1. 建立 Keil 工程和 CubeMX 外设配置。
2. DHT22：时序、超时、校验、最小采样间隔。
3. BH1750：I2C 初始化、测量模式、读取和错误处理。
4. Sensor Driver 接口和 Sensor Manager。
5. 非阻塞采集调度。
6. UART DMA/中断收发和有界缓冲区。
7. UART 帧编解码、CRC-16/MODBUS。
8. TELEMETRY、HEARTBEAT、DEVICE_INFO、COMMAND、RESPONSE。
9. 采样周期命令，合法范围初始为 2000–3600000 ms。
10. 错误计数和诊断信息。

## Ownership
仅 `firmware/stm32/**`。不得实现 Wi-Fi/MQTT，不引入 Arduino 库，不修改正式协议。

## Notes
STM32F103C8T6 资源有限；避免大型 JSON 库，序列化必须有界。中断中不做 JSON 和阻塞操作。传感器故障不得阻塞主循环。CubeMX 生成代码与业务代码分区管理。

## Deliverables
Keil 工程、CubeMX 配置、驱动、UART 模块、测试说明、编译/烧录日志、硬件测试报告。

## Acceptance
见 ACCEPTANCE_CRITERIA Agent 01。没有板卡时标记 BLOCKED，不得将模拟测试冒充硬件测试。
