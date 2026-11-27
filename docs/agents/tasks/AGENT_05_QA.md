# Agent 05 — QA & Test Engineer

**Priority:** P0 | **Phase:** M0–M4 持续

| 元数据 | 值 |
|---|---|
| Task ID | T-05 |
| Owner | Agent 05（唯一，tools/simulators/**、tests/**） |
| Reviewer | Agent 00（向量覆盖协议 v1.1）+ 各模块 Owner（缺陷确认） |
| Dependencies | T-00（M0 Gate：协议 v1.1 就绪）；上游模块在开发期接受模拟器注入测试 |
| Inputs | 全部协议 **v1.2**、TEST_PLAN.md v1.2（TV-* 规范）、ACCEPTANCE_CRITERIA.md、ADR-0003、REVIEW_T05-001（整改清单 CR-05） |
| Outputs | UART/MQTT 模拟器、TV-* 测试向量集、测试脚本、SIMULATED/HARDWARE 报告、缺陷复现步骤 |
| Gates | M0 遗留项 O1：**PASS（v1.1 范围，RPT-T05-001）**；**O1′（M1 Gate 前置）**：按 REVIEW_T05-001 §5 整改并把向量集升至 1.2.0，提交 RPT-T05-002，经 Agent 00 复核后标记 ACCEPTED |
| 整改任务 | CR-05-01～20（docs/reports/REVIEW_T05-001_o1.md）：P0 = CR-05-01/02/03/12/13/14；P1 = 其余对齐项与 RPT-T05-002；P2 = 卫生项。判据是实现方的裁决依据：发现 faithful 实现与参考期望不一致时如实上报，不得为凑期望修改实现或向量 |
| 实现的接口 | 向量覆盖（v1.2）：TV-CRC-001 验签 0x4B37；TV-FRAME-*（重同步回扫、五计数器归因、半帧/粘连/超限）；TV-PAYLOAD-*（位宽/字面量/ASCII/上限）；TV-MQTT-*（envelope 必填矩阵、status 不去重、查询响应 data）；TV-CMD-*（处理顺序、键集精确匹配、幂等、时序预算）；TV-DB-*（v1.2 结构、查询计划、逐 metric 拒收） |

## Mission
提供可重复的模拟器和测试体系，使各模块在没有真实硬件或其他模块时也能开发和验收。

## Read First
AGENTS.md、所有协议、ACCEPTANCE_CRITERIA.md、TEST_PLAN.md。

## Scope
1. UART Simulator：合法遥测/心跳/设备信息/响应。
2. UART Simulator：分片、粘连、噪声、错误长度、错误 CRC。
3. MQTT Simulator：连接 EMQX，发布 telemetry/status/event，订阅 command 并响应。
4. JSON Schema 或等效字段校验。
5. CRC、帧边界、MQTT schema、命令参数测试向量。
6. Qt 单元/集成测试。
7. 断网、Broker 重启、重复/乱序消息测试。
8. 机器可读和人类可读测试报告。
9. 明确区分 SIMULATED / HARDWARE。

## Ownership
`tools/simulators/**`、`tests/**`。不得修改产品实现来让测试通过，不得伪造硬件结果。

## Deliverables
模拟器、测试脚本、测试向量、报告模板/实际报告、缺陷复现步骤。

## Acceptance
UART 合法/非法/边界场景覆盖；MQTT 幂等和恢复可重复验证；报告记录环境/命令/结果；核心业务逻辑覆盖率目标 ≥80% 并注明统计范围。
