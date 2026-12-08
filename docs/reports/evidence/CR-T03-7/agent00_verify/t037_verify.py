# Agent 00: CR-T03-7 independent verification.
# 1) incremental build + full ctest in a clean env
# 2) read-only check of the stray database that the incident wrote to
# 3) sync the deployed exe, start it from an unrelated working directory and
#    confirm (via the app's own log) where it put its database
import os, re, shutil, sqlite3, subprocess, sys, time
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
REPO = os.path.join("E:\\Cache\\RemoteStore", [n for n in os.listdir("E:\\Cache\\RemoteStore") if n.startswith("\u57fa\u4e8e")][0])
BUILD = r"D:\BuildRequire\Qt\_src\qtapp-build"
CMAKE = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\cmake.exe"
CTEST = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe"
QTBIN = r"D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin"
WORK = r"C:\Windows\TEMP\a00r6\t037"
os.makedirs(WORK, exist_ok=True)
OUT = open(os.path.join(WORK, "result.txt"), "w", encoding="utf-8")
def say(s):
    OUT.write(s + "\n"); OUT.flush(); print(s)

mode = sys.argv[1] if len(sys.argv) > 1 else "all"

if mode in ("all", "build"):
    env = dict(os.environ); env["SIO_REPO_ROOT"] = REPO; env["PATH"] = QTBIN + ";" + env["PATH"]
    r = subprocess.run([CMAKE, "--build", BUILD, "--parallel", "8"], capture_output=True, text=True,
                       encoding="utf-8", errors="replace", env=env, timeout=2400)
    out = (r.stdout or "") + (r.stderr or "")
    say("BUILD rc=%d warnings=%d tail=%s" % (r.returncode, len(re.findall(r"warning C\d+", out)), " | ".join(out.strip().splitlines()[-2:])[:200]))
    exe = os.path.join(BUILD, "qt_app.exe")
    say("BUILD exe mtime=%s size=%d" % (time.strftime("%m-%d %H:%M:%S", time.localtime(os.path.getmtime(exe))), os.path.getsize(exe)))
    env2 = dict(os.environ); env2["SIO_REPO_ROOT"] = REPO
    env2["PATH"] = ";".join(p for p in env2["PATH"].split(";") if "6.11.2" not in p and "Qt" not in p)
    r = subprocess.run([CTEST, "--output-on-failure", "--test-dir", BUILD], capture_output=True, text=True,
                       encoding="utf-8", errors="replace", env=env2, timeout=2400)
    say("CTEST rc=%d" % r.returncode)
    for l in (r.stdout or "").splitlines():
        if re.match(r"\s*\d+/\d+ Test", l) or "tests passed" in l or "tests failed" in l:
            say("  " + l.strip())
    open(os.path.join(WORK, "ctest.txt"), "w", encoding="utf-8").write((r.stdout or "") + (r.stderr or ""))

if mode in ("all", "stray"):
    p = r"C:\Users\lt\data\telemetry.db"
    if os.path.exists(p):
        con = sqlite3.connect("file:" + p.replace("\\", "/") + "?mode=ro", uri=True)
        cur = con.cursor()
        cur.execute("SELECT COUNT(*), MIN(sequence), MAX(sequence) FROM telemetry_messages")
        n, lo, hi = cur.fetchone()
        cur.execute("SELECT COUNT(*), MIN(received_at_utc_ms), MAX(received_at_utc_ms) FROM telemetry_messages")
        m, t0, t1 = cur.fetchone()
        gaps = 0
        cur.execute("SELECT sequence FROM telemetry_messages ORDER BY sequence")
        seqs = [x[0] for x in cur.fetchall()]
        gaps = sum(1 for a, b in zip(seqs, seqs[1:]) if b - a != 1)
        say("STRAY DB messages=%d seq %s..%s discontinuities=%d values=%s first=%s last=%s" % (
            n, lo, hi, gaps, cur.execute("SELECT COUNT(*) FROM telemetry_values").fetchone()[0],
            time.strftime("%m-%d %H:%M:%S", time.localtime(t0 / 1000)), time.strftime("%m-%d %H:%M:%S", time.localtime(t1 / 1000))))
        con.close()
    else:
        say("STRAY DB not present")

if mode in ("all", "deploy"):
    src = os.path.join(BUILD, "qt_app.exe")
    dep_dir = os.path.join(REPO, "desktop", "qt-app", "build")
    dst = os.path.join(dep_dir, "qt_app.exe")
    tl = subprocess.run(["tasklist"], capture_output=True, text=True, errors="replace").stdout
    if "qt_app.exe" in tl:
        say("DEPLOY skipped: qt_app.exe is running")
    else:
        shutil.copy2(dst, os.path.join(WORK, "qt_app_pre_t037.exe"))
        shutil.copy2(src, dst)
        say("DEPLOY synced: same size=%s" % (os.path.getsize(src) == os.path.getsize(dst)))
        cwd = os.path.join(WORK, "unrelated_cwd")
        os.makedirs(cwd, exist_ok=True)
        logf = os.path.join(os.environ["LOCALAPPDATA"], "stm32-iot", "qt-app", "logs", "qt-app.log")
        before = os.path.getsize(logf) if os.path.exists(logf) else 0
        env3 = dict(os.environ); env3["PATH"] = QTBIN + ";" + env3["PATH"]; env3["SIO_SMOKE_MS"] = "9000"
        db = os.path.join(dep_dir, "data", "telemetry.db")
        db_before = os.path.getmtime(db) if os.path.exists(db) else None
        t0 = time.time()
        p = subprocess.run([dst], cwd=cwd, stdin=subprocess.DEVNULL, capture_output=True, env=env3, timeout=120)
        say("DEPLOYED run from unrelated cwd: rc=%d in %.1fs" % (p.returncode, time.time() - t0))
        say("  database created inside the working directory: %s" % os.path.exists(os.path.join(cwd, "data", "telemetry.db")))
        if os.path.exists(logf):
            txt = open(logf, encoding="utf-8", errors="replace").read()
            tail = txt[before:] if len(txt) >= before else txt
            keys = [l for l in tail.splitlines() if any(k in l for k in ("\u914d\u7f6e\u6587\u4ef6", "\u6570\u636e\u5e93\u6587\u4ef6", "\u63a5\u6536\u7edf\u8ba1"))]
            for l in keys[-4:]:
                say("  log: " + l[:230])
        say("  deployed dir now has its own data/telemetry.db: %s" % os.path.exists(db))
OUT.close()
