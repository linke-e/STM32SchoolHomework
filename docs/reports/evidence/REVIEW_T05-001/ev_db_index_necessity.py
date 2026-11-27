# -*- coding: utf-8 -*-
# Evidence attachment of docs/reports/REVIEW_T05-001_o1.md (Agent 00 review of Agent 05 O1 delivery).
# Read-only against the repository: probes only import Agent 05's reference implementation / fixture.
# Run from any directory:  python -I <script>
"""Agent 00: is idx_telemetry_values_query needed, or does idx_telemetry_values_message alone suffice?"""
import os
REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), *[".."] * 4))
import sqlite3, os, time, tempfile, importlib.util
tmp = tempfile.mkdtemp(prefix="a00db3_")
here = os.path.dirname(os.path.abspath(__file__))
# reuse the exact DDL from the probe that produced the v1.2 validation
src = open(os.path.join(here, "ev_db_v12_candidate.py"), encoding="utf-8").read()
V12 = src.split('V12 = """', 1)[1].split('"""', 1)[0]
V12_novq = V12.replace(
    "CREATE INDEX idx_telemetry_values_query ON telemetry_values (device_id, sensor_id, metric_key, message_id);", "")
assert V12_novq != V12
out = []
P = out.append


def build(ddl):
    c = sqlite3.connect(os.path.join(tmp, f"p{time.time_ns()}.db"))
    c.execute("PRAGMA journal_mode=WAL")
    c.executescript(ddl)
    N = 120000  # ~7 days at 5 s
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
    return c, base, N


PAGE = ("SELECT m.received_at_utc_ms, v.sensor_id, v.metric_key, v.value "
        "FROM telemetry_messages m JOIN telemetry_values v ON v.message_id = m.message_id "
        "WHERE m.device_id = ? AND m.received_at_utc_ms BETWEEN ? AND ? ORDER BY m.received_at_utc_ms DESC LIMIT 1000")
SERIES_PLAIN = ("SELECT m.received_at_utc_ms, v.value FROM telemetry_messages m "
                "JOIN telemetry_values v ON v.message_id = m.message_id "
                "WHERE m.device_id = ? AND m.received_at_utc_ms BETWEEN ? AND ? AND v.sensor_id = ? AND v.metric_key = ?")
SERIES_DEV = ("SELECT m.received_at_utc_ms, v.value FROM telemetry_messages m "
              "JOIN telemetry_values v ON v.message_id = m.message_id AND v.device_id = m.device_id "
              "WHERE m.device_id = ? AND m.received_at_utc_ms BETWEEN ? AND ? AND v.sensor_id = ? AND v.metric_key = ?")
LAST = ("SELECT m.received_at_utc_ms, v.value FROM telemetry_messages m "
        "JOIN telemetry_values v ON v.message_id = m.message_id "
        "WHERE m.device_id = ? AND v.sensor_id = ? AND v.metric_key = ? ORDER BY m.received_at_utc_ms DESC LIMIT 1")
EVENTS = ("SELECT * FROM device_events WHERE device_id = ? AND occurred_at_utc_ms BETWEEN ? AND ? ORDER BY occurred_at_utc_ms DESC LIMIT 1000")


def bench(c, label, last, N):
    hour = 3600 * 1000
    for name, q, args in (
            ("PAGE 1000 (1h window)", PAGE, ("stm32_001", last - hour, last)),
            ("SERIES 1h plain", SERIES_PLAIN, ("stm32_001", last - hour, last, "sensor_001", "temperature_c")),
            ("SERIES 1h +device join", SERIES_DEV, ("stm32_001", last - hour, last, "sensor_001", "temperature_c")),
            ("SERIES 1d plain", SERIES_PLAIN, ("stm32_001", last - 24 * hour, last, "sensor_001", "temperature_c")),
            ("SERIES 7d plain", SERIES_PLAIN, ("stm32_001", last - 7 * 24 * hour, last, "sensor_001", "temperature_c")),
            ("SERIES 7d +device join", SERIES_DEV, ("stm32_001", last - 7 * 24 * hour, last, "sensor_001", "temperature_c")),
            ("LATEST single value", LAST, ("stm32_001", "sensor_001", "temperature_c"))):
        plan = [r[3] for r in c.execute("EXPLAIN QUERY PLAN " + q, args)]
        best = 1e9
        for _ in range(3):
            t = time.perf_counter()
            rows = c.execute(q, args).fetchall()
            best = min(best, (time.perf_counter() - t) * 1000)
        P(f"[{label}] {name}: rows={len(rows)} {best:.1f} ms")
        for line in plan:
            P("      " + line)
    t = time.perf_counter()
    c.execute("BEGIN")
    for i in range(1000):
        c.execute("INSERT INTO telemetry_messages VALUES (?,?,?,?,?,?)", (f"x-{i}", "stm32_001", i, 1, 1, "{}"))
        for k in ("temperature_c", "humidity_rh"):
            c.execute("INSERT INTO telemetry_values (message_id,device_id,sensor_id,metric_key,value,unit) VALUES (?,?,?,?,?,?)",
                      (f"x-{i}", "stm32_001", "sensor_001", k, 1.0, "u"))
    c.execute("COMMIT")
    P(f"[{label}] write 1000 msg x 2 values (single tx): {(time.perf_counter() - t) * 1000:.1f} ms")


for label, ddl in (("message-id index only", V12_novq), ("message-id + 4-col query index", V12)):
    c, base, N = build(ddl)
    last = base + (N - 1) * 5000
    bench(c, label, last, N)
    c.close()
open(os.path.join(here, "db_probe3_out.txt"), "w", encoding="utf-8").write("\n".join(out))
print("done")
