-- migration_001_initial.sql — 初始 schema（迁移 001）
-- 唯一权威来源：docs/database/DATABASE_SCHEMA.md v1.2 §8（规范性 DDL）。
-- 本文件为其逐字镜像；修改前必须先修改 DATABASE_SCHEMA.md 并经 ADR。
-- 所有权：Agent 03（数据库迁移）。
--
-- 执行语义（DATABASE_SCHEMA §6，由 MigrationRunner 保证）：
--   - 以 PRAGMA user_version 为闸门：仅 user_version=0 的空库执行；
--   - 事务内逐语句执行，任一失败整体回滚、user_version 保持原值并报 db_write_failed；
--   - 迁移前自动备份库文件（VACUUM INTO 带时间戳副本）。
--
-- 注：文件内的 PRAGMA foreign_keys=ON 在事务内是 no-op（SQLite 语义），
-- 与 §8 DDL 原文保持一致；真正的 FK 开关由 DatabaseManager 在每个连接上设置。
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
