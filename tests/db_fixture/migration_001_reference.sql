-- migration_001_reference.sql — 迁移 001 参考 fixture（测试资产，非产品代码）
-- 所有权：Agent 05（tests/db_fixture/**）
-- 来源：DATABASE_SCHEMA.md v1.2 §8「迁移 001 参考 DDL（规范性）」**原样复制**。
-- 冲突时以 DATABASE_SCHEMA.md 为唯一权威，fixture 仅跟随（TEST_PLAN 判据质量要求）。
--
-- 用途：为 TV-DB-* 向量提供可执行判据的库结构（v1.2：sensors 复合主键、
-- telemetry_values.device_id + 复合外键、索引集 idx_telemetry_values_message）。
-- Agent 03 交付产品迁移后，TV-DB 向量集必须切换 --impl product 复跑（run_vectors.py）。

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
