-- migration_001_reference.sql — 迁移 001 参考 fixture（测试资产，非产品代码）
-- 所有权：Agent 05（tests/db_fixture/**）
-- 镜像来源：DATABASE_SCHEMA.md v1.1 §2（表）/§3（索引）/§6（user_version=1）
--
-- 用途：为 TV-DB-* 向量提供可执行判据的库结构。Agent 03 交付
-- desktop/qt-app/src/infrastructure/database/migrations/migration_001_*.sql 后，
-- TV-DB 向量集必须切换到产品迁移复跑（run_vectors.py --impl product）。
-- 冲突时以 DATABASE_SCHEMA.md 为唯一权威，fixture 仅跟随。

PRAGMA foreign_keys = ON;

-- ============================================================
-- devices — 设备注册表
-- ============================================================
CREATE TABLE devices (
    device_id         TEXT PRIMARY KEY,          -- DATA_SCHEMA §1 ID 格式
    display_name      TEXT NOT NULL,             -- 自动注册默认 = device_id
    status            TEXT NOT NULL DEFAULT 'unknown'
                      CHECK (status IN ('online','offline','unknown')),
    firmware_version  TEXT NULL,
    last_seen_utc_ms  INTEGER NULL,
    created_at_utc_ms INTEGER NOT NULL,
    updated_at_utc_ms INTEGER NOT NULL
);

-- ============================================================
-- sensors — 传感器注册表
-- ============================================================
CREATE TABLE sensors (
    sensor_id    TEXT PRIMARY KEY,
    device_id    TEXT NOT NULL REFERENCES devices(device_id),
    sensor_type  TEXT NOT NULL,                  -- DATA_SCHEMA §1 注册表精确匹配
    display_name TEXT NOT NULL,                  -- 自动注册默认 = sensor_id
    enabled      INTEGER NOT NULL DEFAULT 1
);

-- ============================================================
-- telemetry_messages — 遥测消息去重主表（QoS 1 幂等主键）
-- ============================================================
CREATE TABLE telemetry_messages (
    message_id              TEXT PRIMARY KEY,   -- MQTT message_id（device 内唯一）
    device_id               TEXT NOT NULL REFERENCES devices(device_id),
    sequence                INTEGER NOT NULL,   -- payload 业务采样序列
    device_timestamp_utc_ms INTEGER NULL,       -- timestamp_utc_ms=null → NULL
    received_at_utc_ms      INTEGER NOT NULL,   -- Qt 收到时刻
    raw_json                TEXT NOT NULL       -- 原始 MQTT JSON 原文
);

CREATE INDEX idx_telemetry_messages_dev_recv
    ON telemetry_messages (device_id, received_at_utc_ms DESC);

-- ============================================================
-- telemetry_values — 有效样本值（仅 status=ok 且在范围内）
-- ============================================================
CREATE TABLE telemetry_values (
    id          INTEGER PRIMARY KEY,
    message_id  TEXT NOT NULL REFERENCES telemetry_messages(message_id),
    sensor_id   TEXT NOT NULL REFERENCES sensors(sensor_id),
    metric_key  TEXT NOT NULL,                   -- DATA_SCHEMA §2 注册表
    value       REAL NOT NULL,
    unit        TEXT NOT NULL,
    status      TEXT NOT NULL DEFAULT 'ok'
                CHECK (status = 'ok')            -- DB3：恒为 ok
);

CREATE INDEX idx_telemetry_values_sensor_metric
    ON telemetry_values (sensor_id, metric_key);

-- ============================================================
-- device_events — 事件流水
-- ============================================================
CREATE TABLE device_events (
    id                  INTEGER PRIMARY KEY,
    device_id           TEXT NOT NULL REFERENCES devices(device_id),
    event_type          TEXT NOT NULL,           -- DB §4.3 注册表
    severity            TEXT NOT NULL
                        CHECK (severity IN ('info','warning','error')),
    message             TEXT NOT NULL,
    occurred_at_utc_ms  INTEGER NOT NULL,
    raw_json            TEXT NULL
);

CREATE INDEX idx_device_events_dev_occurred
    ON device_events (device_id, occurred_at_utc_ms DESC);

-- ============================================================
-- command_history — 命令生命周期
-- ============================================================
CREATE TABLE command_history (
    command_id         TEXT PRIMARY KEY,         -- 与 MQTT command_id 一致
    device_id          TEXT NOT NULL REFERENCES devices(device_id),
    command            TEXT NOT NULL,            -- MQTT_PROTOCOL §8 白名单
    request_json       TEXT NOT NULL,
    response_json      TEXT NULL,
    status             TEXT NOT NULL DEFAULT 'pending'
                       CHECK (status IN ('pending','success','rejected','error','timeout')),
    created_at_utc_ms  INTEGER NOT NULL,
    completed_at_utc_ms INTEGER NULL             -- 仅终态非 NULL
);

CREATE INDEX idx_command_history_dev_created
    ON command_history (device_id, created_at_utc_ms DESC);

-- ============================================================
-- 版本标记（DATABASE_SCHEMA §6：空库初始化后 user_version = 1）
-- ============================================================
PRAGMA user_version = 1;
