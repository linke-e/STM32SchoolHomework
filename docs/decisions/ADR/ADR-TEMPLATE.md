# ADR-XXXX：<标题，一句话祈使句>

<!--
文件命名：ADR-XXXX-<kebab-case-slug>.md，序号四位递增，不复用。
本文件是模板：提交 ADR 时复制本文件为 ADR-XXXX-*.md 并删除所有 HTML 注释。
提交前必读：docs/decisions/ADR/README.md（流程与状态机）。
-->

- **Status:** Proposed  <!-- Proposed | Under Review | Accepted | Rejected | Superseded(by ADR-YYYY) -->
- **Date:** YYYY-MM-DD（提交日）
- **Author:** <Agent 编号/角色，提案发起人>
- **Decision Owner:** Agent 00（或授权审查者）
- **Approvers:** <批准人列表；Accepted 后填写>
- **Related:** <相关 ADR 编号、任务书、协议文档及版本；无则写 None>

## 1. Context（背景与约束）
<什么情况迫使现在做决策？列出技术/资源/进度约束和已核实的事实。禁止凭传闻。>

## 2. Problem Statement（问题陈述）
<要解决的具体问题，一句话可验证。明确"不解决什么"。>

## 3. Proposed Decision（提议决策）
<决策本身，具体到字段/接口/配置级别，可直接指导实现。>

## 4. Alternatives Considered（备选方案）
| 方案 | 优点 | 缺点/风险 | 不采纳原因 |
|---|---|---|---|
| A | | | |
| B | | | |

## 5. Interface Impact（接口影响）— **涉及接口变更时必填**
<!-- 完整填写 docs/decisions/ADR/IMPACT_ANALYSIS_TEMPLATE.md，并在此引用其路径。
     涉及以下任一者即构成接口变更：UART 帧/字段、MQTT Topic/QoS/JSON 字段、错误码注册表、
     数据库主键/表结构、Qt 公共 API（INTERFACE_CONTRACTS [FROZEN] 项）。 -->

## 6. Compatibility（兼容性）
<对已入库数据、已发布固件、在跑测试向量、模拟器的影响；是否需要 schema_version/migration/向量更新；过渡期共存策略。>

## 7. Affected Modules & Owners（受影响模块与 Owner）
| 模块/目录 | Owner | 需要的改动 | 是否阻塞 |
|---|---|---|---|
| | | | |

## 8. Test Plan（测试计划）
<新增/修改的测试向量（TV-*）、测试场景、验收命令、由谁执行（Agent 05 独立验证项要标出）。>

## 9. Consequences（后果）
<正面与负面后果都要写；引入的新风险登记到 M0 报告风险登记册或后续 Gate 报告。>

## 10. Revisit Trigger（重新评估触发条件）
<什么可观察事实出现时必须重新评估本决策；无则写"仅当 ADR-YYYY 显式取代"。>

## 11. Decision Record（裁决记录）— **Accepted/Rejected 后由 Decision Owner 填写**
- 决定：<Accepted / Rejected / Accepted-with-edits（附修改摘要）>
- 日期：YYYY-MM-DD
- 理由摘要：<一句话>
- 通知：<已通知的 Agent 列表与日期——恢复开发的前提>
