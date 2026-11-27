# -*- coding: utf-8 -*-
"""Agent 00 final validation: (1) the normative DDL extracted verbatim from DATABASE_SCHEMA.md executes and
matches the validated schema; (2) every intra-doc link/target referenced by the v1.2 docs exists."""
import os, re, sqlite3, tempfile, glob
ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), *[".."] * 4))
os.chdir(ROOT)
out = []
P = out.append

# ---- 1. DDL from the doc ----
doc = open("docs/database/DATABASE_SCHEMA.md", encoding="utf-8").read()
m = re.search(r"## 8\. 迁移 001 参考 DDL（规范性）\s*```sql\n(.*?)```", doc, re.S)
ddl = m.group(1)
tmp = tempfile.mkdtemp(prefix="a00ddl_")
c = sqlite3.connect(os.path.join(tmp, "doc.db"))
c.execute("PRAGMA journal_mode=WAL")
c.executescript(ddl)
P("DDL executes: OK")
P("user_version = %s" % c.execute("PRAGMA user_version").fetchone()[0])
objs = c.execute("SELECT type, name FROM sqlite_master WHERE name NOT LIKE 'sqlite_%' ORDER BY type, name").fetchall()
P("objects: " + str(objs))
P("sensors PK columns: " + str([r[1] for r in c.execute("PRAGMA table_info(sensors)") if r[5]]))
P("telemetry_values FKs: " + str(c.execute("PRAGMA foreign_key_list(telemetry_values)").fetchall()))
P("harmful index present? " + str(bool(c.execute("SELECT 1 FROM sqlite_master WHERE name='idx_telemetry_values_sensor_metric'").fetchone())))
P("FK child index present? " + str(bool(c.execute("SELECT 1 FROM sqlite_master WHERE name='idx_telemetry_values_message'").fetchone())))
# the rejected 4-col index must NOT be in the doc DDL
P("rejected 4-col index in DDL? " + str("idx_telemetry_values_query" in ddl))
c.close()

# ---- 2. referenced targets exist ----
targets = {
    "docs/reports/REVIEW_T05-001_o1.md": None,
    "docs/reports/M0_GATE_REVIEW.md": None,
    "docs/decisions/ADR/ADR-0003-o1-review-adjudication-v12.md": None,
    "docs/decisions/IMPACT_ANALYSIS_ADR-0003.md": None,
    "docs/decisions/IMPACT_ANALYSIS_TEMPLATE.md": None,
    "docs/decisions/ADR/README.md": None,
    "docs/decisions/ADR/ADR-TEMPLATE.md": None,
    "tests/reports/SIMULATED/RPT-T05-001_tv_vectors_simulated.md": None,
}
for t in targets:
    P(("OK   " if os.path.exists(t) else "MISSING ") + t)

# links inside ADR-0003 / impact analysis / README (markdown relative links)
bad = []
for f in ["docs/decisions/ADR/ADR-0003-o1-review-adjudication-v12.md", "docs/decisions/IMPACT_ANALYSIS_ADR-0003.md",
          "docs/decisions/ADR/README.md", "docs/decisions/ADR/ADR-0002-errorcode-and-enum-registries.md",
          "docs/decisions/IMPACT_ANALYSIS_M0_NORMALIZATION.md", "docs/reports/M0_GATE_REVIEW.md"]:
    base = os.path.dirname(f)
    for link in re.findall(r"\]\(([^)#]+)\)", open(f, encoding="utf-8").read()):
        if link.startswith("http"):
            continue
        if not os.path.exists(os.path.normpath(os.path.join(base, link))):
            bad.append((f, link))
P("broken markdown links: " + (str(bad) if bad else "none"))

# ---- 3. doc version headers ----
for f in ["docs/protocol/UART_PROTOCOL.md", "docs/protocol/MQTT_PROTOCOL.md", "docs/protocol/DATA_SCHEMA.md",
          "docs/database/DATABASE_SCHEMA.md", "docs/agents/INTERFACE_CONTRACTS.md", "docs/development/TEST_PLAN.md",
          "docs/architecture/SYSTEM_ARCHITECTURE.md", "README.md"]:
    head = open(f, encoding="utf-8").read(400)
    ver = re.search(r"(V?\d+\.\d+\.\d+)", head.split("\n")[2] if len(head.split("\n")) > 2 else head)
    P(f"{f}: {ver.group(1) if ver else '?'}")

# ---- 4. section anchors cited from other docs still exist in the protocol docs ----
uart = open("docs/protocol/UART_PROTOCOL.md", encoding="utf-8").read()
mqtt = open("docs/protocol/MQTT_PROTOCOL.md", encoding="utf-8").read()
ds = open("docs/protocol/DATA_SCHEMA.md", encoding="utf-8").read()
def secs(text):
    return set(re.findall(r"^#{2,3} (\d+(?:\.\d+)?)", text, re.M))
P("UART sections: " + " ".join(sorted(secs(uart), key=lambda s: [int(x) for x in s.split('.')])))
P("MQTT sections: " + " ".join(sorted(secs(mqtt), key=lambda s: [int(x) for x in s.split('.')])))
P("DATA_SCHEMA sections: " + " ".join(sorted(secs(ds), key=lambda s: [int(x) for x in s.split('.')])))

here = os.path.dirname(os.path.abspath(__file__))
open(os.path.join(here, "final_validation_out.txt"), "w", encoding="utf-8").write("\n".join(out))
print("done")
