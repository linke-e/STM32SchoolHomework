# -*- coding: utf-8 -*-
import importlib.util, os, subprocess, time
from pathlib import Path
EV = Path(r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app/src/infrastructure/docs/reports/CR-T03-7_evidence')
spec = importlib.util.spec_from_file_location('cr7', str(EV / 'cr7_scenarios.py'))
m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
port, db, logf, ini = 19112, EV / 'ui_read.db', EV / 'ui_read.log', EV / 'ui_read.ini'
for f in (db, logf):
    if f.exists(): f.unlink()
ini.write_text('\n'.join(['[broker]','host=127.0.0.1',f'port={port}','clientIdPrefix=cr7ui','keepAliveSec=15','',
                          '[database]','path=' + db.as_posix(),'',
                          '[logging]','level=info','file=' + logf.as_posix(),'']), encoding='utf-8')
b = m.Broker(port, interval=2.0); b.start_listener(); b.start()
env = dict(os.environ); env['PATH'] = m.QT_BIN + ';' + env['PATH']; env['SIO_SMOKE_MS'] = '60000'
app = subprocess.Popen([str(m.EXE), '--config', str(ini)], cwd=str(m.EXE_DIR), env=env,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(20)
r = subprocess.run(['powershell','-NoProfile','-ExecutionPolicy','Bypass','-File', str(EV/'read_status.ps1')],
                   capture_output=True, text=True, encoding='utf-8', errors='replace')
print('STATUS_TEXT:', ' || '.join([x.strip() for x in r.stdout.splitlines() if x.strip()]))
print('ERR:', r.stderr.strip()[:200])
app.kill(); app.wait(timeout=30); b.stop.set(); b.stop_listener()
print('rows', m.rows(str(db)))
