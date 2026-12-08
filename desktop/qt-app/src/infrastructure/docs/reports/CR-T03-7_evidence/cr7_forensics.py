# -*- coding: utf-8 -*-
import sqlite3, datetime, os
BASE = r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app/build/data/telemetry.db'
SIDE = r'C:/Users/lt/data/telemetry.db'
def q(p, label):
    print(label, p, 'exists=', os.path.exists(p))
    if not os.path.exists(p):
        return
    c = sqlite3.connect(p)
    n, mn, mx = c.execute('select count(*),min(sequence),max(sequence) from telemetry_messages').fetchone()
    print('  count', n, 'seq', mn, '..', mx)
    for s, t in c.execute('select sequence,received_at_utc_ms from telemetry_messages order by received_at_utc_ms desc limit 3'):
        print('  tail seq', s, datetime.datetime.utcfromtimestamp(t/1000).strftime('%Y-%m-%dT%H:%M:%SZ'))
    for s, t in c.execute('select sequence,received_at_utc_ms from telemetry_messages order by received_at_utc_ms asc limit 3'):
        print('  head seq', s, datetime.datetime.utcfromtimestamp(t/1000).strftime('%Y-%m-%dT%H:%M:%SZ'))
    c.close()
q(BASE, 'deployed/build DB')
q(SIDE, 'second DB (cwd=C:/Users/lt)')
