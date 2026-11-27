# 接口变更影响分析：M0 协议规范化（v1.0 → v1.1）

- **Related ADR:** ADR-0002
- **Author:** Agent 00
- **Date:** 2026-11-27
- **变更摘要：** 在任何下游实现开工前，将四份协议/数据文档从 v1.0 规范化至 v1.1（补齐缺失 payload schema、冻结全部枚举/错误码/CRC 参数），消除 22 处歧义。

## 1. 变更清单
| 接口 | 变更前（v1.0） | 变更后（v1.1） | 变更类型 |
|---|---|---|---|
| UART DEVICE_INFO/HEARTBEAT/SENSOR_STATUS payload | 未定义 | 定义并冻结（UART §4.2–4.4、4.6） | 补齐 |
| UART CRC | "CRC-16/MODBUS" 仅名称 | 全参数 + 验签值 0x4B37 + 范围/字节序 | 明确 |
| UART frame sequence vs payload sequence | 未区分 | 两层计数器语义（UART §2.1） | 明确 |
| UART 帧上限/缓冲/字节间超时 | 仅 payload≤512 | 523 B 帧上限、≥1024 B 缓冲建议、100 ms 超时 | 明确 |
| UART RESPONSE result | 示例 "accepted"，无值域 | `success\|rejected\|error`，accepted 废弃 | 修改语义 |
| UART 心跳/命令超时重发 | "建议 10 秒"、无重发策略 | 10000 ms 冻结；重发 ≤2 次；命令执行超时 1000 ms | 冻结 |
| UART 诊断计数器 | 未命名 | 五个冻结计数器名 | 新增 |
| MQTT envelope type | 无值域 | 五值枚举 + type↔Topic 一致性 | 冻结 |
| MQTT event | Topic 存在，schema 缺失 | envelope + event_type 注册表（10 项）+ severity + 60 s 限频 | 补齐 |
| MQTT response result | 示例 "success"，无值域 | `success\|rejected\|error|timeout(1006, ESP 生成)` | 冻结 |
| MQTT message_id | "UUID" | ASCII ≤64，device 内唯一，推荐 UUIDv4 | 冻结 |
| MQTT 心跳超时 | 未定义 | 30000 ms 触发 event，不改 status | 新增 |
| 错误码 | 引用但无注册表 | DATA_SCHEMA §5：分配范围 + 初始 17 码 | 新增 |
| 指标范围/精度 | 无 | DATA_SCHEMA §2 范围与 0.1 精度、越界判定 | 新增 |
| ID 格式 | 无 | 正则 `^[a-z0-9_][a-z0-9_-]{0,31}$` | 新增 |
| DB 枚举 | status/severity/event_type 无值域 | 全部冻结（DB §2/§4.3） | 冻结 |
| DB 写入/注册规则 | 未定义 | UPSERT 自动注册同事务；仅 ok 入 value；幂等跳过 | 新增 |
| DB PRAGMA | WAL "候选" | WAL+NORMAL+FK+busy_timeout=5000 决策；user_version=1 | 决策 |
| Qt 领域模型/API | 建议结构 | [FROZEN]/[PENDING] 标记 + 补齐字段 + 命令五态 + 迟到响应规则 | 冻结 |

## 2. 受影响方矩阵
| 受影响 Agent | 目录 | 影响说明 | 需要的改动 | 是否阻塞其当前任务 |
|---|---|---|---|---|
| Agent 01 | firmware/stm32/** | 实现依据从 v1.0 变为 v1.1（新 payload、result、错误码） | 按 v1.1 实现；CRC 须过 TV-CRC-001 | 否——尚未开工，无返工 |
| Agent 02 | firmware/esp8266/** | 新增 event/心跳超时/timeout 生成职责 | 按 v1.1 实现 | 否 |
| Agent 03 | qt-app/infrastructure/** | 枚举/UPSERT/WAL/迁移 001 确定性化 | 按 v1.1 实现 | 否 |
| Agent 04 | qt-app/presentation|business/** | 命令五态、迟到响应、无效样本不画 0 | 按 v1.1 实现 | 否 |
| Agent 05 | tools/simulators/**, tests/** | 向量依据升级 | TV-* 全集以 v1.1 编写，含验签向量 | 否 |
| Agent 06 | deploy/**, release/** | ACL 与 Topic 不变；无部署影响 | 无 | 否 |

## 3. 兼容性矩阵
| 组合（旧→新） | 行为 | 结果可接受？ |
|---|---|---|
| v1.0 实现存在 → v1.1 接收方 | v1.0 实现不存在（M0 前无代码） | 是——不适用 |
| v1.1 发送方 → v1.0 接收方 | 同上 | 是——不适用 |
| 同版本双方 | 按 v1.1 全量一致 | 是 |

结论：**无需 schema_version 升级**（字符串保持 "1.0"）、无需数据迁移兼容层；本变更是冻结前规范化，唯一兼容义务是"全部测试向量以 v1.1 编写"。

## 4. 文档与向量同步义务
| 文档 | 需更新内容 | Owner | 状态 |
|---|---|---|---|
| docs/protocol/UART_PROTOCOL.md | v1.1 全部修订 | Agent 00 | 已完成 |
| docs/protocol/MQTT_PROTOCOL.md | v1.1 全部修订 | Agent 00 | 已完成 |
| docs/protocol/DATA_SCHEMA.md | 注册表建立 | Agent 00 | 已完成 |
| docs/database/DATABASE_SCHEMA.md | v1.1 决策 | Agent 00 | 已完成 |
| docs/agents/INTERFACE_CONTRACTS.md | FROZEN 标记与领域模型 | Agent 00 | 已完成 |
| 测试向量 TV-* | 全集按 v1.1 编写，含 TV-CRC-001 验签 | Agent 05 | NOT_RUN（M0 待办） |
| shared/protocol 生成物 | 暂无生成物 | — | NOT_APPLICABLE |

## 5. 上线顺序
文档（已完成）→ Agent 05 测试向量/模拟器 → Agent 01/02/03 并行实现 → Agent 04 UI 接入 → M3 集成回归。每步 Gate 见 TASK_DEPENDENCIES.md。

## 6. 回滚策略
本变更全部为文档冻结，回滚 = Agent 00 发布回退版本文档并通知；因尚未产生实现代码，无技术回滚成本。回滚触发条件：Agent Owner 在审查中发现 v1.1 与不可更改的既有硬件/工具链事实冲突（须举证并走新 ADR）。

## 7. 风险与未解决问题
| 风险/问题 | 等级 | 处置 | Owner |
|---|---|---|---|
| Qt MQTT 模块在目标环境不可用/需自构建 | 高 | M0 兼容性构建验证；失败经 ADR 决策替代库 | Agent 03 |
| MDK-Lite 32 KB 代码上限 vs 完整固件 | 中 | 尽早 Clean Build 验证；超限经 ADR（优化等级/库裁剪） | Agent 01 |
| EMQX 版本未实测固定 | 中 | Agent 06 实测并固定版本号后回填 deploy 文档 | Agent 06 |
| ESP-01S 转接板稳压/电平能力未知 | 中 | 实物核对（HARDWARE_ARCHITECTURE §4） | Agent 01/02 |
| WAL 在目标文件系统的异常退出行为 | 中 | Agent 03 按 TEST_PLAN SQLite 场景实测；不可用经 ADR 降级 | Agent 03 |
