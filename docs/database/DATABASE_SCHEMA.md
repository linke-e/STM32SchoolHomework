# SQLite 数据库设计

**版本：** 1.2.0 | **修订日期：** 2026-11-27

> 状态枚举、错误码、ID 格式的权威来源是 `docs/protocol/DATA_SCHEMA.md`；本文档引用之。v1.1 → v1.2 依据 ADR-0003（含查询计划实证，见 §3）。

## 1. 目标
保存设备、传感器、遥测、命令、事件；支持设备/指标/时间范围查询；支持 QoS 1 幂等；使用 schema migration。表名、主键、索引名与列是冻结接口，变更必须经 ADR。

## 2. 表结构（冻结）

### devices
| 列 | 类型 | 约束 |
|---|---|---|
| device_id | TEXT | PRIMARY KEY（格式见 DATA_SCHEMA §1） |
| display_name | TEXT | NOT NULL；自动注册时默认 = device_id |
| status | TEXT | NOT NULL DEFAULT 'unknown'；枚举 `online` \| `offline` \| `unknown` |
| firmware_version | TEXT | NULL |
| last_seen_utc_ms | INTEGER | NULL |
| created_at_utc_ms | INTEGER | NOT NULL |
| updated_at_utc_ms | INTEGER | NOT NULL |

### sensors
| 列 | 类型 | 约束 |
|---|---|---|
| device_id | TEXT | NOT NULL，REFERENCES devices(device_id) |
| sensor_id | TEXT | NOT NULL |
| sensor_type | TEXT | NOT NULL（值域见 DATA_SCHEMA §1） |
| display_name | TEXT | NOT NULL；自动注册时默认 = sensor_id |
| enabled | INTEGER | NOT NULL DEFAULT 1 |

**主键：(device_id, sensor_id)**。sensor_id 只在设备内唯一；以 sensor_id 单列作主键会使多设备同名传感器相互覆盖、读数归属错乱（v1.1 缺陷，ADR-0003 实证）。

### telemetry_messages
| 列 | 类型 | 约束 |
|---|---|---|
| message_id | TEXT | PRIMARY KEY |
| device_id | TEXT | NOT NULL，REFERENCES devices(device_id) |
| sequence | INTEGER | NOT NULL（业务采样序列，uint32） |
| device_timestamp_utc_ms | INTEGER | NULL（timestamp_utc_ms=null 时存 NULL） |
| received_at_utc_ms | INTEGER | NOT NULL |
| raw_json | TEXT | NOT NULL（原始 MQTT JSON 原文） |

### telemetry_values
| 列 | 类型 | 约束 |
|---|---|---|
| id | INTEGER | PRIMARY KEY |
| message_id | TEXT | NOT NULL，REFERENCES telemetry_messages(message_id) |
| device_id | TEXT | NOT NULL |
| sensor_id | TEXT | NOT NULL |
| metric_key | TEXT | NOT NULL（值域见 DATA_SCHEMA §2） |
| value | REAL | NOT NULL |
| unit | TEXT | NOT NULL |
| status | TEXT | NOT NULL，CHECK (status = 'ok')（仅有效样本入库） |

FOREIGN KEY (device_id, sensor_id) REFERENCES sensors(device_id, sensor_id)。

### device_events
| 列 | 类型 | 约束 |
|---|---|---|
| id | INTEGER | PRIMARY KEY |
| device_id | TEXT | NOT NULL，REFERENCES devices(device_id) |
| event_type | TEXT | NOT NULL（值域见 §4.3） |
| severity | TEXT | NOT NULL；枚举 `info` \| `warning` \| `error` |
| message | TEXT | NOT NULL |
| occurred_at_utc_ms | INTEGER | NOT NULL |
| raw_json | TEXT | NULL |

### command_history
| 列 | 类型 | 约束 |
|---|---|---|
| command_id | TEXT | PRIMARY KEY |
| device_id | TEXT | NOT NULL，REFERENCES devices(device_id) |
| command | TEXT | NOT NULL（值域见 MQTT_PROTOCOL §8） |
| request_json | TEXT | NOT NULL |
| response_json | TEXT | NULL |
| status | TEXT | NOT NULL；枚举 `pending` \| `success` \| `rejected` \| `error` \| `timeout` |
| created_at_utc_ms | INTEGER | NOT NULL |
| completed_at_utc_ms | INTEGER | NULL（仅 pending 为 NULL） |

`status` 语义：`pending` = 已发布未收到 response；`success/rejected/error/timeout` = 与 response.result 一一对应，或 Qt 本地超时判定。

## 3. 索引（冻结）
| 索引名 | 列 | 用途 |
|---|---|---|
| idx_telemetry_messages_dev_recv | telemetry_messages(device_id, received_at_utc_ms DESC) | 按设备 + 时间范围取消息页 |
| idx_telemetry_values_message | telemetry_values(message_id) | 外键子键索引；由消息取其全部指标值 |
| idx_device_events_dev_occurred | device_events(device_id, occurred_at_utc_ms DESC) | 事件页 |
| idx_command_history_dev_created | command_history(device_id, created_at_utc_ms DESC) | 命令历史 |

**v1.1 的 `telemetry_values(sensor_id, metric_key)` 已废止。** 实证（SQLite 3.53.1；E2 = 单设备 60000 条消息 × 3 值、单次计时；E4 = 2 设备 × 120000 条消息 × 3 值、三次取最优；计时逐次有 ±5% 左右波动，以归档输出为准；脚本与完整输出见 `docs/reports/evidence/REVIEW_T05-001/`）：

| 查询 | v1.1 索引集（E2，6 万条消息） | v1.2 索引集（E4，24 万条消息，数据量为 4 倍） |
|---|---|---|
| 历史分页（设备 + 时间范围，LIMIT 1000，带 values） | 约 7.3 s（`SCAN v` 全表扫描） | 约 1.5–1.6 ms |
| 单指标 1 小时曲线（721 点） | 约 22.7–23.0 s（按 sensor/metric 索引扫描该指标全部历史） | 约 1.6–1.7 ms |
| 单指标 1 天曲线（17281 点） | 同上量级 | 约 45 ms |
| 单指标 7 天曲线（120000 点） | 同上量级 | 约 345 ms |

- 病因：时间范围总是出现在 `telemetry_messages` 上，规划器本应以 m 驱动再按 message_id 取 v；v1.1 缺少 v(message_id) 导致全表扫描，而 v(sensor_id, metric_key) 在曲线查询中诱导规划器扫描该指标的全部历史。
- 曾评估并**否决** `telemetry_values(device_id, sensor_id, metric_key, message_id)`：规划器一旦选用它反而更慢（7 天曲线约 414–423 ms vs 约 346–356 ms），且写入成本增加约 24–27%；时间范围查询不需要它。
- 曲线类查询直接以 `m.device_id` + 时间范围驱动、`v.message_id = m.message_id` 连接即可，无需额外连接条件。
- 追加索引仍须 EXPLAIN QUERY PLAN 与计时证据，经 Agent 03 评审。

**已知范围限制（V1.0）**：遥测查询强制 LIMIT（默认 1000 行）；5 秒采样下 1000 点约覆盖 83 分钟，更长范围的曲线需分页浏览或降采样聚合（后者不在 V1.0 范围，如需引入须 ADR）。

## 4. 写入规则（冻结）

### 4.1 设备/传感器自动注册
- Qt 收到**任何通过校验的** telemetry/status/response 消息后：
  - `devices` 不存在该 device_id → INSERT（display_name = device_id；status：status 消息 → online/offline，其余 → unknown）。
  - 已存在 → 更新 `last_seen_utc_ms`、`updated_at_utc_ms`；status 消息另更新 `status`，其 `firmware_version` 非 null 时一并更新。
- `sensors` 按 **(device_id, sensor_id)** 自动注册（display_name = sensor_id；sensor_type 取消息值，已存在时更新 sensor_type）。
- 自动注册与首条遥测写入在**同一事务**内完成，保证外键一致性。
- 来源合法性由 EMQX ACL 保证；V1.0 不在应用层做设备白名单（多设备扩展接口保留）。

### 4.2 遥测写入
- 一条 telemetry 消息及其所有 values、必要的自动注册在**同一事务**写入。
- `message_id` 主键冲突视为 QoS 1 重复消息：整条跳过（不更新任何行），计入幂等统计。
- 仅写入有效样本，`telemetry_values.status` 恒为 `ok`：
  - sensor `status≠ok` → 不产生任何 values 行；
  - sensor `status=ok` → 其每个 metric 逐项判定：已注册且在有效范围内 → 写入；越界 → **逐 metric 拒收**（不入库、不进入领域模型、不绘制），并生成 `sensor_error` 事件；未注册 metric key → 不入库（仅保留在 raw_json），记 WARNING 日志。
- 每行 values 冗余写入 `device_id`（取自消息 envelope）：用于复合外键完整性，并支持不回表 sensors 的按设备直查。
- 序列中的间隙（sequence 跳号）只用于丢失检测统计，不插补数据。

### 4.3 事件写入与 event_type 注册表
Qt 写入 device_events 的来源与 event_type 值域（冻结，新增必须经 ADR）：

| event_type | 来源 | severity |
|---|---|---|
| gateway_started / wifi_connected / wifi_disconnected / mqtt_connected / mqtt_disconnected / stm32_heartbeat_lost / stm32_heartbeat_recovered / uart_error_rate_high / uart_error_rate_recovered / publish_failed / schema_mismatch | MQTT event 转存（取消息 severity） | 见 MQTT_PROTOCOL §6.1 |
| sensor_error | Qt 由 telemetry 中 status≠ok 的 sensor，或 status=ok 但存在越界 metric 的 sensor 生成（限频：同一 device+sensor 60 秒最多 1 条） | warning |
| device_status_changed | Qt 由 status 消息引起 devices.status 变化时生成 | info |
| db_write_failed | Qt 存储层（仅写日志/错误通道；数据库不可写时无法落库） | error |

- Qt 自身检出 schema_mismatch（接收校验第 3 步）时写入 `schema_mismatch` 事件：device_id 取 Topic 段；Topic 亦不合法时仅记日志。

### 4.4 status 与命令
- **status 消息不做 message_id 去重**（遗嘱 message_id 在一次会话内固定），以最后到达者为准。
- command_history：发布命令时 INSERT `pending`；收到可关联的 response → 更新为对应终态并写 `response_json`、`completed_at_utc_ms`；Qt 超时 → `timeout`。迟到 response 只追加到 `response_json`/日志，不改变已呈现的终态。无法关联任何 command_history 记录的 response 仅记录，不入库。

## 5. 连接与 PRAGMA 决策（冻结）
- `journal_mode=WAL`、`synchronous=NORMAL`、`foreign_keys=ON`、`busy_timeout=5000`（毫秒）。
- WAL 与异常退出恢复必须在目标文件系统上经 Agent 03 实测（TEST_PLAN SQLite 场景）；实测不可用经 ADR 降级为 DELETE 模式。
- QSqlDatabase 连接按线程创建，连接名包含线程标识；不跨线程共享（AGENTS.md 强制）。

## 6. 事务与迁移
- 使用 `PRAGMA user_version` 管理版本；空库初始化后 `user_version = 1`。
- 迁移脚本位于 `desktop/qt-app/src/infrastructure/database/migrations/`，命名 `migration_00N_<slug>.sql`；每个脚本只升级一个版本。
- 迁移前自动备份库文件；迁移在事务内执行，失败回滚并将 `user_version` 保持为原值、报 `db_write_failed`。
- 迁移 001 = §2 初始 schema（含 §3 索引）。参考 DDL 见 §8。

## 7. 查询约束
- 历史查询必须限定 device_id 与时间范围，并强制 LIMIT/分页上限（默认 1000 行/页）；禁止无界查询进入 UI 线程。
- CSV 导出异步分批读取，每批 ≤1000 行。

## 8. 迁移 001 参考 DDL（规范性）
```sql
PRAGMA foreign_keys = ON;

CREATE TABLE devices (
    device_id          TEXT PRIMARY KEY,
    display_name       TEXT NOT NULL,
    status             TEXT NOT NULL DEFAULT 'unknown'
                       CHECK (status IN ('online','offline','unknown')),
    firmware_version   TEXT NULL,
    last_seen_utc_ms   INTEGER NULL,
    created_at_utc_ms  INTEGER NOT NULL,
    updated_at_utc_ms  INTEGER NOT NULL
);

CREATE TABLE sensors (
    device_id    TEXT NOT NULL REFERENCES devices(device_id),
    sensor_id    TEXT NOT NULL,
    sensor_type  TEXT NOT NULL,
    display_name TEXT NOT NULL,
    enabled      INTEGER NOT NULL DEFAULT 1,
    PRIMARY KEY (device_id, sensor_id)
);

CREATE TABLE telemetry_messages (
    message_id              TEXT PRIMARY KEY,
    device_id               TEXT NOT NULL REFERENCES devices(device_id),
    sequence                INTEGER NOT NULL,
    device_timestamp_utc_ms INTEGER NULL,
    received_at_utc_ms      INTEGER NOT NULL,
    raw_json                TEXT NOT NULL
);
CREATE INDEX idx_telemetry_messages_dev_recv
    ON telemetry_messages (device_id, received_at_utc_ms DESC);

CREATE TABLE telemetry_values (
    id          INTEGER PRIMARY KEY,
    message_id  TEXT NOT NULL REFERENCES telemetry_messages(message_id),
    device_id   TEXT NOT NULL,
    sensor_id   TEXT NOT NULL,
    metric_key  TEXT NOT NULL,
    value       REAL NOT NULL,
    unit        TEXT NOT NULL,
    status      TEXT NOT NULL DEFAULT 'ok' CHECK (status = 'ok'),
    FOREIGN KEY (device_id, sensor_id) REFERENCES sensors(device_id, sensor_id)
);
CREATE INDEX idx_telemetry_values_message ON telemetry_values (message_id);

CREATE TABLE device_events (
    id                 INTEGER PRIMARY KEY,
    device_id          TEXT NOT NULL REFERENCES devices(device_id),
    event_type         TEXT NOT NULL,
    severity           TEXT NOT NULL CHECK (severity IN ('info','warning','error')),
    message            TEXT NOT NULL,
    occurred_at_utc_ms INTEGER NOT NULL,
    raw_json           TEXT NULL
);
CREATE INDEX idx_device_events_dev_occurred
    ON device_events (device_id, occurred_at_utc_ms DESC);

CREATE TABLE command_history (
    command_id          TEXT PRIMARY KEY,
    device_id           TEXT NOT NULL REFERENCES devices(device_id),
    command             TEXT NOT NULL,
    request_json        TEXT NOT NULL,
    response_json       TEXT NULL,
    status              TEXT NOT NULL DEFAULT 'pending'
                        CHECK (status IN ('pending','success','rejected','error','timeout')),
    created_at_utc_ms   INTEGER NOT NULL,
    completed_at_utc_ms INTEGER NULL
);
CREATE INDEX idx_command_history_dev_created
    ON command_history (device_id, created_at_utc_ms DESC);

PRAGMA user_version = 1;
```

## 9. 变更记录
| 版本 | 日期 | 变更 | 依据 |
|---|---|---|---|
| 1.2.0 | 2026-11-27 | `sensors` 主键改为 (device_id, sensor_id)（修正多设备同名传感器覆盖）；`telemetry_values` 新增 `device_id` 与复合外键；索引调整：新增 idx_telemetry_values_message（外键子键索引），废止有害的 telemetry_values(sensor_id, metric_key)（查询计划实证：分页约 7.3 s → 约 1.6 ms，1 小时曲线约 22.8 s → 约 1.7 ms）；补齐设备注册的字段更新规则；明确越界 metric 逐项拒收与 sensor_error 事件；status 不做 message_id 去重；事件注册表新增 uart_error_rate_recovered；补齐 command_history 写入规则；新增规范性迁移 001 DDL | ADR-0003 |
| 1.1.0 | 2026-11-27 | M0 冻结前规范化（DB1–DB5） | ADR-0002 |
| 1.0.0 | 2026-11-27 | 初始设计 | ADR-0001 |
