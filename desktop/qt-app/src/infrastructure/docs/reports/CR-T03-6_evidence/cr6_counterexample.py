# -*- coding: utf-8 -*-
"""CR-T03-6 反证实验（CR §5.2）：步骤 1 把修复行改回 QLatin1String（原缺陷态）
→ 重建 → 新判据必须 FAIL；步骤 2 恢复 UTF-8 修复 → 重建 → 新判据必须 PASS。
全程留档（含源文件 sha256，证明恢复后字节一致）。"""
import hashlib
import os
import pathlib
import subprocess
import sys

REPO = pathlib.Path(r"E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\desktop\qt-app")
MV = REPO / "src/infrastructure/protocol/Mappers.cpp"
OUT = REPO / "src/infrastructure/docs/reports/CR-T03-6_evidence/cr6_counterexample.txt"
BUILD = r"D:\BuildRequire\Qt\_src\qtapp-build"
CTEST = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe"
FIXED = "            mv2.unit = QString::fromUtf8(spec->unit);"
BROKEN = "            mv2.unit = QLatin1String(spec->unit); // [反证实验] 原缺陷态"

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def rebuild():
    bat = ('call "D:\\Visual Studio 2026\\VS\\VC\\Auxiliary\\Build\\vcvars64.bat" && '
           'D:\\BuildRequire\\Qt\\Tools\\CMake_64\\bin\\cmake.exe --build ' + BUILD + ' --parallel 8')
    r = subprocess.run(bat, shell=True, capture_output=True, timeout=900)
    out = (r.stdout + r.stderr).decode("gbk", "replace")
    return r.returncode, [l for l in out.splitlines() if " error C" in l]

def run_ctest():
    env = dict(PATH=r"D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin;" + os.environ["PATH"],
               SIO_REPO_ROOT=str(REPO.parent.parent))
    r = subprocess.run([CTEST, "-R", "tst_protocol_validation|tst_repository",
                        "--output-on-failure", "--test-dir", BUILD],
                       capture_output=True, env=env, timeout=300)
    return r.returncode, (r.stdout + r.stderr).decode("utf-8", "replace")

orig = MV.read_text(encoding="utf-8")
h0 = sha(MV)
assert FIXED in orig, "fix line not found"
log = [f"Mappers.cpp sha256(before) = {h0}"]

# ---- 步骤 1：回退到原缺陷态（Latin-1 误解码）----
MV.write_text(orig.replace(FIXED, BROKEN), encoding="utf-8")
rc, errs = rebuild()
rc2, out = run_ctest()
log.append(f"[counterexample] rebuild rc={rc} compile_errors={len(errs)}  ctest rc={rc2}")
log.append(out)

# ---- 步骤 2：恢复修复 ----
MV.write_text(orig, encoding="utf-8")
rc3, errs3 = rebuild()
rc4, out2 = run_ctest()
log.append(f"[restore] rebuild rc={rc3} compile_errors={len(errs3)}  ctest rc={rc4}")
log.append(out2)
h1 = sha(MV)
log.append(f"Mappers.cpp sha256(after restore) = {h1}")
log.append("RESTORE_IDENTICAL = " + str(h0 == h1))

OUT.write_text("\n\n".join(log), encoding="utf-8")
ok = rc2 != 0 and rc4 == 0 and h0 == h1
print("[RESULT]", "PASS——反证成立（回退 FAIL / 恢复 PASS / 源文件字节一致）" if ok else "FAIL")
sys.exit(0 if ok else 1)
