# -*- coding: utf-8 -*-
"""CR-T03-7：可见窗口短跑（45 s），截取状态栏计数作为「界面上显示」的证据。"""
import importlib.util, os, subprocess, sys, time
from pathlib import Path
EV = Path(r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app/src/infrastructure/docs/reports/CR-T03-7_evidence')
spec = importlib.util.spec_from_file_location('cr7', str(EV / 'cr7_scenarios.py'))
m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
port, db, logf, ini = 19109, EV / 'visible_shot.db', EV / 'visible_shot.log', EV / 'visible_shot.ini'
if logf.exists(): logf.unlink()
if db.exists(): db.unlink()
ini.write_text('\n'.join(['[broker]','host=127.0.0.1',f'port={port}','clientIdPrefix=cr7shot','keepAliveSec=15','',
                          '[database]','path=' + db.as_posix(),'',
                          '[logging]','level=info','file=' + logf.as_posix(),'']), encoding='utf-8')
b = m.Broker(port, interval=3.0); b.start_listener(); b.start()
env = dict(os.environ); env['PATH'] = m.QT_BIN + ';' + env['PATH']; env['SIO_SMOKE_MS'] = '45000'
app = subprocess.Popen([str(m.EXE), '--config', str(ini)], cwd=str(m.EXE_DIR), env=env,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(25)
print('screenshot:', m.shot(str(EV / 'visible_counters.png')))
print('rows:', m.rows(str(db)))
rc = app.wait(timeout=120)
b.stop.set(); b.stop_listener()
logs = [l for l in logf.read_text(encoding='utf-8', errors='replace').splitlines() if '接收统计' in l or '数据库文件' in l]
print('rc', rc, 'delivered', b.delivered, 'rows', m.rows(str(db)))
print('\n'.join(logs[-4:]))
