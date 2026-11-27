# 接口变更影响分析（Impact Analysis）

<!--
模板：接口变更 ADR 的必附文件（ADR 模板 §5 引用）。
提交时复制为 IMPACT_ANALYSIS_<slug>.md，与对应 ADR-XXXX 同目录提交或引用。
判定接口变更的红线（AGENTS.md）：UART 帧/字段、MQTT Topic/QoS/JSON 字段、错误码注册表、
数据库主键/表结构、Qt 公共 API（INTERFACE_CONTRACTS [FROZEN] 项）。
-->

- **Related ADR:** ADR-XXXX
- **Author:** <Agent>
- **Date:** YYYY-MM-DD
- **变更摘要：** <一句话>

## 1. 变更清单
| 接口 | 变更前 | 变更后 | 变更类型 |
|---|---|---|---|
| UART 帧/字段 | | | 新增字段 / 修改语义 / 删除 / 仅文档 |
| MQTT Topic/QoS | | | |
| MQTT JSON 字段 | | | |
| 错误码/枚举注册表 | | | |
| 数据库表/主键/迁移 | | | |
| Qt 公共 API | | | |

## 2. 受影响方矩阵
| 受影响 Agent | 目录 | 影响说明 | 需要的改动 | 是否阻塞其当前任务 |
|---|---|---|---|---|
| Agent 01 | firmware/stm32/** | | | |
| Agent 02 | firmware/esp8266/** | | | |
| Agent 03 | qt-app/infrastructure/** | | | |
| Agent 04 | qt-app/presentation|business/** | | | |
| Agent 05 | tools/simulators/**, tests/** | | | |
| Agent 06 | deploy/**, release/** | | | |

## 3. 兼容性矩阵（发送方 × 接收方）
| 组合（旧→新） | 行为 | 结果可接受？ |
|---|---|---|
| 旧发送方 → 新接收方 | | |
| 新发送方 → 旧接收方 | | |
| 同版本双方 | | |

结论：<是否需要 schema_version 升级 / migration / 灰度顺序>

## 4. 文档与向量同步义务
| 文档 | 需更新内容 | Owner |
|---|---|---|
| docs/protocol/*.md | | Agent 00 |
| docs/database/DATABASE_SCHEMA.md | | |
| docs/agents/INTERFACE_CONTRACTS.md | | |
| 测试向量 TV-* | 新增/作废的向量 ID | Agent 05 |
| shared/protocol 生成物 | 是否再生成 | Agent 00 批准 |

## 5. 上线顺序（Rollout Order）
<文档 → 向量/模拟器 → 实现方 A → 实现方 B → 集成回归；明确每步的 Gate 条件。>

## 6. 回滚策略（Rollback）
<回滚触发条件、步骤、数据是否需要迁移回退。>

## 7. 风险与未解决问题
| 风险/问题 | 等级 | 处置 | Owner |
|---|---|---|---|
| | | | |
