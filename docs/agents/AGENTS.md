# AGENTS.md — 全局 Coding Agent 规则

## 项目目标
构建 STM32F103C8T6 + DHT22/BH1750FVI 采集节点，通过 UART 将数据交给 ESP8266 ESP-01S；ESP8266 自定义固件负责 Wi-Fi/MQTT；本地 EMQX 路由消息；Qt 6.0 Widgets 接收、展示并写入 SQLite。

## 强制技术基线
- STM32：Keil MDK 5 + STM32CubeMX + HAL/CMSIS，C 为主。
- ESP8266：ESP8266 Arduino Core，C++，PlatformIO。
- MQTT：3.1.1；Broker：本地 EMQX。
- Qt：6.0 Widgets；Qt MQTT、Qt SQL；Qt Charts 为可选独立模块。
- 数据库：SQLite。
- V1.0 单节点；协议必须保留 device_id。
- 协议文件是 UART/MQTT/数据字段的唯一正式来源。

## 开工前必读
本文件、SYSTEM_ARCHITECTURE.md、AGENT_ROLES.md、INTERFACE_CONTRACTS.md，以及任务书引用的协议文档。若冲突，停止实现并报告 Agent 00。

## 代码所有权
- Agent 00：docs、ADR、架构规范。
- Agent 01：firmware/stm32/**
- Agent 02：firmware/esp8266/**
- Agent 03：desktop/qt-app/src/infrastructure/**、指定的 domain 模型、数据库迁移。
- Agent 04：desktop/qt-app/src/presentation/**、business/**
- Agent 05：tools/simulators/**、tests/**
- Agent 06：deploy/**、release/**、集成脚本和报告。
根构建文件、共享协议文件和公共头文件必须由 Agent 00 指派维护者。

## 接口变更流程
1. 暂停依赖该接口的实现。
2. 提交 ADR，说明问题、提议、兼容性、受影响模块和测试计划。
3. Agent 00 组织相关 Owner 审查。
4. 批准后更新正式文档、版本和测试向量。
5. 通知所有受影响 Agent 后恢复开发。
未经批准不得修改 UART 帧、MQTT Topic、JSON 字段、数据库主键或 Qt 公共 API。

## 工程质量
- 外部输入校验长度、类型、范围和来源。
- 嵌入式缓冲区必须有界，避免内存失控。
- 不在中断或 MQTT 回调中执行长时间阻塞操作。
- Qt UI 线程不得执行网络等待或大批量数据库查询。
- QSqlDatabase 连接不得跨线程共享；每线程单独创建连接。
- 传感器无效值不得伪装为 0。
- MQTT QoS 1 可能重复投递，接收端必须幂等。
- 凭据不提交 Git，日志不得输出明文密码。
- 所有超时和重试必须有明确策略。

## 测试状态
只允许：NOT_RUN、PASS、FAIL、BLOCKED、NOT_APPLICABLE。模拟器测试标注 SIMULATED，真实板卡测试标注 HARDWARE。未执行测试必须是 NOT_RUN。

## 每项任务交付
Task ID、Owner、Dependencies、修改文件、实现说明、公共接口、构建命令及结果、测试命令及结果、未解决问题、风险。

## Definition of Done
实现符合任务范围和接口；构建/测试有真实记录；文档同步；通过指定 Reviewer；由 Agent 00 或授权审查者标记 ACCEPTED。Agent 不得自行宣布验收通过。
