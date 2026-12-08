# -*- coding: utf-8 -*-
"""CR-T03-7 反证实验（两条新判据都必须是"可失败的"）：
A) AppConfig 相对路径锚定：回退修复 → tst_appconfig 必 FAIL；恢复 → PASS。
B) broker_smoke 判据⑥（收到→入库）：让假 broker 不投递（模拟「在线但零入库」）
   → 判据⑥必 FAIL；恢复投递 → PASS。
全程留档；每步重建（0 错 0 告警）。"""
import os, pathlib, re, subprocess, sys

REPO = pathlib.Path(r'E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\desktop\qt-app')
APP = REPO / 'src/infrastructure/config/AppConfig.cpp'
SMOKE = REPO / 'tests/tst_broker_smoke.cpp'
OUT = REPO / 'src/infrastructure/docs/reports/CR-T03-7_evidence/cr7_counterexample.txt'
BUILD = r'D:\BuildRequire\Qt\_src\qtapp-build'
CTEST = r'D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe'
MSVC = r'D:\Visual Studio 2026\VS\VC\Tools\MSVC\14.52.36725'
KIT = r'D:\Windows Kits\10'

def env():
    e = dict(os.environ)
    e['INCLUDE'] = ';'.join([MSVC + r'\include', KIT + r'\include\10.0.28000.0\ucrt',
                             KIT + r'\include\10.0.28000.0\um', KIT + r'\include\10.0.28000.0\shared',
                             KIT + r'\include\10.0.28000.0\winrt', KIT + r'\include\10.0.28000.0\cppwinrt'])
    e['LIB'] = ';'.join([MSVC + r'\lib\x64', KIT + r'\lib\10.0.28000.0\ucrt\x64',
                         KIT + r'\lib\10.0.28000.0\um\x64'])
    e['PATH'] = ';'.join([MSVC + r'\bin\HostX64\x64', KIT + r'\bin\10.0.28000.0\x64',
                          KIT + r'\bin\10.0.28000.0\ucrt\x64',
                          r'D:\BuildRequire\Qt\Tools\CMake_64\bin',
                          r'D:\BuildRequire\Qt\Tools\Ninja',
                          r'D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin']) + ';' + e['PATH']
    e['SIO_REPO_ROOT'] = str(REPO.parent.parent)
    return e

def build():
    r = subprocess.run([r'D:\BuildRequire\Qt\Tools\CMake_64\bin\cmake.exe', '--build', BUILD, '--parallel', '8'],
                       capture_output=True, env=env(), timeout=1200)
    out = (r.stdout + r.stderr).decode('gbk', 'replace')
    bad = [l for l in out.splitlines() if ' error C' in l or ' error LNK' in l or 'FAILED' in l]
    warns = [l for l in out.splitlines() if 'warning C' in l or 'warning LNK' in l]
    return r.returncode, bad, warns

def ctest(pattern):
    r = subprocess.run([CTEST, '-R', pattern, '--output-on-failure', '--test-dir', BUILD],
                       capture_output=True, env=env(), timeout=600)
    return r.returncode, (r.stdout + r.stderr).decode('utf-8', 'replace')

log = []

# ---------------- A：AppConfig 相对路径锚定 ----------------
src = APP.read_text(encoding='utf-8')
FIX = ('    if (QDir::isRelativePath(cfg.databasePath))\n'
       '        cfg.databasePath = QDir::cleanPath(\n'
       '            QDir(QCoreApplication::applicationDirPath()).filePath(cfg.databasePath));')
BROKEN = ('    if (false && QDir::isRelativePath(cfg.databasePath)) // [反证实验]\n'
          '        cfg.databasePath = QDir::cleanPath(\n'
          '            QDir(QCoreApplication::applicationDirPath()).filePath(cfg.databasePath));')
assert FIX in src, 'fix block not found'
APP.write_text(src.replace(FIX, BROKEN), encoding='utf-8')
rc, bad, warns = build()
log.append(f'[A/counterexample] build rc={rc} errors={len(bad)} warnings={len(warns)}')
rc2, out = ctest('tst_appconfig')
log.append(f'[A/counterexample] ctest rc={rc2}\n' + out)
APP.write_text(src, encoding='utf-8')
rc, bad, warns = build()
log.append(f'[A/restore] build rc={rc} errors={len(bad)} warnings={len(warns)}')
rc4, out = ctest('tst_appconfig')
log.append(f'[A/restore] ctest rc={rc4}\n' + out)

# ---------------- B：broker_smoke 判据⑥ ----------------
s2 = SMOKE.read_text(encoding='utf-8')
GATE = 'if (subscribes.load() >= 4 && !published.exchange(true)) {'
GATE_BROKEN = 'if (false && subscribes.load() >= 4 && !published.exchange(true)) { // [反证实验]'
assert GATE in s2, 'publish gate not found'
SMOKE.write_text(s2.replace(GATE, GATE_BROKEN), encoding='utf-8')
rc, bad, warns = build()
log.append(f'[B/counterexample] build rc={rc} errors={len(bad)} warnings={len(warns)}')
rc5, out5 = ctest('broker_smoke')
log.append(f'[B/counterexample] ctest rc={rc5}\n' + out5[-4000:])
SMOKE.write_text(s2, encoding='utf-8')
rc, bad, warns = build()
log.append(f'[B/restore] build rc={rc} errors={len(bad)} warnings={len(warns)}')
rc6, out6 = ctest('broker_smoke')
log.append(f'[B/restore] ctest rc={rc6}\n' + out6[-4000:])

OUT.write_text('\n\n'.join(log), encoding='utf-8')
ok = rc2 != 0 and rc4 == 0 and rc5 != 0 and rc6 == 0
print('[RESULT]', 'PASS——两条判据反证成立（回退 FAIL / 恢复 PASS）' if ok else f'FAIL rc2={rc2} rc4={rc4} rc5={rc5} rc6={rc6}')
sys.exit(0 if ok else 1)
