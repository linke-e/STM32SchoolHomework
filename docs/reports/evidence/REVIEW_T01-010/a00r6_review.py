# Agent 00 independent review of RPT-T01-009 (CR-T01-54-A).
# Builds/runs the STM32 host suites in scratch directories; never writes
# into the repository.
import hashlib
import os
import re
import shutil
import subprocess
import sys

sys.stdout.reconfigure(encoding="utf-8", errors="replace")

REPO = r"E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\firmware\stm32"
WORK = r"C:\Windows\TEMP\a00r6"
PREV = r"C:\Windows\TEMP\a00r5"          # previous 00 build (2026-12-07 17:24)

MSVC = r"D:\Visual Studio 2026\VS\VC\Tools\MSVC\14.52.36725"
KIT = r"D:\Windows Kits\10"

SRCS = [
    "harness.c", "stub_target.c",
    r"..\app\app_tx.c",
    r"..\app\app_stack_guard.c",
    r"..\app\commands\command_handler.c",
    r"..\app\protocol\crc16.c", r"..\app\protocol\frame_decoder.c",
    r"..\app\protocol\frame_encoder.c", r"..\app\protocol\json_lite.c",
    r"..\app\protocol\messages.c", r"..\app\protocol\payload_writer.c",
    r"..\app\sensors\entry_integrity.c",
    r"..\app\sensors\sensor.c",
    r"..\app\bsp\uart_link.c", r"..\app\bsp\uart_txq.c",
    r"..\app\protocol\utf8_check.c",
]


def msvc_env():
    env = dict(os.environ)
    env["PATH"] = os.path.join(MSVC, r"bin\HostX64\x64") + ";" + env["PATH"]
    inc = os.path.join(KIT, r"include\10.0.28000.0")
    env["INCLUDE"] = ";".join([os.path.join(MSVC, "include")] +
                              [os.path.join(inc, p) for p in
                               ("ucrt", "um", "shared", "winrt")])
    lib = os.path.join(KIT, r"lib\10.0.28000.0")
    env["LIB"] = ";".join([os.path.join(MSVC, r"lib\x64"),
                           os.path.join(lib, r"ucrt\x64"),
                           os.path.join(lib, r"um\x64")])
    return env


def copy_tree(dst):
    """app/ sources + host_tests sources (no build products)."""
    for sub in ("app", "host_tests"):
        src = os.path.join(REPO, sub)
        for root, _, files in os.walk(src):
            rel = os.path.relpath(root, REPO)
            out = os.path.join(dst, rel)
            os.makedirs(out, exist_ok=True)
            for fn in files:
                if fn.endswith((".c", ".h", ".py")):
                    shutil.copy2(os.path.join(root, fn), os.path.join(out, fn))


def build_and_run(name, ht_dir, variants=()):
    out = os.path.join(WORK, name)
    os.makedirs(out, exist_ok=True)
    cmd = ([os.path.join(MSVC, r"bin\HostX64\x64", "cl.exe"), "/nologo", "/I" + os.path.join(ht_dir, "host_shims"),
            "/utf-8", "/W4", "/Zi", r"/Fo" + out + "\\",
            r"/Fe" + os.path.join(out, "harness.exe")] + SRCS)
    r = subprocess.run(cmd, cwd=ht_dir, env=msvc_env(), capture_output=True,
                       text=True, encoding="utf-8", errors="replace")
    open(os.path.join(out, "build_log.txt"), "w", encoding="utf-8").write(
        (r.stdout or "") + "\n---STDERR---\n" + (r.stderr or ""))
    print(f"[{name}] BUILD rc={r.returncode}")
    if r.returncode != 0:
        return None
    res = {}
    for key, script in (("cmd", "run_cmd_tests.py"), ("vec", "run_vectors.py")):
        r = subprocess.run([sys.executable, "-I", "-B", os.path.join(ht_dir, script),
                            "--exe", os.path.join(out, "harness.exe"),
                            "--out", os.path.join(out, key + "_report.md")],
                           cwd=ht_dir, capture_output=True, text=True,
                           encoding="utf-8", errors="replace", timeout=300)
        txt = (r.stdout or "") + "\n---STDERR---\n" + (r.stderr or "")
        open(os.path.join(out, key + "_stdout.txt"), "w", encoding="utf-8").write(txt)
        fails = [ln for ln in txt.splitlines() if "FAIL" in ln and "FAIL-as-designed" not in ln]
        tot = [ln for ln in txt.splitlines() if re.search(r"total\s*=", ln)]
        res[key] = (r.returncode, tot[-1:] , fails)
        print(f"[{name}] {key} rc={r.returncode} {tot[-1:]}")
        for ln in fails:
            print(f"[{name}]   {ln.strip()[:200]}")
    return out, res


def edit(path, old, new, count=1):
    s = open(path, encoding="utf-8").read()
    if s.count(old) < count:
        raise SystemExit(f"pattern not found in {path}: {old[:60]!r}")
    s = s.replace(old, new, count)
    open(path, "w", encoding="utf-8", newline="").write(s)


def variant(name):
    d = os.path.join(WORK, "v_" + name)
    if os.path.isdir(d):
        shutil.rmtree(d)
    copy_tree(d)
    return d, os.path.join(d, "host_tests")


# ---- 0. layout probe: is the host stub really non-contiguous? ----------
def layout_probe():
    d = os.path.join(WORK, "layout")
    os.makedirs(d, exist_ok=True)
    c = r'''
#include <stdio.h>
#include <stddef.h>
#include "app/sensors/sensor.h"
typedef struct {
    const sensor_driver_t *drv;
    sensor_sample_t       last;
    uint8_t               pending;
    uint8_t               ever_done;
} host_smgr_entry_t;
static host_smgr_entry_t g[2];
int main(void) {
    printf("sizeof(sensor_sample_t)=%u\n", (unsigned)sizeof(sensor_sample_t));
    printf("sizeof(host_smgr_entry_t)=%u\n", (unsigned)sizeof(host_smgr_entry_t));
    printf("offsetof(last)=%u\n", (unsigned)offsetof(host_smgr_entry_t, last));
    printf("base=&g[0].last=%p\n", (void *)&g[0].last);
    printf("buggy sensors[1]=%p\n", (void *)(&g[0].last + 1));
    printf("&g[0].pending=%p &g[0].ever_done=%p &g[1].drv=%p\n",
           (void *)&g[0].pending, (void *)&g[0].ever_done, (void *)&g[1].drv);
    printf("correct sensors[1]=%p\n", (void *)&g[1].last);
    return 0;
}
'''
    cf = os.path.join(d, "probe.c")
    open(cf, "w", encoding="utf-8").write(c)
    os.makedirs(os.path.join(d, r"app\sensors"), exist_ok=True)
    for fn in os.listdir(os.path.join(REPO, r"app\sensors")):
        if fn.endswith(".h"):
            shutil.copy2(os.path.join(REPO, r"app\sensors", fn), os.path.join(d, r"app\sensors", fn))
    r = subprocess.run([os.path.join(MSVC, r"bin\HostX64\x64", "cl.exe"), "/nologo",
                        "/utf-8", "/W4", r"/Fo" + d + "\\", r"/Fe" + os.path.join(d, "probe.exe"),
                        "probe.c"], cwd=d, env=msvc_env(), capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    print("[layout] build rc=", r.returncode)
    if r.returncode != 0:
        print((r.stdout or "")[-1500:], (r.stderr or "")[-1500:])
    if r.returncode == 0:
        p = subprocess.run([os.path.join(d, "probe.exe")], capture_output=True, text=True)
        print(p.stdout.strip())


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else "all"

    if what in ("all", "clean"):
        layout_probe()
        r = build_and_run("clean", os.path.join(REPO, "host_tests"))
        if r:
            # product objects identical to the previous 00 build (17:24)?
            for obj in ("command_handler.obj", "app_tx.obj", "messages.obj",
                        "entry_integrity.obj", "json_lite.obj", "payload_writer.obj",
                        "frame_encoder.obj", "uart_txq.obj", "uart_link.obj"):
                a = os.path.join(r[0], obj)
                b = os.path.join(PREV, obj)
                if os.path.exists(a) and os.path.exists(b):
                    ha = hashlib.sha256(open(a, "rb").read()).hexdigest()[:16]
                    hb = hashlib.sha256(open(b, "rb").read()).hexdigest()[:16]
                    print(f"  obj-vs-prev-00 {obj:24s} {'SAME' if ha == hb else 'DIFF'}")

    if what in ("all", "rev_cmd"):
        # replicate Agent 01's counter-proof: STATUS call site back to smgr_sample(0)
        d, ht = variant("rev_cmd")
        edit(os.path.join(d, r"app\commands\command_handler.c"),
             "            sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy, not\n"
             "                                         * the sparse smgr_sample() base */\n"
             "            uint8_t n = smgr_snapshot(snap, 2u);\n"
             "\n"
             "            (void)app_tx_sensor_status(bsp_dbg_now(), snap, n);",
             "            uint8_t n = smgr_count();\n"
             "\n"
             "            (void)app_tx_sensor_status(bsp_dbg_now(), smgr_sample(0), n);")
        build_and_run("rev_cmd", ht)

    if what in ("all", "rev_appmain"):
        # the three app_main.c call sites are NOT compiled into the host build:
        # revert the telemetry call site there and see whether anything turns red
        d, ht = variant("rev_appmain")
        edit(os.path.join(d, r"app\app_main.c"),
             "    sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy, not the\n"
             "                                 * sparse smgr_sample() member address */\n"
             "    uint8_t n = smgr_snapshot(snap, 2u);\n"
             "\n"
             "    (void)app_tx_telemetry(seq, at_ms, snap, n);",
             "    (void)app_tx_telemetry(seq, at_ms, smgr_sample(0), smgr_count());")
        build_and_run("rev_appmain", ht)

    if what in ("all", "rev_status_chg"):
        d, ht = variant("rev_status_chg")
        edit(os.path.join(d, r"app\app_main.c"),
             "        sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy */\n"
             "        uint8_t n = smgr_snapshot(snap, 2u);\n"
             "\n"
             "        (void)app_tx_sensor_status(at_ms, snap, n);",
             "        (void)app_tx_sensor_status(at_ms, smgr_sample(0), smgr_count());")
        build_and_run("rev_status_chg", ht)

    if what in ("all", "rev_boot"):
        d, ht = variant("rev_boot")
        edit(os.path.join(d, r"app\app_main.c"),
             "        sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy */\n"
             "        uint8_t n = smgr_snapshot(snap, 2u);\n"
             "\n"
             "        (void)app_tx_sensor_status(now, snap, n);",
             "        (void)app_tx_sensor_status(now, smgr_sample(0), smgr_count());")
        build_and_run("rev_boot", ht)

    if what in ("all", "contig_rev_cmd"):
        # is the non-contiguous stub what gives the new test its power?
        # old contiguous stub + reverted STATUS call site
        d, ht = variant("contig_rev_cmd")
        edit(os.path.join(d, r"app\commands\command_handler.c"),
             "            sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy, not\n"
             "                                         * the sparse smgr_sample() base */\n"
             "            uint8_t n = smgr_snapshot(snap, 2u);\n"
             "\n"
             "            (void)app_tx_sensor_status(bsp_dbg_now(), snap, n);",
             "            uint8_t n = smgr_count();\n"
             "\n"
             "            (void)app_tx_sensor_status(bsp_dbg_now(), smgr_sample(0), n);")
        edit(os.path.join(d, r"host_tests\stub_target.c"),
             "typedef struct {\n"
             "    const sensor_driver_t *drv;\n"
             "    sensor_sample_t       last;\n"
             "    uint8_t               pending;\n"
             "    uint8_t               ever_done;\n"
             "} host_smgr_entry_t;",
             "typedef struct {\n"
             "    sensor_sample_t       last;\n"
             "} host_smgr_entry_t;")
        build_and_run("contig_rev_cmd", ht)

    if what in ("all", "lint", "lint_clean"):
        # prototype of the missing guard for the app_main.c call sites: a
        # source check that only permits the single-element use of smgr_sample()
        d, ht = variant("lint" if what == "lint" else "lint_clean")
        if what == "lint":
            edit(os.path.join(d, r"app\app_main.c"),
             "    sensor_sample_t snap[2];    /* CR-T01-54: contiguous copy, not the\n"
             "                                 * sparse smgr_sample() member address */\n"
             "    uint8_t n = smgr_snapshot(snap, 2u);\n"
             "\n"
             "    (void)app_tx_telemetry(seq, at_ms, snap, n);",
             "    (void)app_tx_telemetry(seq, at_ms, smgr_sample(0), smgr_count());")
        edit(os.path.join(d, r"host_tests\run_cmd_tests.py"),
             "def main():\n",
             '''def lint_smgr_call_sites():
    """CR-T01-54-A: smgr_sample() returns a SPARSE member address; only
    smgr_snapshot() may feed the egress builders. Outside sensor_manager.c
    the single-element form is the only permitted use."""
    app = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app")
    bad = []
    for root, _, files in os.walk(app):
        for fn in files:
            if not fn.endswith((".c", ".h")) or fn in ("sensor_manager.c", "sensor_manager.h"):
                continue
            path = os.path.join(root, fn)
            with open(path, encoding="utf-8", errors="replace") as f:
                line_text = f.read()
            # block comments are removed from the whole file first, so a
            # comment line that does not open with "/*" is still dropped
            line_text = re.sub(r"/\*.*?\*/", "", line_text, flags=re.S)
            for no, line in enumerate(line_text.splitlines(), 1):
                if True:
                    code = line.split("//")[0]
                    if ("smgr_sample(" in code
                            and "const sensor_sample_t *s = smgr_sample(" not in code):
                        bad.append("%s:%d" % (fn, no))
    return bad


def main():
''')
        edit(os.path.join(d, r"host_tests\run_cmd_tests.py"),
             "    # 16. CR-T01-52 stack guard semantics (fill/scan watermark)",
             '''    check("lint_smgr_call_sites", not lint_smgr_call_sites(),
          ",".join(lint_smgr_call_sites()))
    # 16. CR-T01-52 stack guard semantics (fill/scan watermark)''')
        build_and_run("lint", ht)

    print("DONE")
