# ADR 索引与变更流程

**维护者：** Agent 00 | **版本：** 1.0.0 | **日期：** 2026-11-27

## 1. 什么是 ADR
Architecture Decision Record 记录一次**不可轻易回退**的架构/接口决策：技术基线、协议字段、枚举注册表、数据库结构、公共 API、目录所有权。可轻易回退的实现细节**不**需要 ADR（写进模块内注释/README 即可）。

## 2. 流程（对应 AGENTS.md「接口变更流程」）
1. **暂停**：任何 Agent 发现必须改接口时，先暂停依赖该接口的实现。
2. **提交**：复制 `ADR-TEMPLATE.md` 为 `ADR-XXXX-<slug>.md`，填 §1–§10；接口变更必须附 `IMPACT_ANALYSIS_TEMPLATE.md` 完整分析。
3. **审查**：Agent 00 组织相关 Owner 审查（协议类：Agent 01/02/05；Qt 类：Agent 03/04；集成类：Agent 06）。状态置 `Under Review`。
4. **裁决**：Agent 00（或授权审查者）置 `Accepted/Rejected`，填写 §11 裁决记录；`Accepted-with-edits` 须附修改摘要。
5. **文档同步**：批准后由 Agent 00（或被授权的 Owner）更新正式协议文档版本、注册表与测试向量（TV-*），并更新本 README 索引表。
6. **通知并恢复**：通知所有受影响 Agent 后方可恢复开发；通知记录写入 §11。

未经 Accepted 的 ADR 不得作为实现依据。

## 3. 状态机
```
Proposed → Under Review → Accepted（终态，可被 Superseded）
                       → Rejected（终态，理由必须留档）
Accepted → Superseded(by ADR-YYYY)（被新 ADR 取代，原文不得删除）
```

## 4. 规则
- 序号递增、不复用；Rejected 的编号作废不回收。
- ADR 原文永不删除、不重写已裁决内容；修订以新 ADR 或 Superseded 链表达。
- 涉及 UART 帧、MQTT Topic/JSON、错误码、数据库主键、Qt 公共 API 的修改**必须**走 ADR（AGENTS.md 强制）。
- 凭据类、密钥类内容禁止进入 ADR。

## 5. ADR 索引
| ADR | 标题 | 状态 | 日期 | Owner |
|---|---|---|---|---|
| [ADR-0001](ADR-0001-baseline.md) | V1.0 技术基线与模块职责 | Accepted | 2026-11-27 | Agent 00 |
| [ADR-0002](ADR-0002-errorcode-and-enum-registries.md) | 统一错误码注册表与协议枚举冻结 | Accepted | 2026-11-27 | Agent 00 |
| [ADR-0003](ADR-0003-o1-review-adjudication-v12.md) | O1 审查裁决与协议基线 v1.2（[影响分析](../IMPACT_ANALYSIS_ADR-0003.md)） | Accepted（受影响实现方待开工确认，O5） | 2026-11-27 | Agent 00 |
| [ADR-0004](ADR-0004-esp8266-outbound-queue-full-policy.md) | ESP8266 出站队列深度与满载丢弃策略 | **Accepted（有修正 A1–A3）** | 2026-11-28 | Agent 00（提案：Agent 02） |
| [ADR-0005](ADR-0005-m1-review-adjudications.md) | M1 交付审查裁决（T-01/T-02/T-03/向量集 1.2.0） | Accepted | 2026-11-28 | Agent 00 |
| [ADR-0006](ADR-0006-t04-m2-build-and-main-takeover.md) | T-04 M2 装配（构建集成 + main.cpp 接管）（[影响分析](../IMPACT_ANALYSIS_ADR-0006.md)） | Accepted | 2026-11-29 | Agent 00（提案：Agent 04） |
| [ADR-0007](ADR-0007-sensor-entry-integrity-egress-ruling.md) | 传感器条目出站完整性语义（规范归属裁决；占位条目=最后防线；栈水位 Soak 判据） | Accepted | 2026-12-03 | Agent 00（提请：Agent 01 RPT-T01-005） |
| [ADR-0008](ADR-0008-gateway-publish-qos.md) | 网关发布消息的服务质量等级：遥测/状态/事件/应答改为 QoS 0（与固件实物对齐） | Accepted | 2026-12-08 | Agent 00（项目负责人确认） |

## 6. 审查教训（v1.2 起）
首轮 M0 审查仅做文档间交叉核对，未做可运行实证，导致数据库主键/索引与遗嘱幂等等缺陷被冻结。自此：
- 解析类设计（帧同步、状态机）冻结前须有对照实验；
- 存储类设计（主键、索引）冻结前须有 EXPLAIN QUERY PLAN 与计时证据；
- 实现方尚未开工的 ADR，须在 §7 写明"开工确认义务"，不得默认视为已审查。
