# Agent 00: CR-T03-6 independent verification.
# 1) incremental build (recipe B)  2) full ctest in a clean env
# 3) live run into an ISOLATED db, check unit bytes of the new rows
import os, re, sqlite3, subprocess, sys, time

sys.stdout.reconfigure(encoding="utf-8", errors="replace")
BUILD = r"D:\BuildRequire\Qt\_src\qtapp-build"
CMAKE = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\cmake.exe"
CTEST = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe"
QTBIN = r"D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin"
REPO_ROOT = "E:\\Cache\\RemoteStore\\\u57fa\u4e8eSTM32\u7684\u7269\u8054\u7f51\u6570\u636e\u91c7\u96c6\u4e0a\u4f4d\u673a\u7cfb\u7edf"
WORK = r"C:\Windows\TEMP\a00r6"
CWD = os.path.join(WORK, "live_t036")
os.makedirs(CWD, exist_ok=True)
OUT = open(os.path.join(WORK, "t036_result.txt"), "w", encoding="utf-8")


def say(s):
    OUT.write(s + "\n")
    OUT.flush()


env = dict(os.environ)
env["SIO_REPO_ROOT"] = REPO_ROOT
env["PATH"] = QTBIN + ";" + env["PATH"]
r = subprocess.run([CMAKE, "--build", BUILD, "--parallel", "8"], capture_output=True,
                   text=True, encoding="utf-8", errors="replace", env=env, timeout=1800)
out = (r.stdout or "") + (r.stderr or "")
say("BUILD rc=%d warnings=%d" % (r.returncode, len(re.findall(r"warning C\d+", out))))
say("BUILD tail: " + " | ".join(out.strip().splitlines()[-2:]))
exe = os.path.join(BUILD, "qt_app.exe")
say("EXE mtime=%s size=%d" % (time.strftime("%m-%d %H:%M:%S", time.localtime(os.path.getmtime(exe))),
                              os.path.getsize(exe)))
open(os.path.join(WORK, "t036_build.log"), "w", encoding="utf-8").write(out)

env2 = dict(os.environ)
env2["SIO_REPO_ROOT"] = REPO_ROOT
env2["PATH"] = ";".join(p for p in env2["PATH"].split(";") if "6.11.2" not in p and "Qt" not in p)
r = subprocess.run([CTEST, "--output-on-failure", "--test-dir", BUILD], capture_output=True,
                   text=True, encoding="utf-8", errors="replace", env=env2, timeout=1800)
say("CTEST rc=%d" % r.returncode)
for l in (r.stdout or "").splitlines():
    if "Test " in l or "tests passed" in l or "tests failed" in l:
        say("  " + l.strip())
open(os.path.join(WORK, "t036_ctest.txt"), "w", encoding="utf-8").write((r.stdout or "") + (r.stderr or ""))

db_path = os.path.join(CWD, "data", "telemetry.db")
for suffix in ("", "-wal", "-shm"):
    if os.path.exists(db_path + suffix):
        os.remove(db_path + suffix)
env3 = dict(os.environ)
env3["PATH"] = QTBIN + ";" + env3["PATH"]
env3["SIO_SMOKE_MS"] = "60000"
log = open(os.path.join(CWD, "qt_live.log"), "w", encoding="utf-8", errors="replace")
t0 = time.time()
p = subprocess.Popen([exe, "--config", os.path.join(r"C:\Windows\TEMP\a00r5", "ini_live_creds.ini")],
                     cwd=CWD, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env3)
rc = p.wait(timeout=200)
log.close()
txt = open(os.path.join(CWD, "qt_live.log"), encoding="utf-8", errors="replace").read()
say("LIVE rc=%d after %.1fs xthread_warns=%d" % (
    rc, time.time() - t0, len(re.findall(r"another thread", txt))))

con = sqlite3.connect("file:%s?mode=ro" % db_path.replace("\\", "/"), uri=True)
cur = con.cursor()
cur.execute("SELECT metric_key, unit, hex(unit), COUNT(*) FROM telemetry_values GROUP BY metric_key, unit")
for row in cur.fetchall():
    say("ISOLATED DB metric=%s unit=%r hex=%s rows=%d" % (row[0], row[1], row[2], row[3]))
cur.execute("SELECT COUNT(*), MIN(sequence), MAX(sequence) FROM telemetry_messages")
say("ISOLATED DB messages=%s" % (cur.fetchone(),))
cur.execute("SELECT COUNT(*) FROM command_history")
say("ISOLATED DB commands=%s" % (cur.fetchone(),))
con.close()
print(open(os.path.join(WORK, "t036_result.txt"), encoding="utf-8").read())
