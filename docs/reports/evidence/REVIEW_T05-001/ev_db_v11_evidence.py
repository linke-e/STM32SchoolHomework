# -*- coding: utf-8 -*-
# Evidence attachment of docs/reports/REVIEW_T05-001_o1.md (Agent 00 review of Agent 05 O1 delivery).
# Read-only against the repository: probes only import Agent 05's reference implementation / fixture.
# Run from any directory:  python -I <script>
"""Agent 00 review probe: DB design evidence against the Agent 05 fixture (read-only on repo)."""
import os
REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), *[".."] * 4))
import sqlite3, os, sys, time, tempfile, json
FIX = os.path.join(REPO_ROOT, "tests", "db_fixture", "migration_001_reference.sql")
sql = open(FIX, encoding="utf-8").read()
tmp = tempfile.mkdtemp(prefix="a00db_")


def new_db():
    c = sqlite3.connect(os.path.join(tmp, f"p{time.time_ns()}.db"))
    c.execute("PRAGMA journal_mode=WAL")
    c.execute("PRAGMA foreign_keys=ON")
    c.executescript(sql)
    return c


def insert_tel(c, tel):
    now = tel["received_at_utc_ms"]
    c.execute("BEGIN IMMEDIATE")
    c.execute("INSERT INTO devices (device_id, display_name, status, created_at_utc_ms, updated_at_utc_ms, last_seen_utc_ms) "
              "VALUES (?, ?, 'unknown', ?, ?, ?) ON CONFLICT(device_id) DO UPDATE SET last_seen_utc_ms=excluded.last_seen_utc_ms, "
              "updated_at_utc_ms=excluded.updated_at_utc_ms", (tel["device_id"], tel["device_id"], now, now, now))
    for s in tel["sensors"]:
        c.execute("INSERT INTO sensors (sensor_id, device_id, sensor_type, display_name) VALUES (?, ?, ?, ?) "
                  "ON CONFLICT(sensor_id) DO UPDATE SET sensor_type=excluded.sensor_type",
                  (s["sensor_id"], tel["device_id"], s["sensor_type"], s["sensor_id"]))
    c.execute("INSERT INTO telemetry_messages (message_id, device_id, sequence, device_timestamp_utc_ms, received_at_utc_ms, raw_json) "
              "VALUES (?, ?, ?, ?, ?, '{}')", (tel["message_id"], tel["device_id"], tel["sequence"], None, now))
    for s in tel["sensors"]:
        if s.get("status") != "ok":
            continue
        for k, v in s["values"].items():
            c.execute("INSERT INTO telemetry_values (message_id, sensor_id, metric_key, value, unit, status) VALUES (?, ?, ?, ?, 'x', 'ok')",
                      (tel["message_id"], s["sensor_id"], k, v))
    c.execute("COMMIT")


out = []
P = out.append
P("=== E1: sensors global PK (v1.1) with two devices both owning sensor_001 ===")
c = new_db()
insert_tel(c, {"message_id": "m-a", "device_id": "stm32_001", "sequence": 1, "received_at_utc_ms": 1000,
               "sensors": [{"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok", "values": {"temperature_c": 25.0}}]})
insert_tel(c, {"message_id": "m-b", "device_id": "stm32_002", "sequence": 1, "received_at_utc_ms": 1001,
               "sensors": [{"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok", "values": {"temperature_c": 30.0}}]})
P("sensors rows: " + str(c.execute("SELECT sensor_id, device_id FROM sensors").fetchall()))
P("value 30.0 (belongs to stm32_002) joined to sensor owner: " + str(
    c.execute("SELECT s.device_id, v.value FROM telemetry_values v JOIN sensors s ON s.sensor_id=v.sensor_id WHERE v.value=30.0").fetchall()))
P("history query for stm32_001 joined via sensors: " + str(
    c.execute("SELECT v.value FROM telemetry_messages m JOIN telemetry_values v ON v.message_id=m.message_id "
              "JOIN sensors s ON s.sensor_id=v.sensor_id WHERE m.device_id='stm32_001' AND s.device_id='stm32_001'").fetchall()))
c.close()

P("\n=== E2: query plans / timing with 60k messages x 3 values (~3.5 days at 5 s) ===")
c = new_db()
N = 60000
base = 1795750000000
c.execute("BEGIN")
c.execute("INSERT INTO devices VALUES ('stm32_001','stm32_001','online','1.0.0',0,0,0)")
for sid, st in (("sensor_001", "DHT22"), ("sensor_002", "BH1750")):
    c.execute("INSERT INTO sensors VALUES (?, 'stm32_001', ?, ?, 1)", (sid, st, sid))
c.executemany("INSERT INTO telemetry_messages VALUES (?,?,?,?,?,?)",
              ((f"m-{i}", "stm32_001", i, base + i * 5000, base + i * 5000, "{}") for i in range(N)))
c.executemany("INSERT INTO telemetry_values (message_id, sensor_id, metric_key, value, unit, status) VALUES (?,?,?,?,?,?)",
              ((f"m-{i}", sid, k, 1.0, "u", "ok") for i in range(N) for (sid, k) in
               (("sensor_001", "temperature_c"), ("sensor_001", "humidity_rh"), ("sensor_002", "illuminance_lux"))))
c.execute("COMMIT")

Q_PAGE = ("SELECT m.received_at_utc_ms, v.sensor_id, v.metric_key, v.value "
          "FROM telemetry_messages m JOIN telemetry_values v ON v.message_id = m.message_id "
          "WHERE m.device_id = 'stm32_001' AND m.received_at_utc_ms BETWEEN ? AND ? "
          "ORDER BY m.received_at_utc_ms DESC LIMIT 1000")
Q_SERIES = ("SELECT m.received_at_utc_ms, v.value "
            "FROM telemetry_messages m JOIN telemetry_values v ON v.message_id = m.message_id "
            "WHERE m.device_id = 'stm32_001' AND m.received_at_utc_ms BETWEEN ? AND ? "
            "AND v.sensor_id = 'sensor_001' AND v.metric_key = 'temperature_c'")
last = base + (N - 1) * 5000
args = (last - 3600 * 1000, last)  # last 1 hour = 720 messages


def bench(label):
    for name, q in (("PAGE(1000)", Q_PAGE), ("SERIES(1h)", Q_SERIES)):
        plan = [r[3] for r in c.execute("EXPLAIN QUERY PLAN " + q, args)]
        t = time.perf_counter()
        rows = c.execute(q, args).fetchall()
        ms = (time.perf_counter() - t) * 1000
        P(f"[{label}] {name}: rows={len(rows)} {ms:.1f} ms")
        for line in plan:
            P("      " + line)


bench("v1.1 indexes (as frozen)")
c.execute("CREATE INDEX idx_tv_message ON telemetry_values(message_id)")
bench("+ telemetry_values(message_id)")
c.execute("CREATE INDEX idx_tv_sensor_metric_message ON telemetry_values(sensor_id, metric_key, message_id)")
bench("+ (sensor_id, metric_key, message_id)")
P("\nFK child-key check (PRAGMA foreign_key_check): " + str(c.execute("PRAGMA foreign_key_check").fetchall()[:3]))
c.close()
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "db_probe_out.txt"), "w", encoding="utf-8").write("\n".join(out))
print("done")
