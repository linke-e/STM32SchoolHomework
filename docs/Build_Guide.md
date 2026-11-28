# IoT Data Collector — 工程文档包

**版本：** V1.2.0 | **状态：** 协议基线 v1.2 冻结；M0 Gate 架构域 PASS，整体 BLOCKED（待 O2/O3/O4） | **设备规模：** 单节点，协议保留多设备扩展

> 2026-11-27 复审：Agent 05 O1 交付审查暴露 v1.1 基线 20 项缺陷（含 3 项严重），协议升版 v1.2（ADR-0003）。详见 `docs/reports/M0_GATE_REVIEW.md`、`docs/reports/REVIEW_T05-001_o1.md`。

## 冻结技术基线

| 子系统 | 技术 |
|---|---|
| 主控 MCU | STM32F103C8T6 |
| STM32 工具链 | Keil MDK 5 + STM32CubeMX + HAL/CMSIS |
| 无线模块 | ESP8266 ESP-01S |
| ESP 固件 | 自定义固件 + ESP8266 Arduino Core |
| ESP 构建 | PlatformIO |
| 传感器 | DHT22、BH1750FVI |
| MCU—网关 | UART 115200 8N1，二进制帧封装 JSON |
| 消息协议 | MQTT 3.1.1 |
| Broker | 本地 EMQX |
| 上位机 | Qt 6.0 Widgets / C++ |
| 数据库 | SQLite / Qt SQL |
| 图表 | Qt Charts（需单独核实安装） |
| 调试 | MQTTX、串口终端、ST-Link |
| 版本管理 | Git Monorepo |

## 文档导航
- `AGENTS.md`：所有 Coding Agent 的强制规则
- `docs/architecture/`：系统、硬件、软件架构
- `docs/protocol/`：UART_PROTOCOL v1.2、MQTT_PROTOCOL v1.2、**DATA_SCHEMA v1.2（ID/指标/状态/错误码/位宽/schema_version 唯一权威注册表）**
- `docs/database/DATABASE_SCHEMA.md`：SQLite 设计 v1.2（复合主键、索引实证、规范性迁移 001 DDL）
- `docs/agents/`：角色、依赖、验收、INTERFACE_CONTRACTS v1.2（[FROZEN]/[PENDING] API 契约）
- `docs/agents/tasks/`：Agent 00–06 独立任务书（元数据块 + v1.2 开工确认义务）
- `docs/development/`：构建调试、测试计划 v1.2（TV-* 向量规范与判据质量要求）
- `docs/decisions/ADR/README.md`：**ADR 流程、索引与审查教训**；同目录 `ADR-TEMPLATE.md`、ADR-0001 基线、ADR-0002 枚举/错误码冻结、ADR-0003 O1 审查裁决与 v1.2
- `docs/decisions/IMPACT_ANALYSIS_TEMPLATE.md`：接口变更影响分析模板；`IMPACT_ANALYSIS_ADR-0003.md` 为实例
- `docs/reports/M0_GATE_REVIEW.md`：**M0 Gate 审查报告**（含复审更正声明、Gate 核对、裁决记录、风险登记册 R1–R11、遗留项）
- `docs/reports/REVIEW_T05-001_o1.md`：**Agent 05 O1 交付审查与整改清单 CR-05**（含设计缺陷实证附录）
- `deploy/emqx/README.md`：EMQX 部署说明（版本固定义务：Agent 06）

## 推荐阅读顺序
1. AGENTS.md
2. SYSTEM_ARCHITECTURE.md
3. AGENT_ROLES.md
4. TASK_DEPENDENCIES.md
5. INTERFACE_CONTRACTS.md
6. 对应 Agent Task Spec
7. 对应协议和开发文档

## 重要实施说明
- 公共接口变更必须提交 ADR。
- 模拟器测试不能冒充真实硬件测试。
- STM32F103C8T6 常见标称资源为 64 KB Flash / 20 KB SRAM；具体板卡和芯片版本必须核实。
- ESP-01S 转接底板的稳压、电平转换能力因商品版本而异，必须实物核对。
