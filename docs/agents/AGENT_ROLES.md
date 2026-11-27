# Agent 角色与代码所有权

**版本：** 1.0.1 | **修订日期：** 2026-11-27

| ID | 角色 | 交付 |
|---|---|---|
| 00 | Architect / Tech Lead | 架构、协议、接口、ADR、任务管理 |
| 01 | STM32 Firmware | STM32 采集固件 |
| 02 | ESP8266 Firmware | Wi-Fi/MQTT 网关固件 |
| 03 | Qt Infrastructure | MQTT、解析、SQLite、配置、日志 |
| 04 | Qt UI & Business | Widgets 页面、业务用例、交互 |
| 05 | QA & Test | UART/MQTT 模拟器、自动化测试、报告 |
| 06 | Integration & Release | EMQX 部署、集成、发布、系统验收 |

## 文件所有权
- Agent 00：docs/**、ADR、AGENTS.md。
- Agent 01：firmware/stm32/**。
- Agent 02：firmware/esp8266/**。
- Agent 03：desktop/qt-app/src/infrastructure/**、经指定的 domain 模型、数据库迁移。
- Agent 04：desktop/qt-app/src/presentation/**、business/**。
- Agent 05：tools/simulators/**、tests/**。
- Agent 06：deploy/**、release/**、集成脚本和报告。

根级构建文件、共享协议和公共头文件由 Agent 00 指定维护者。

## 报告存放归属（v1.0.1 澄清）
- `docs/reports/**`：Agent 00 架构/Gate 审查报告（所有权随 docs/** 归 Agent 00）。
- `release/reports/**`：Agent 06 集成/系统/稳定性测试报告（所有权随 release/**）。
- 模块 SIMULATED/HARDWARE 测试报告随各 Agent 交付物存放于其所有权目录。

## 审查关系
- Agent 00 审查架构、协议和公共接口。
- Agent 01/02 互审 UART 对接。
- Agent 03/04 互审 Qt API 对接。
- Agent 05 独立验证，不以实现者自测替代。
- Agent 06 负责端到端集成，模块内部缺陷退回对应 Owner。

任何 Agent 不得因接口不合适而直接修改其他 Agent 目录；必须提交接口变更申请。
