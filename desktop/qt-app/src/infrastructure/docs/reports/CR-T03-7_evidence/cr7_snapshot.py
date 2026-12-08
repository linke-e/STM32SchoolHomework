# -*- coding: utf-8 -*-
import sqlite3, datetime, shutil, os, pathlib
SIDE = r'C:/Users/lt/data/telemetry.db'
EV = pathlib.Path(r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app/src/infrastructure/docs/reports/CR-T03-7_evidence')
# 快照（唯一幸存的现场库）：先 checkpoint 副本，再原样备份
snap = EV / 'cwd_home_telemetry_snapshot.db'
shutil.copyfile(SIDE, snap)
c = sqlite3.connect(str(snap))
print('snapshot rows:', c.execute('select count(*),min(sequence),max(sequence) from telemetry_messages').fetchone())
for s, t in c.execute('select sequence,received_at_utc_ms from telemetry_messages order by received_at_utc_ms desc limit 5'):
    print(' tail seq', s, datetime.datetime.utcfromtimestamp(t/1000).strftime('%Y-%m-%dT%H:%M:%SZ'))
print('values', c.execute('select count(*) from telemetry_values').fetchone())
print('devices', c.execute('select device_id,last_seen_utc_ms from devices').fetchall())
print('window_by_hour:')
for h, n in c.execute("select strftime('%Y-%m-%d %H', received_at_utc_ms/1000, 'unixepoch') as hh, count(*) from telemetry_messages group by hh"):
    print('  ', h, n)
c.close()
print('snapshot saved:', snap, os.path.getsize(snap))
