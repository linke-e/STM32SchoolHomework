# -*- coding: utf-8 -*-
# Evidence attachment of docs/reports/REVIEW_T05-001_o1.md (Agent 00 review of Agent 05 O1 delivery).
# Read-only against the repository: probes only import Agent 05's reference implementation / fixture.
# Run from any directory:  python -I <script>
"""Agent 00 review probe: validate the candidate v1.2 schema (composite PK + revised indexes)."""
import os
REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), *[".."] * 4))
import sqlite3, os, time, tempfile
tmp = tempfile.mkdtemp(prefix="a00db2_")
V12 = """
PRAGMA foreign_keys = ON;
CREATE TABLE devices (
    device_id TEXT PRIMARY KEY, display_name TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'unknown' CHECK (status IN ('online','offline','unknown')),
    firmware_version TEXT NULL, last_seen_utc_ms INTEGER NULL,
    created_at_utc_ms INTEGER NOT NULL, updated_at_utc_ms INTEGER NOT NULL);
CREATE TABLE sensors (
    device_id TEXT NOT NULL REFERENCES devices(device_id),
    sensor_id TEXT NOT NULL,
    sensor_type TEXT NOT NULL, display_name TEXT NOT NULL,
    enabled INTEGER NOT NULL DEFAULT 1,
    PRIMARY KEY (device_id, sensor_id));
CREATE TABLE telemetry_messages (
    message_id TEXT PRIMARY KEY,
    device_id TEXT NOT NULL REFERENCES devices(device_id),
    sequence INTEGER NOT NULL, device_timestamp_utc_ms INTEGER NULL,
    received_at_utc_ms INTEGER NOT NULL, raw_json TEXT NOT NULL);
CREATE INDEX idx_telemetry_messages_dev_recv ON telemetry_messages (device_id, received_at_utc_ms DESC);
CREATE TABLE telemetry_values (
    id INTEGER PRIMARY KEY,
    message_id TEXT NOT NULL REFERENCES telemetry_messages(message_id),
    device_id TEXT NOT NULL, sensor_id TEXT NOT NULL,
    metric_key TEXT NOT NULL, value REAL NOT NULL, unit TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'ok' CHECK (status = 'ok'),
    FOREIGN KEY (device_id, sensor_id) REFERENCES sensors(device_id, sensor_id));
CREATE INDEX idx_telemetry_values_message ON telemetry_values (message_id);
CREATE INDEX idx_telemetry_values_query ON telemetry_values (device_id, sensor_id, metric_key, message_id);
CREATE TABLE device_events (
    id INTEGER PRIMARY KEY, device_id TEXT NOT NULL REFERENCES devices(device_id),
    event_type TEXT NOT NULL, severity TEXT NOT NULL CHECK (severity IN ('info','warning','error')),
    message TEXT NOT NULL, occurred_at_utc_ms INTEGER NOT NULL, raw_json TEXT NULL);
CREATE INDEX idx_device_events_dev_occurred ON device_events (device_id, occurred_at_utc_ms DESC);
CREATE TABLE command_history (
    command_id TEXT PRIMARY KEY, device_id TEXT NOT NULL REFERENCES devices(device_id),
    command TEXT NOT NULL, request_json TEXT NOT NULL, response_json TEXT NULL,
    status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending','success','rejected','error','timeout')),
    created_at_utc_ms INTEGER NOT NULL, completed_at_utc_ms INTEGER NULL);
CREATE INDEX idx_command_history_dev_created ON command_history (device_id, created_at_utc_ms DESC);
PRAGMA user_version = 1;
"""
c = sqlite3.connect(os.path.join(tmp, "v12.db"))
c.execute("PRAGMA journal_mode=WAL")
c.executescript(V12)
out = []
P = out.append
# E1 again on v1.2: two devices each owning sensor_001
c.execute("INSERT INTO devices VALUES ('stm32_001','stm32_001','unknown',NULL,0,0,0)")
c.execute("INSERT INTO devices VALUES ('stm32_002','stm32_002','unknown',NULL,0,0,0)")
c.execute("INSERT INTO sensors VALUES ('stm32_001','sensor_001','DHT22','sensor_001',1)")
c.execute("INSERT INTO sensors VALUES ('stm32_002','sensor_001','DHT22','sensor_001',1)")
c.execute("INSERT INTO telemetry_messages VALUES ('m-a','stm32_001',1,NULL,1000,'{}')")
c.execute("INSERT INTO telemetry_messages VALUES ('m-b','stm32_002',1,NULL,1001,'{}')")
c.execute("INSERT INTO telemetry_values (message_id,device_id,sensor_id,metric_key,value,unit) VALUES ('m-a','stm32_001','sensor_001','temperature_c',25.0,'C')")
c.execute("INSERT INTO telemetry_values (message_id,device_id,sensor_id,metric_key,value,unit) VALUES ('m-b','stm32_002','sensor_001','temperature_c',30.0,'C')")
P("E1 on v1.2: sensors rows = " + str(c.execute("SELECT device_id, sensor_id FROM sensors ORDER BY 1").fetchall()))
P("E1 on v1.2: values by device = " + str(c.execute("SELECT device_id, value FROM telemetry_values ORDER BY 1").fetchall()))
try:
    c.execute("INSERT INTO telemetry_values (message_id,device_id,sensor_id,metric_key,value,unit) VALUES ('m-b','stm32_002','sensor_999','temperature_c',1.0,'C')")
    P("E1 on v1.2: FK violation NOT enforced")
except sqlite3.IntegrityError as e:
    P("E1 on v1.2: composite FK enforced -> " + str(e))
c.execute("DELETE FROM telemetry_values"); c.execute("DELETE FROM telemetry_messages"); c.execute("DELETE FROM sensors"); c.execute("DELETE FROM devices")
c.commit()
N = 60000
base = 1795750000000
c.execute("BEGIN")
c.execute("INSERT INTO devices VALUES ('stm32_001','stm32_001','online','1.0.0',0,0,0)")
c.execute("INSERT INTO devices VALUES ('stm32_002','stm32_002','online','1.0.0',0,0,0)")
for d in ("stm32_001", "stm32_002"):
    for sid, st in (("sensor_001", "DHT22"), ("sensor_002", "BH1750")):
        c.execute("INSERT INTO sensors VALUES (?, ?, ?, ?, 1)", (d, sid, st, sid))
c.executemany("INSERT INTO telemetry_messages VALUES (?,?,?,?,?,?)",
              ((f"m-{d}-{i}", d, i, base + i * 5000, base + i * 5000, "{}") for d in ("stm32_001", "stm32_002") for i in range(N)))
c.executemany("INSERT INTO telemetry_values (message_id,device_id,sensor_id,metric_key,value,unit) VALUES (?,?,?,?,?,?)",
              ((f"m-{d}-{i}", d, sid, k, 1.0, "u") for d in ("stm32_001", "stm32_002") for i in range(N) for (sid, k) in
               (("sensor_001", "temperature_c"), ("sensor_001", "humidity_rh"), ("sensor_002", "illuminance_lux"))))
c.execute("COMMIT")
P(f"\nE2 on v1.2: 2 devices x {N} messages x 3 values")
last = base + (N - 1) * 5000
Q_PAGE = ("SELECT m.received_at_utc_ms, v.sensor_id, v.metric_key, v.value "
          "FROM telemetry_messages m JOIN telemetry_values v ON v.message_id = m.message_id "
          "WHERE m.device_id = ? AND m.received_at_utc_ms BETWEEN ? AND ? "
          "ORDER BY m.received_at_utc_ms DESC LIMIT 1000")
Q_SERIES = ("SELECT m.received_at_utc_ms, v.value FROM telemetry_messages m "
            "JOIN telemetry_values v ON v.message_id = m.message_id AND v.device_id = m.device_id "
            "WHERE m.device_id = ? AND m.received_at_utc_ms BETWEEN ? AND ? "
            "AND v.sensor_id = ? AND v.metric_key = ?")
Q_SERIES_NOIDX_HINT = ("SELECT m.received_at_utc_ms, v.value FROM telemetry_messages m "
                       "JOIN telemetry_values v ON v.message_id = m.message_id "
                       "WHERE m.device_id = ? AND m.received_at_utc_ms BETWEEN ? AND ? "
                       "AND v.sensor_id = ? AND v.metric_key = ?")
for name, q, args in (
        ("PAGE last 1000", Q_PAGE, ("stm32_001", last - 3600 * 1000, last)),
        ("SERIES 1h (join on device)", Q_SERIES, ("stm32_001", last - 3600 * 1000, last, "sensor_001", "temperature_c")),
        ("SERIES 1h (no device join cond)", Q_SERIES_NOIDX_HINT, ("stm32_001", last - 3600 * 1000, last, "sensor_001", "temperature_c")),
        ("SERIES 30d (join on device)", Q_SERIES, ("stm32_001", last - 30 * 86400 * 1000, last, "sensor_001", "temperature_c"))):
    plan = [r[3] for r in c.execute("EXPLAIN QUERY PLAN " + q, args)]
    t = time.perf_counter()
    rows = c.execute(q, args).fetchall()
    ms = (time.perf_counter() - t) * 1000
    P(f"[{name}] rows={len(rows)} {ms:.1f} ms")
    for line in plan:
        P("      " + line)
P("fk check: " + str(c.execute("PRAGMA foreign_key_check").fetchall()[:2]))
P("integrity: " + str(c.execute("PRAGMA integrity_check").fetchone()))
c.close()
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "db_probe2_out.txt"), "w", encoding="utf-8").write("\n".join(out))
print("done")
