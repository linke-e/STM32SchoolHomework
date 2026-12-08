# Agent 00: independent re-check of RPT-T05-006 from the raw evidence and the Qt database (read-only).
import json, os, re, sqlite3, statistics, sys, time
out = open(r"C:\Windows\TEMP\a00r6\soak_verify.txt", "w", encoding="utf-8")
REPO = os.path.join("E:\Cache\RemoteStore", [n for n in os.listdir("E:\Cache\RemoteStore") if n.startswith("\u57fa\u4e8e")][0])
EV = os.path.join(REPO, "tests", "reports", "evidence", "RPT-T05-006_soak9h")

# ---- B. Qt database ----
db = os.path.join(REPO, "desktop", "qt-app", "build", "data", "telemetry.db")
con = sqlite3.connect("file:" + db.replace("\\", "/") + "?mode=ro", uri=True)
cur = con.cursor()
cur.execute("PRAGMA table_info(telemetry_messages)")
cols = [r[1] for r in cur.fetchall()]
out.write("telemetry_messages columns: %s\n" % cols)
tcol = [c for c in cols if "received" in c][0]
scol = [c for c in cols if "seq" in c][0]
# window 2026-12-07 22:24:32 .. 2026-12-08 07:24:53 local (UTC+8)
def ms(s):
    return int(time.mktime(time.strptime(s, "%Y-%m-%d %H:%M:%S")) * 1000)
w0, w1 = ms("2026-12-07 22:24:32"), ms("2026-12-08 07:24:53")
cur.execute("SELECT %s, %s FROM telemetry_messages WHERE %s>=? AND %s<=? ORDER BY %s" % (scol, tcol, tcol, tcol, tcol), (w0, w1))
rows = cur.fetchall()
seqs = [r[0] for r in rows]
gaps = [(a, b) for a, b in zip(seqs, seqs[1:]) if b - a != 1]
out.write("Qt window rows=%d seq %d..%d duplicates=%d discontinuities=%s span_h=%.2f\n" % (
    len(rows), seqs[0], seqs[-1], len(seqs) - len(set(seqs)), gaps[:10], (rows[-1][1] - rows[0][1]) / 3.6e6))
# rows just outside the window (continuity across the window edges)
cur.execute("SELECT COUNT(*) FROM telemetry_messages WHERE %s>=? AND %s<?" % (tcol, tcol), (w0 - 120000, w0))
out.write("rows in the 2 minutes before the window: %d\n" % cur.fetchone()[0])
rawcol = [c for c in cols if "raw" in c or "payload" in c]
gw_drops = 0
if rawcol:
    cur.execute("SELECT %s FROM telemetry_messages WHERE %s>=? AND %s<=? ORDER BY %s" % (rawcol[0], tcol, tcol, tcol), (w0, w1))
    ups = []
    for (raw,) in cur.fetchall():
        mm = re.search(r'"gateway_uptime_ms":\s*(\d+)', raw or "")
        if mm: ups.append(int(mm.group(1)))
    gw_drops = sum(1 for a, b in zip(ups, ups[1:]) if b < a)
    out.write("gateway uptime from stored payloads: n=%d first=%d last=%d (=%.2f h) drops=%d\n" % (
        len(ups), ups[0], ups[-1], ups[-1] / 3.6e6, gw_drops))
cur.execute("SELECT metric_key, unit, COUNT(*), MIN(value), MAX(value), AVG(value) FROM telemetry_values v "
            "JOIN telemetry_messages m ON m.message_id=v.message_id WHERE m.%s>=? AND m.%s<=? GROUP BY metric_key, unit" % (tcol, tcol), (w0, w1))
for r in cur.fetchall():
    out.write("value metric=%s unit=%r n=%d min=%s max=%s avg=%s\n" % (r[0], r[1], r[2], r[3], r[4], r[5]))
cur.execute("SELECT name FROM sqlite_master WHERE type='table'")
tabs = [r[0] for r in cur.fetchall()]
for t in ("device_events", "command_history"):
    if t in tabs:
        cur.execute("PRAGMA table_info(%s)" % t)
        c2 = [r[1] for r in cur.fetchall()]
        tc = [c for c in c2 if "at" in c or "time" in c]
        if tc:
            cur.execute("SELECT COUNT(*) FROM %s WHERE %s>=? AND %s<=?" % (t, tc[0], tc[0]), (w0, w1))
            out.write("%s rows in window: %d (columns %s)\n" % (t, cur.fetchone()[0], c2))
cur.execute("SELECT COUNT(*), MAX(%s) FROM telemetry_messages" % tcol)
out.write("db now: total=%s latest=%s\n" % (cur.fetchone(), time.strftime("%m-%d %H:%M:%S", time.localtime(cur.execute("SELECT MAX(%s)/1000 FROM telemetry_messages" % tcol).fetchone()[0]))))
con.close()
out.close()
