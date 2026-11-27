# 接口变更影响分析：ADR-0003（协议基线 v1.1 → v1.2）

- **Related ADR:** [ADR-0003](ADR/ADR-0003-o1-review-adjudication-v12.md)
- **Author:** Agent 00
- **Date:** 2026-11-27
- **变更摘要：** 对 Agent 05 O1 交付的审查裁决（Q1–Q7）+ 修正 v1.1 基线自身缺陷；时点在任何下游实现开工之前。

## 1. 变更清单
| 接口 | 变更前（v1.1） | 变更后（v1.2） | 变更类型 |
|---|---|---|---|
| UART 错帧重同步 | "重新寻找 SOF"，起点未规定（判据实现为跳过整帧） | 完整性未建立 → SOF 后回扫；已建立但被拒 → 跳整帧；超时 → 不回扫 | 语义冻结（行为变化） |
| UART 校验顺序/计数归因 | 顺序与归因未规定 | 长度→CRC→version→type→payload；一帧一归因；version/payload 失败/超时半帧 → dropped_frames | 语义冻结 |
| UART 整数位宽 | 未规定 | sequence（仅 TELEMETRY）、uptime_ms 为 uint32 | 明确 |
| UART RESPONSE.message | 必填性未标注（判据按可选） | 必填，1..128 ASCII | **必填性变化** |
| UART RESPONSE.applied | 可选 | set_sampling_interval success 必填 | 必填性变化 |
| UART COMMAND 缺 command_id | "按 rejected 处理并计数"（自相矛盾） | 丢弃并计数，不响应 | 语义修正 |
| UART 字符串/数组约束 | 无 | 可打印 ASCII；字符串与 sensors 数组上限；整数字面量规则 | 新增约束 |
| UART 命令时序 | STM32 时限 1000 ms；重发 ≤2 次、间隔 ≥500 ms；ESP 单次等待未规定 | 单次 1200 ms / 间隔 300 ms / 3 次；最坏 4200 ms | 冻结数值 |
| MQTT envelope | "七字段全部必填"与示例矛盾 | 按类型必填矩阵 | 语义修正（command 新增必填 timestamp_utc_ms；response 新增必填两个时间字段、message） |
| MQTT 幂等范围 | 全部按 message_id 去重 | telemetry/event/response 去重；**status 不去重** | 语义变化 |
| MQTT 会话 | 未规定 | CleanSession=true | 新增 |
| MQTT status | 仅连接时发布 | + 每 60 s 刷新 | 新增 |
| MQTT event 注册表 | 10 项 | 11 项（+uart_error_rate_recovered）；severity 必须等于注册表值 | 注册表扩展 |
| MQTT command 校验 | 1004 语义无路由规定；无参命令参数未规定 | 处理顺序冻结；1004 响应发布在网关自身 Topic；键集精确匹配 | 语义冻结 |
| MQTT 命令处理 | 并发/重复未规定 | 串行 + command_id 幂等 | 新增 |
| 格式 | schema_version/message_id 仅文字描述 | 正则 + 精确整串匹配 | 明确 |
| 数据库 sensors 主键 | sensor_id 单列 | (device_id, sensor_id) | **主键变更** |
| 数据库 telemetry_values | 无 device_id；FK(sensor_id) | +device_id；复合外键 | 结构变更 |
| 数据库索引 | telemetry_values(sensor_id, metric_key) | idx_telemetry_values_message（外键子键索引）；原索引废止 | **索引变更** |
| 数据库迁移 | 无 DDL | 规范性迁移 001 DDL | 明确 |
| Qt 领域模型 | wifiRssiDbm=0 哨兵；无 rejectedMetricCount | std::optional；+rejectedMetricCount | 结构变更（冻结前） |

## 2. 受影响方矩阵
| 受影响 Agent | 目录 | 影响说明 | 需要的改动 | 是否阻塞其当前任务 |
|---|---|---|---|---|
| Agent 01 | firmware/stm32/** | 尚未开工；输入基线变为 v1.2 | 按 v1.2 实现；开工首项核对可实施性 | 否 |
| Agent 02 | firmware/esp8266/** | 尚未开工；新增串行/幂等/状态刷新/CleanSession 职责 | 按 v1.2 实现；评估缓存内存 | 否 |
| Agent 03 | qt-app/infrastructure/** | 尚未开工；DDL 与归一化规则确定化 | 按 v1.2 DDL 实现迁移 001 | 否 |
| Agent 04 | qt-app/presentation、business/** | 尚未开工 | 模型字段变化；UI 约束 | 否 |
| **Agent 05** | tools/simulators/**、tests/** | **已交付的判据与向量集须返工** | 判据缺陷修复 + 向量集升版 + fixture 重建 | **产生新任务 CR-05（不阻塞 M1 开工，阻塞 M1 Gate 复核）** |
| Agent 06 | deploy/**、release/** | 无接口影响 | 无 | 否 |

## 3. 兼容性矩阵
| 组合（旧→新） | 行为 | 结果可接受？ |
|---|---|---|
| v1.1 实现 → v1.2 接收方 | v1.1 实现不存在 | 不适用 |
| v1.2 发送方 → v1.1 接收方 | 同上 | 不适用 |
| Agent 05 向量集 1.0.0 × v1.2 协议 | 121 条中多数期望仍成立；Q3（TV-PAYLOAD-033 翻转）、回扫、envelope、键集、DB 结构相关向量须修订 | 须升版后方可作为 M1 判据 |

结论：**无需** schema_version/帧 version 升级（零存量）；唯一兼容义务是 Agent 05 向量集升版。

## 4. 文档与向量同步义务
| 文档 | 需更新内容 | Owner | 状态 |
|---|---|---|---|
| docs/protocol/UART_PROTOCOL.md | v1.2 | Agent 00 | 完成 |
| docs/protocol/MQTT_PROTOCOL.md | v1.2 | Agent 00 | 完成 |
| docs/protocol/DATA_SCHEMA.md | v1.2 | Agent 00 | 完成 |
| docs/database/DATABASE_SCHEMA.md | v1.2 | Agent 00 | 完成 |
| docs/agents/INTERFACE_CONTRACTS.md | v1.2 | Agent 00 | 完成 |
| docs/development/TEST_PLAN.md | v1.2 向量要求 | Agent 00 | 完成 |
| docs/agents/tasks/AGENT_01–05 | Inputs 指向 v1.2 | Agent 00 | 完成 |
| tests/vectors/**、tools/simulators/protocol/**、tests/db_fixture/** | 升版 1.2.0 | Agent 05 | **待办（CR-05）** |
| shared/protocol 生成物 | 暂无 | — | NOT_APPLICABLE |

## 5. 上线顺序
文档 v1.2（完成）→ Agent 05 判据修复与向量升版（与 M1 实现并行）→ Agent 01/02/03 开工确认并实现 → Agent 04 接入 → M1 Gate：Agent 00 以向量集 1.2.0 复核各模块。

## 6. 回滚策略
全部为文档冻结，回滚 = Agent 00 发布回退版本并通知；无技术回滚成本。回滚触发：任一 Owner 开工确认时举证某条款不可实施，且无更优替代（须走新 ADR）。

## 7. 风险与未解决问题
| 风险/问题 | 等级 | 处置 | Owner |
|---|---|---|---|
| DHT22 位时序读取与 UART RX 中断共存（回扫规则所针对的丢字节场景同时是 Agent 01 的实现风险） | 中 | UART §11 实现提示；M1 硬件测试含 overrun 注入 | Agent 01 |
| ESP 串行/幂等所需的 command_id 与响应缓存占用 RAM | 低 | 最近 16 条、响应体截断缓存；Agent 02 开工评估 | Agent 02 |
| 判据返工期间（v1.2 文档已生效、向量集未升版）实现方缺少对应判据 | 中 | 实现以 v1.2 文档为准；Agent 05 优先交付受影响向量组 | Agent 05 |
| ESP 出站队列满载策略仍未决（沿用 R8） | 中 | Agent 02 提 ADR | Agent 02 |
