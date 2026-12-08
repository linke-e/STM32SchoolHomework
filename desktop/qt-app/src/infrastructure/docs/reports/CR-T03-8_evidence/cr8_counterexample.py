# -*- coding: utf-8 -*-
"""CR-T03-8 反证：把「重连后在 CONNACK 清表之后、建新订阅之前同步回收旧订阅」
回退成旧顺序（先建新订阅，再 deleteLater 旧订阅）→ tst_resubscribe 必须 FAIL
（UNSUBSCRIBE>0，新订阅被旧订阅析构取消）。恢复 → PASS。"""
import os, pathlib, subprocess, sys
REPO = pathlib.Path(r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app')
SRC = REPO / 'src/infrastructure/mqtt/MqttWorker.cpp'
OUT = REPO / 'src/infrastructure/docs/reports/CR-T03-8_evidence/cr8_counterexample.txt'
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
    return r.returncode, [l for l in out.splitlines() if ' error C' in l or ' error LNK' in l]

def run():
    r = subprocess.run([CTEST, '-R', 'tst_resubscribe', '--output-on-failure', '--test-dir', BUILD], capture_output=True, env=env(), timeout=300)
    return r.returncode, (r.stdout + r.stderr).decode('utf-8', 'replace')

orig = SRC.read_text(encoding='utf-8')
FIX_RETIRE = ('    for (QMqttSubscription* old : m_subscriptions)\n'
              '        delete old;\n'
              '    m_subscriptions.clear();\n')
OLD_FLOW = ('    for (QMqttSubscription* old : m_subscriptions)\n'
            '        old->deleteLater();\n'
            '    m_subscriptions.clear();\n')
ASSERT = '    Q_ASSERT(m_subscriptions.isEmpty());\n'
assert FIX_RETIRE in orig and ASSERT in orig, 'anchors not found'
broken = orig.replace(FIX_RETIRE, '', 1).replace(ASSERT, OLD_FLOW, 1)
SRC.write_text(broken, encoding='utf-8')
rc, bad = build()
rc2, out = run()
log = [f'[counterexample] build rc={rc} errors={len(bad)}', f'[counterexample] ctest rc={rc2}', out[-3500:]]
SRC.write_text(orig, encoding='utf-8')
rc3, bad3 = build()
rc4, out4 = run()
log += [f'[restore] build rc={rc3} errors={len(bad3)}', f'[restore] ctest rc={rc4}', out4[-2000:]]
OUT.write_text('\n\n'.join(log), encoding='utf-8')
ok = rc2 != 0 and rc4 == 0
print('[RESULT]', 'PASS——反证成立（旧顺序 FAIL / 新顺序 PASS）' if ok else f'FAIL rc2={rc2} rc4={rc4}')
sys.exit(0 if ok else 1)
