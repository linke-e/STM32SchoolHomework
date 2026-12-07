# -*- coding: utf-8 -*-
"""CR-T03-5 反证实验（§5.2③）：
步骤 1：临时注释修复行（回退到原缺陷态）→ 重建 → 新判据必须 FAIL；
步骤 2：恢复修复行 → 重建 → 新判据必须 PASS。
全程留档输出。"""
import pathlib
import subprocess
import sys

REPO = pathlib.Path(
    r"E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\desktop\qt-app")
MV = REPO / "src/infrastructure/protocol/MessageValidator.cpp"
FIX = "                tsVal = tsPtr->toInt(); // CR-T03-5 修复：合法整数写回（原缺陷"
MARK = "            else\n                tsVal = tsPtr->toInt(); // CR-T03-5 修复"
out_log = []

def run_ctest():
    env_path = r"D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin"
    env = dict(PATH=env_path + r";" + __import__("os").environ["PATH"],
               SIO_REPO_ROOT=str(REPO.parent.parent))
    r = subprocess.run(
        [r"D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe",
         "-R", "tst_protocol_validation|tst_repository",
         "--output-on-failure", "--test-dir",
         r"D:\BuildRequire\Qt\_src\qtapp-build"],
        capture_output=True, env=env, timeout=300)
    return r.returncode, (r.stdout + r.stderr).decode("utf-8", "replace")

def rebuild():
    bat = (
        'call "D:\\Visual Studio 2026\\VS\\VC\\Auxiliary\\Build\\vcvars64.bat" && '
        'D:\\BuildRequire\\Qt\\Tools\\CMake_64\\bin\\cmake.exe --build '
        'D:\\BuildRequire\\Qt\\_src\\qtapp-build --parallel 8')
    r = subprocess.run(bat, shell=True, capture_output=True, timeout=600)
    out = (r.stdout + r.stderr).decode("gbk", "replace")
    fails = [l for l in out.splitlines() if " error C" in l]
    return r.returncode, fails

# ---- 步骤 1：回退（注释掉修复行 → 恢复原缺陷语义：非命令分支不写回 tsVal）----
t = MV.read_text(encoding="utf-8")
assert MARK in t, "fix line not found"
counter = t.replace(MARK, "            else\n                ; // [反证实验] 原缺陷态：合法整数不写回 tsVal（恒 0）")
assert counter != t
MV.write_text(counter, encoding="utf-8")
rc, errs = rebuild()
print(f"[counterexample] rebuild rc={rc} errors={len(errs)}")
rc2, ctest_out = run_ctest()
print(f"[counterexample] ctest rc={rc2}")
for ln in ctest_out.splitlines():
    if "Failed" in ln or "Passed" in ln or "tests passed" in ln:
        print("   ", ln.strip())
out_log.append(f"counterexample rc={rc2}\n{ctest_out[-2000:]}")

# ---- 步骤 2：恢复修复行 ----
MV.write_text(t, encoding="utf-8")
rc3, errs3 = rebuild()
print(f"[restore] rebuild rc={rc3} errors={len(errs3)}")
rc4, ctest_out2 = run_ctest()
print(f"[restore] ctest rc={rc4}")
for ln in ctest_out2.splitlines():
    if "Failed" in ln or "Passed" in ln or "tests passed" in ln:
        print("   ", ln.strip())
out_log.append(f"restore rc={rc4}\n{ctest_out2[-2000:]}")

open(r"D:\BuildRequire\Qt\_src\cr5_counterexample.txt", "w",
     encoding="utf-8").write("\n\n=====\n\n".join(out_log))

ok = rc2 != 0 and rc4 == 0
print("[RESULT]", "PASS——反证成立（回退 FAIL / 恢复 PASS）" if ok else "FAIL——反证不成立，检查判据")
sys.exit(0 if ok else 1)
