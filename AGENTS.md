# AGENTS.md — 加载锚点（维护者：Agent 00）

> 2026-11-28 文档结构调整：正式规则文件移至 `docs/agents/AGENTS.md`。
> 本根文件仅作为 Coding Agent 的**自动加载锚点**；正式规则以 [docs/agents/AGENTS.md](docs/agents/AGENTS.md) 为唯一权威（内容未变），冲突时以正式文件为准。

## 强制规则摘要（约束力以正式文件为准）
- 所有权：Agent 00 = docs/**、AGENTS.md、ADR；01 = firmware/stm32/**；02 = firmware/esp8266/**；03 = desktop/qt-app/src/infrastructure/**（+指定 domain/迁移）；04 = presentation/**、business/**；05 = tools/simulators/**、tests/**；06 = deploy/**、release/**。
- UART 帧、MQTT Topic/JSON、错误码、数据库主键、Qt 公共 API 的任何修改必须走 ADR（docs/decisions/ADR/README.md）。
- 测试状态词汇仅允许 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE；SIMULATED 与 HARDWARE 必须区分。
- 模块验收由指定 Reviewer + Agent 00 标记 ACCEPTED，任何 Agent 不得自行宣布验收通过。
- 开工前必读：docs/agents/AGENTS.md、docs/architecture/SYSTEM_ARCHITECTURE.md、docs/agents/ 下各契约文档、本 Agent 任务书及其引用的协议文档。
