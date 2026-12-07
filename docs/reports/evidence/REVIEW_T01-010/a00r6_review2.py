# Agent 00: RPT-T01-010 review - four call-site reverts in scratch copies.
import hashlib, os, sys
sys.path.insert(0, r"C:\Windows\TEMP\a00r6")
import a00r6_review as m
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

def md5(p):
    return hashlib.md5(open(p, "rb").read()).hexdigest()

# product code unchanged since the RPT-T01-009 review?
pris = os.path.join(m.WORK, "v_lint_clean", "app")
for root, _, files in os.walk(os.path.join(m.REPO, "app")):
    for fn in files:
        if fn.endswith((".c", ".h")):
            cur = os.path.join(root, fn)
            rel = os.path.relpath(cur, os.path.join(m.REPO, "app"))
            old = os.path.join(pris, rel)
            if os.path.exists(old) and md5(cur) != md5(old):
                print("PRODUCT FILE CHANGED SINCE LAST REVIEW:", rel)
print("md5 check done (no line above = unchanged)")

r = m.build_and_run("r2_clean", os.path.join(m.REPO, "host_tests"))
print("  app_main.c md5 =", md5(os.path.join(m.REPO, r"app\app_main.c")),
      " command_handler.c md5 =", md5(os.path.join(m.REPO, r"app\commands\command_handler.c")))

CH_OLD = ("            sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy, not\n"
          "                                         * the sparse smgr_sample() base */\n"
          "            uint8_t n = smgr_snapshot(snap, 2u);\n"
          "\n"
          "            (void)app_tx_sensor_status(bsp_dbg_now(), snap, n);")
CH_NEW = ("            uint8_t n = smgr_count();\n"
          "\n"
          "            (void)app_tx_sensor_status(bsp_dbg_now(), smgr_sample(0), n);")
AM = os.path.join("app", "app_main.c")
revs = {
    "r2_rev1_cycle_done": (AM,
        "    sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy, not the\n"
        "                                 * sparse smgr_sample() member address */\n"
        "    uint8_t n = smgr_snapshot(snap, 2u);\n"
        "\n"
        "    (void)app_tx_telemetry(seq, at_ms, snap, n);",
        "    (void)app_tx_telemetry(seq, at_ms, smgr_sample(0), smgr_count());"),
    "r2_rev2_status_chg": (AM,
        "        sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy */\n"
        "        uint8_t n = smgr_snapshot(snap, 2u);\n"
        "\n"
        "        (void)app_tx_sensor_status(at_ms, snap, n);",
        "        (void)app_tx_sensor_status(at_ms, smgr_sample(0), smgr_count());"),
    "r2_rev3_boot": (AM,
        "        sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy */\n"
        "        uint8_t n = smgr_snapshot(snap, 2u);\n"
        "\n"
        "        (void)app_tx_sensor_status(now, snap, n);",
        "        (void)app_tx_sensor_status(now, smgr_sample(0), smgr_count());"),
    "r2_rev4_cmd": (os.path.join("app", "commands", "command_handler.c"), CH_OLD, CH_NEW),
}
for name, (rel, old, new) in revs.items():
    d, ht = m.variant(name)
    m.edit(os.path.join(d, rel), old, new)
    m.build_and_run(name, ht)

# documented residual: pointer variable, then used as an array base (APP_Init site)
d, ht = m.variant("r2_adv_ptr")
m.edit(os.path.join(d, AM),
       "        sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy */\n"
       "        uint8_t n = smgr_snapshot(snap, 2u);\n"
       "\n"
       "        (void)app_tx_sensor_status(now, snap, n);",
       "        const sensor_sample_t *base = smgr_sample(0);\n"
       "        (void)app_tx_sensor_status(now, base, smgr_count());")
m.build_and_run("r2_adv_ptr", ht)
print("DONE")
