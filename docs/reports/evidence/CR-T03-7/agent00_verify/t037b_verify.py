# Agent 00: verify the env-only start path, then sync the deployed exe.
# 1) build + ctest   2) start with a NON-EXISTENT --config path + the four env vars
# 3) sync deployed exe and start it once from an unrelated working directory
import configparser, os, re, shutil, subprocess, sys, time
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
REPO = os.path.join("E:\\Cache\\RemoteStore", [n for n in os.listdir("E:\\Cache\\RemoteStore") if n.startswith("\u57fa\u4e8e")][0])
BUILD = r"D:\BuildRequire\Qt\_src\qtapp-build"
CMAKE = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\cmake.exe"
CTEST = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe"
QTBIN = r"D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin"
WORK = r"C:\Windows\TEMP\a00r6\t037b"
os.makedirs(WORK, exist_ok=True)
LOGF = os.path.join(os.environ["LOCALAPPDATA"], "stm32-iot", "qt-app", "logs", "qt-app.log")
def say(s):
    print(s)
def logsize():
    return os.path.getsize(LOGF) if os.path.exists(LOGF) else 0
def new_log_lines(before):
    if not os.path.exists(LOGF):
        return []
    txt = open(LOGF, encoding="utf-8", errors="replace").read()
    return (txt[before:] if len(txt) >= before else txt).splitlines()

env = dict(os.environ); env["SIO_REPO_ROOT"] = REPO; env["PATH"] = QTBIN + ";" + env["PATH"]
r = subprocess.run([CMAKE, "--build", BUILD, "--parallel", "8"], capture_output=True, text=True,
                   encoding="utf-8", errors="replace", env=env, timeout=2400)
out = (r.stdout or "") + (r.stderr or "")
say("BUILD rc=%d warnings=%d tail=%s" % (r.returncode, len(re.findall(r"warning C\d+", out)), " | ".join(out.strip().splitlines()[-2:])[:160]))
exe = os.path.join(BUILD, "qt_app.exe")
say("BUILD exe mtime=%s size=%d" % (time.strftime("%m-%d %H:%M:%S", time.localtime(os.path.getmtime(exe))), os.path.getsize(exe)))
env2 = dict(os.environ); env2["SIO_REPO_ROOT"] = REPO
env2["PATH"] = ";".join(p for p in env2["PATH"].split(";") if "6.11.2" not in p and "Qt" not in p)
r = subprocess.run([CTEST, "--output-on-failure", "--test-dir", BUILD], capture_output=True, text=True,
                   encoding="utf-8", errors="replace", env=env2, timeout=2400)
say("CTEST rc=%d" % r.returncode)
for l in (r.stdout or "").splitlines():
    if "Passed" in l or "Failed" in l or "tests passed" in l:
        say("  " + l.strip())
open(os.path.join(WORK, "ctest.txt"), "w", encoding="utf-8").write((r.stdout or "") + (r.stderr or ""))

tl = subprocess.run(["tasklist"], capture_output=True, text=True, errors="replace").stdout
if "qt_app.exe" in tl:
    say("qt_app.exe is running - live checks skipped")
    sys.exit(0)

# ---- env-only start: no ini at all (non-existent --config path) ----
ini = configparser.ConfigParser(); ini.read(r"C:\Windows\TEMP\a00r5\ini_live_creds.ini", encoding="utf-8")
b = ini["broker"]
cwd = os.path.join(WORK, "env_only_cwd"); os.makedirs(cwd, exist_ok=True)
e3 = dict(os.environ); e3["PATH"] = QTBIN + ";" + e3["PATH"]; e3["SIO_SMOKE_MS"] = "7000"
e3["SIO_BROKER_HOST"] = "127.0.0.1"; e3["SIO_BROKER_PORT"] = b["port"]
e3["SIO_BROKER_USERNAME"] = b["username"]; e3["SIO_BROKER_PASSWORD"] = b["password"]
before = logsize()
p = subprocess.run([exe, "--config", os.path.join(cwd, "does_not_exist.ini")], cwd=cwd, stdin=subprocess.DEVNULL,
                   capture_output=True, env=e3, timeout=120)
say("ENV-ONLY start: rc=%d" % p.returncode)
for l in new_log_lines(before):
    if any(k in l for k in ("\u914d\u7f6e\u6587\u4ef6", "\u6570\u636e\u5e93\u6587\u4ef6", "connect", "Broker", "\u8fde\u63a5")):
        say("  log: " + l[:220])

# ---- sync deployed ----
dep_dir = os.path.join(REPO, "desktop", "qt-app", "build")
dst = os.path.join(dep_dir, "qt_app.exe")
shutil.copy2(exe, dst)
say("DEPLOY synced (same size=%s) mtime=%s" % (os.path.getsize(exe) == os.path.getsize(dst),
    time.strftime("%m-%d %H:%M:%S", time.localtime(os.path.getmtime(dst)))))
cwd2 = os.path.join(WORK, "deployed_cwd"); os.makedirs(cwd2, exist_ok=True)
e4 = dict(os.environ); e4["PATH"] = QTBIN + ";" + e4["PATH"]; e4["SIO_SMOKE_MS"] = "7000"
before = logsize()
p = subprocess.run([dst], cwd=cwd2, stdin=subprocess.DEVNULL, capture_output=True, env=e4, timeout=120)
say("DEPLOYED start from unrelated cwd: rc=%d" % p.returncode)
for l in new_log_lines(before):
    if any(k in l for k in ("\u914d\u7f6e\u6587\u4ef6", "\u6570\u636e\u5e93\u6587\u4ef6")):
        say("  log: " + l[:220])
