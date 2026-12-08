# -*- coding: utf-8 -*-
"""00 复核更正（环境变量提示一致性）的反证：把「四变量齐全可无 INI 启动」
回退为原行为（缺 INI 即失败）→ 新判据必须 FAIL；恢复 → PASS。"""
import os, pathlib, subprocess, sys
REPO = pathlib.Path(r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app')
SRC = REPO / 'src/infrastructure/config/AppConfig.cpp'
OUT = REPO / 'src/infrastructure/docs/reports/CR-T03-7_evidence/cr7b_env_counterexample.txt'
BUILD = r'D:\BuildRequire\Qt\_src\qtapp-build'
CTEST = r'D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe'
MSVC = r'D:\Visual Studio 2026\VS\VC\Tools\MSVC\14.52.36725'
KIT = r'D:\Windows Kits\10'

def env():
    e = dict(os.environ)
    e['INCLUDE'] = ';'.join([MSVC + r'\include', KIT + r'\include\10.0.28000.0\ucrt', KIT + r'\include\10.0.28000.0\um', KIT + r'\include\10.0.28000.0\shared', KIT + r'\include\10.0.28000.0\winrt', KIT + r'\include\10.0.28000.0\cppwinrt'])
    e['LIB'] = ';'.join([MSVC + r'\lib\x64', KIT + r'\lib\10.0.28000.0\ucrt\x64', KIT + r'\lib\10.0.28000.0\um\x64'])
    e['PATH'] = ';'.join([MSVC + r'\bin\HostX64\x64', KIT + r'\bin\10.0.28000.0\x64', KIT + r'\bin\10.0.28000.0\ucrt\x64', r'D:\BuildRequire\Qt\Tools\CMake_64\bin', r'D:\BuildRequire\Qt\Tools\Ninja', r'D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin']) + ';' + e['PATH']
    e['SIO_REPO_ROOT'] = str(REPO.parent.parent)
    return e

def build():
    r = subprocess.run([r'D:\BuildRequire\Qt\Tools\CMake_64\bin\cmake.exe', '--build', BUILD, '--parallel', '8'], capture_output=True, env=env(), timeout=1200)
    out = (r.stdout + r.stderr).decode('gbk', 'replace')
    return r.returncode, [l for l in out.splitlines() if ' error C' in l or ' error LNK' in l], [l for l in out.splitlines() if 'warning C' in l]

def ctest():
    r = subprocess.run([CTEST, '-R', 'tst_appconfig', '--output-on-failure', '--test-dir', BUILD], capture_output=True, env=env(), timeout=300)
    return r.returncode, (r.stdout + r.stderr).decode('utf-8', 'replace')

orig = SRC.read_text(encoding='utf-8')
FIX = '&& !envComplete'
assert FIX in orig
log = []
# 反证：忽略四变量齐全判定（等价于旧行为：缺 INI 一律失败）
SRC.write_text(orig.replace(FIX, '&& true'), encoding='utf-8')
rc, bad, warns = build()
log.append(f'[counterexample] build rc={rc} errors={len(bad)} warnings={len(warns)}')
rc2, out = ctest()
log.append(f'[counterexample] ctest rc={rc2}\n' + out[-3500:])
# 恢复
SRC.write_text(orig, encoding='utf-8')
rc, bad, warns = build()
log.append(f'[restore] build rc={rc} errors={len(bad)} warnings={len(warns)}')
rc4, out4 = ctest()
log.append(f'[restore] ctest rc={rc4}\n' + out4[-1500:])
OUT.write_text('\n\n'.join(log), encoding='utf-8')
ok = rc2 != 0 and rc4 == 0
print('[RESULT]', 'PASS——反证成立（回退 FAIL / 恢复 PASS）' if ok else f'FAIL rc2={rc2} rc4={rc4}')
sys.exit(0 if ok else 1)
