# O5 开工确认记录 — Agent 03 对协议基线 v1.2 的可实施性核对

| 项 | 值 |
|---|---|
| **记录 ID** | REC-T03-O5-001 |
| **义务来源** | ADR-0003 §7（受影响实现方"开工首项核对可实施性"）；M0_GATE_REVIEW 遗留项 O5 |
| **确认人** | Agent 03（Qt Infrastructure Engineer） |
| **日期** | 2026-11-28 |
| **输入基线** | MQTT_PROTOCOL v1.2.0、DATA_SCHEMA v1.2.0、DATABASE_SCHEMA v1.2.0、INTERFACE_CONTRACTS v1.2.0、UART_PROTOCOL v1.2.0、ADR-0001/0002/0003、TEST_PLAN v1.2.0 |
| **结论** | **v1.2 全部条款可实施，未发现不可实施条款；无需提新 ADR**。发现 2 处跨文档表述差异与 2 处实现解释性判定，均按契约优先级规则就地解决并记录于 §3（未修改任何协议文档） |

## 1. 任务书"开工确认义务"逐项核对（AGENT_03_QT_INFRASTRUCTURE.md 元数据块）

| 义务项 | 核对结果 | 落点 |
|---|---|---|
| sensors 复合主键与 `telemetry_values.device_id` | 可实施：迁移 001 按 §8 规范性 DDL 逐字落地；复合外键 (device_id, sensor_id) → sensors 经 PRAGMA foreign_key_check 与 TV-DB-019 实测强制 | `migrations/migration_001_initial.sql`；tst_repository::tvdb019 |
| 索引集（v1.1 的 `telemetry_values(sensor_id, metric_key)` 已废止） | 可实施：仅 4 索引（含 `idx_telemetry_values_message`，无废止索引）；60000×3 批量下分页 2–3 ms / 1 小时曲线 18–19 ms，EXPLAIN QUERY PLAN 全 SEARCH 无 SCAN（与 REVIEW_T05-001 E4 结论一致） | tst_queryplans（计划文本见 §4） |
| status 不做 message_id 去重 | 可实施：worker 管线对 status 分支跳过 MessageIdDedup；devices.status 按"最后到达者为准"应用，两次掉线均生效（TV-DB-017） | MqttWorker::handleStatus；tst_repository::tvdb017 |
| 解析期 metric 归一化 | 可实施：mapper 层完成——越界/未注册不进 metrics、计入 rejectedMetricCount；越界另产 sensor_error 事件候选（60 s 限频）；UI 拿到的 metrics 恒为有效样本 | Mappers::mapTelemetry；tst_repository::tvdb008/018 |
| MQTT §3.3 八步校验顺序 | 可实施：严格按 1→8 步实现、一消息归因首个失败项；每步语义与协议逐条对齐（含 schema_mismatch 记录义务） | MessageValidator；tst_protocol_validation |
| CleanSession=true | 可实施：QMqttClient::setCleanSession(true)（qtmqtt 6.11.2 实测支持该属性）；每次 connected() 后重新订阅 4 过滤器 | MqttWorker |

## 2. 其余 v1.2 冻结条款抽样核对（与实现强相关的全部条款）

- **按类型必填矩阵（J8）**：telemetry/status/event/response 均校验两个时间字段（int|null + uint32 字面量）；command 要求 timestamp_utc_ms 非 null，gateway_uptime_ms/data 若出现则忽略——实现与 §3.2 矩阵一致。
- **遗嘱 × 幂等（J9）/ 状态刷新（J11）/ 错帧率（J12）**：Qt 侧只涉及"不去重"与事件转存（注册表 11 项），已实现；限频属 ESP 职责（Qt 不重复实现）。
- **位宽与整数字面量（J14）**：uint32 上限校验 + StrictJson 保留 Int/Double 区分（`1.0`/`1e3`/`"1"`/true 判类型错；int64 溢出拒收）。
- **格式与上限（J18）**：ID/message_id 精确整串匹配（尾随换行拒收）；schema_version 正则 + 主版本字符串精确比较；sensors ≤ 8；message 1..256；severity 必须等于注册表值。
- **查询响应 data 结构校验（J19）**：§7.3 两套结构在命令关联层实现（响应不含命令名，validator 层仅类型检查——与 OD-3 整改方向一致）。
- **命令生命周期（J17/Q6）**：五态状态机、超时 5000 ms 默认（配置下限 >4200 校验）、迟到 response 只追加不改终态、无法关联仅记录。
- **错误码 5xxx（DATA_SCHEMA §5）**：5001/5002 按注册表使用；另引入 5003/5004 为**未注册码**（按 §5 规则"可记录、不得据此改变枚举判定"），待 ADR 正式登记（见 RPT-T03-001 §未解决问题）。

## 3. 就地解决的解释性判定（未违反冻结接口，记录备查）

| # | 判定 | 依据与理由 |
|---|---|---|
| P-1 | `schema_version` 主版本比较按**字符串精确相等**（"01.0" 拒绝、"1.9" 接受） | DATA_SCHEMA §6 只冻结了正则与"主版本号相同"；REVIEW_T05-001 §6 的 TV-MQTT-029 计划预期明确 `'01.0'` 拒绝。两者取严格解释（拒绝），与判据规划一致；如 Agent 00/05 另有裁决，改动仅一处函数（`Registries::isCompatibleSchemaVersion`） |
| P-2 | `rejectedMetricCount` 计越界+未注册两类，但 **sensor_error 事件仅对越界与 status≠ok 生成** | INTERFACE_CONTRACTS 结构注释说"越界/未注册"计入计数并"生成 sensor_error"；DATA_SCHEMA §2（最高权威）与 DATABASE_SCHEMA §4.3 均限定事件为"越界"或"status≠ok"、未注册仅 WARNING。按优先级取后者的事件范围，计数范围从契约注释 |
| P-3 | **error_message 显式 null ≡ 键缺失**（可选字段宽容处理） | UART §4.1 error_message 为 O；协议未规定 null 语义。宽容不改变必填性判定 |
| P-4 | **出站命令目标设备未注册时自动注册**（status=unknown、不更新 last_seen） | command_history.device_id 有 FK（DATABASE_SCHEMA §2，冻结）；§4.1 未规定出站方向。注册是 FK 的最小满足动作，不产生"已上线"假象 |

## 4. 查询计划实证（60000 消息 × 3 值，SQLite 3.53.4 / Qt 6.11.2，EXPLAIN QUERY PLAN）

```
PAGE:    SEARCH m USING INDEX idx_telemetry_messages_dev_recv (device_id=? AND received_at_utc_ms>? AND received_at_utc_ms<?)
         USE TEMP B-TREE FOR LAST TERM OF ORDER BY
SERIES:  SEARCH m USING INDEX idx_telemetry_messages_dev_recv (device_id=? AND received_at_utc_ms>? AND received_at_utc_ms<?)
         SEARCH v USING INDEX idx_telemetry_values_message (message_id=?)
         USE TEMP B-TREE FOR LAST TERM OF ORDER BY
EVENTS:  SEARCH device_events USING COVERING INDEX idx_device_events_dev_occurred (...)
COMMANDS: SEARCH command_history USING INDEX idx_command_history_dev_created (...)
```

无任何 `SCAN`。"USE TEMP B-TREE" 来自复合游标的次键排序（message_id DESC），仅作用于已由索引取出的页内行集，与 REVIEW_T05-001 附录 A.3 的证据形态一致（其查询无次键故无此行）。

## 5. 结论与通知

- v1.2 对 Qt Infrastructure **可实施**，无需 ADR；本记录作为 O5 的 Agent 03 部分提交 Agent 00 归档。
- §3 的四条解释性判定随 RPT-T03-001 一并报 Agent 00 复核；如裁决不同，修改点均已局部化。
