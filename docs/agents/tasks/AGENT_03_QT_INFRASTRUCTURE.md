# Agent 03 — Qt Infrastructure Engineer

**Priority:** P1 | **Phase:** M1–M3

| 元数据 | 值 |
|---|---|
| Task ID | T-03 |
| Owner | Agent 03（唯一，qt-app/src/infrastructure/**、指定 domain 模型、迁移） |
| Reviewer | Agent 00（公共 API）+ Agent 04（API 可用性互审）+ Agent 05（独立测试） |
| Dependencies | T-00（M0 Gate）、M0 遗留 O3（Qt MQTT/SQLite driver 兼容性验证，风险 R1） |
| Inputs | MQTT_PROTOCOL.md **v1.2**、DATA_SCHEMA.md v1.2、DATABASE_SCHEMA.md **v1.2**（含规范性迁移 001 DDL）、INTERFACE_CONTRACTS.md v1.2（[FROZEN] API 与领域模型） |
| 开工确认义务 | ADR-0003 在 Agent 03 开工前裁决：开工首项须核对 v1.2 可实施性并留记录；不可实施即提 ADR（O5）。重点：sensors 复合主键与 `telemetry_values.device_id`；索引集（v1.1 的 `telemetry_values(sensor_id, metric_key)` 已废止）；status 不做 message_id 去重；解析期 metric 归一化；MQTT §3.3 八步校验顺序；CleanSession=true |
| Outputs | 基础设施源码/头文件、migration 001（按 DATABASE_SCHEMA §8 DDL）、Result/Page/AppError 头文件（PENDING→FROZEN 需 Agent 00 批准）、Qt 模块核查记录、API 使用说明 |
| Gates | M1：独立构建 + 空库初始化；`run_vectors.py --impl product` 通过向量集 1.2.0 的 TV-DB 全组；分页/曲线查询 EXPLAIN QUERY PLAN 无 SCAN；M2：稳定 MqttService/Repository 发布 |
| 实现的接口 | 八步接收校验；幂等范围（telemetry/event/response，status 除外）；错误码 5xxx；DB v1.2 结构/UPSERT 自动注册/逐 metric 拒收/WAL+busy_timeout=5000/user_version=1；命令状态机五态与迟到响应记录 |

## Mission
交付 Qt 6.0 通信、协议解析、领域数据适配、SQLite、配置和日志基础设施。

## Read First
AGENTS.md、SOFTWARE_ARCHITECTURE.md、MQTT_PROTOCOL.md、DATA_SCHEMA.md、DATABASE_SCHEMA.md、INTERFACE_CONTRACTS.md。

## Toolchain
Qt 6.0 Widgets、Qt MQTT、Qt SQL/SQLite、CMake、C++。

## Scope
1. Qt/CMake 工程初始化。
2. 核实匹配 Qt 6.0 的 Qt MQTT 模块和 SQLite driver。
3. MqttService：连接、断开、订阅、发布、重连状态。
4. Topic 管理和 JSON 字段校验。
5. MQTT envelope 到领域模型转换。
6. message_id 幂等（telemetry/event/response；status 不做去重，MQTT_PROTOCOL v1.2 §5/§10）。
7. SQLite DatabaseManager、migration、Repository。
8. telemetry/device/event/command history 持久化。
9. 时间范围查询、分页/限量。
10. 配置管理、分级日志。
11. 发布稳定 Infrastructure→Business API。

## Ownership
`desktop/qt-app/src/infrastructure/**`、指定 domain 模型和迁移。不得实现 Widgets 页面，不允许 UI 绕过 Repository 执行 SQL，不跨线程共享 QSqlDatabase，不依赖 EMQX 私有 API。

## Deliverables
基础设施源码/头文件、迁移、测试、Qt 模块核查、API 使用说明。

## Acceptance
见 ACCEPTANCE_CRITERIA Agent 03。公开 API 必须说明错误语义和线程约束。
