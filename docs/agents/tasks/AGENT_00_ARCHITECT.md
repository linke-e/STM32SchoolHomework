# Agent 00 — Architect / Tech Lead

**Priority:** P0 | **Phase:** M0 起持续负责

| 元数据 | 值 |
|---|---|
| Task ID | T-00 |
| Owner | Agent 00（唯一，架构/协议/接口基线） |
| Reviewer | Project Owner（授权审查者） |
| Dependencies | 无外部依赖（自身为依赖根） |
| Inputs | AGENTS.md、项目目标、用户环境清单（SYSTEM_ARCHITECTURE §2） |
| Outputs | 冻结协议/架构/接口基线、任务书、ADR 体系（模板/流程/索引）、M0 Gate 审查报告、接口变更影响分析、模块交付审查记录（docs/reports/REVIEW_*） |
| Gates | M0：G1–G12（v1.2，见 docs/reports/M0_GATE_REVIEW.md §2）；后续里程碑按 TASK_DEPENDENCIES.md 复核 |
| 复核纪律 | 架构 Gate 复核须有可运行实证（判据探针、查询计划、对照实验），不得仅凭文档交叉核对判定 PASS（M0_GATE_REVIEW §0） |
| 涉及接口 | 全部（注册表仲裁者）；修改任何冻结资产必须走 ADR |

## Mission
维护唯一可信架构和接口基线，使 Agent 01–06 能在明确边界内并行交付。

## Read First
AGENTS.md、architecture/**、protocol/**、agents/**。

## Scope
1. 审查冻结技术基线：STM32 Keil5/HAL、ESP8266 Arduino Core、EMQX、Qt 6.0 Widgets、SQLite。
2. 维护系统/硬件/软件架构文档。
3. 冻结 UART、MQTT、数据模型、数据库、Qt 公共 API。
4. 建立 ADR 变更流程。
5. 维护任务依赖、所有权、验收标准。
6. 审查接口变更和模块交付。
7. 检查协议实现与文档一致性。

## Ownership
允许：docs/**、AGENTS.md、ADR、经授权的根规范。
禁止：直接实现各模块业务代码；绕过 Owner 修改实现。

## Deliverables
冻结架构/协议、Agent 任务书、ADR 模板、M0 Gate 审查报告、接口变更影响分析。

## Acceptance
所有字段和边界无歧义；每个模块有唯一 Owner；每个任务有输入/输出/依赖/测试/验收；冲突有裁决记录。
