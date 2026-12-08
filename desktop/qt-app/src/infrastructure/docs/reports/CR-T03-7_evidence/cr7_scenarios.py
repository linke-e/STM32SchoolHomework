# -*- coding: utf-8 -*-
"""CR-T03-7 §4.2 复现场景执行器（本地假 broker，无 EMQX 依赖）。

每个场景运行 ≥10 分钟，记录：入库行数增长、日志计数行、停滞告警、broker 侧
投递数、数据库落点（验证 cwd 漂移是否还产生第二份库）。结果如实写入
CR-T03-7_evidence/Sx_*.txt / .json（无论是否复现）。

用法： python cr7_scenarios.py S1 [S2 S3 S4 S5]
"""
import json, os, socket, sqlite3, subprocess, sys, threading, time, uuid
from pathlib import Path

EVID = Path(r'E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\desktop\qt-app\src\infrastructure\docs\reports\CR-T03-7_evidence')
EXE = Path(r'D:\BuildRequire\Qt\_src\qtapp-build\qt_app.exe')
EXE_DIR = EXE.parent
QT_BIN = r'D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin'
MINUTES = int(os.environ.get('CR7_MINUTES', '10'))
# 10 分钟档默认 offscreen（无窗口）：避免与真实桌面交互/被误关；连接、订阅、
# 校验、入库、计数、日志全部照常执行。CR7_OFFSCREEN=0 时 headful。
OFFSCREEN = os.environ.get('CR7_OFFSCREEN', '1') != '0'
# 运行期 DB/日志/INI 放本地盘：E: 为同步/虚拟盘（RemoteStore），长跑时 IO 会挂起
# （本次复现第一次尝试即遇到：日志与入库同时停住、进程存活）；本地盘规避该干扰。
RUNDIR = Path(os.environ.get('CR7_RUNDIR', r'C:/Users/lt/AppData/Local/Temp/cr7_run'))
RUNDIR.mkdir(parents=True, exist_ok=True)


def varint(n):
    out = bytearray()
    while True:
        b = n % 128
        n //= 128
        if n > 0:
            b |= 0x80
        out.append(b)
        if n == 0:
            return bytes(out)


class Broker(threading.Thread):
    """MQTT 3.1.1 最小 broker：CONNACK/SUBACK/PINGRESP + 周期 PUBLISH(QoS1)。"""
    def __init__(self, port, interval=5.0, silent=False):
        super().__init__(daemon=True)
        self.port = port
        self.interval = interval
        self.silent = silent
        self.srv = None
        self.clients = {}
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.connects = 0
        self.subscribes = 0
        self.pingreqs = 0
        self.delivered = 0
        self.seq = 10000
        self.pid = 1
        self.frames_log = []

    def start_listener(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(('127.0.0.1', self.port))
        s.listen(8)
        s.setblocking(False)
        with self.lock:
            self.srv = s
        self.frames_log.append(f'{time.strftime("%H:%M:%S")} broker listen on {self.port}')

    def stop_listener(self):
        with self.lock:
            if self.srv:
                try:
                    self.srv.close()
                except OSError:
                    pass
                self.srv = None
            for c in list(self.clients):
                try:
                    c.close()
                except OSError:
                    pass
            self.clients.clear()
        self.frames_log.append(f'{time.strftime("%H:%M:%S")} broker stopped (clients dropped)')

    def payload(self):
        self.seq += 1
        now = int(time.time() * 1000)
        obj = {
            'schema_version': '1.0',
            'message_id': 'cr7-' + uuid.uuid4().hex[:16],
            'device_id': 'stm32_001',
            'timestamp_utc_ms': now,
            'gateway_uptime_ms': self.seq * 5000,
            'type': 'telemetry',
            'data': {
                'sequence': self.seq,
                'mcu_uptime_ms': self.seq * 4000,
                'sensors': [{
                    'sensor_id': 'sensor_001', 'sensor_type': 'DHT22',
                    'status': 'ok',
                    'values': {'temperature_c': 22.5, 'humidity_rh': 45.0},
                }],
            },
        }
        return json.dumps(obj, ensure_ascii=False, separators=(',', ':')).encode()

    def publish(self):
        topic = b'iot/v1/devices/stm32_001/telemetry'
        body = bytes([len(topic) >> 8, len(topic) & 0xFF]) + topic
        self.pid = (self.pid % 65535) + 1
        body += bytes([self.pid >> 8, self.pid & 0xFF]) + self.payload()
        frame = bytes([0x32]) + varint(len(body)) + body
        ok = 0
        for c in list(self.clients):
            try:
                c.sendall(frame)
                ok += 1
            except OSError:
                pass
        self.delivered += ok

    def run(self):
        last_pub = time.time()
        while not self.stop.is_set():
            with self.lock:
                srv = self.srv
                clients = list(self.clients)
            rlist = ([srv] if srv else []) + clients
            if rlist:
                try:
                    import select
                    ready, _, _ = select.select(rlist, [], [], 0.2)
                except OSError:
                    ready = []
            else:
                ready = []
                time.sleep(0.2)
            for s in ready:
                if s is srv:
                    try:
                        conn, _ = srv.accept()
                        conn.setblocking(False)
                        with self.lock:
                            self.clients[conn] = b''
                    except OSError:
                        pass
                    continue
                try:
                    data = s.recv(4096)
                except OSError:
                    data = b''
                if not data:
                    with self.lock:
                        self.clients.pop(s, None)
                    try:
                        s.close()
                    except OSError:
                        pass
                    continue
                self.on_bytes(s, data)
            if not self.silent and time.time() - last_pub >= self.interval:
                last_pub = time.time()
                self.publish()

    def on_bytes(self, sock, data):
        with self.lock:
            buf = self.clients.get(sock, b'') + data
        while True:
            if len(buf) < 2:
                break
            mult, rem, i = 1, 0, 1
            while True:
                b = buf[i]
                rem += (b & 0x7F) * mult
                mult *= 128
                i += 1
                if not (b & 0x80) or i > 4:
                    break
            total = i + rem
            if len(buf) < total:
                break
            frame, buf = buf[:total], buf[total:]
            typ = frame[0] & 0xF0
            if typ == 0x10:
                self.connects += 1
                sock.sendall(b'\x20\x02\x00\x00')
            elif typ == 0x80:
                self.subscribes += 1
                pid = frame[i:i + 2]
                n = max(1, rem // 3)
                sock.sendall(b'\x90' + varint(2 + n) + pid + b'\x01' * n)
            elif typ == 0xC0:
                self.pingreqs += 1
                sock.sendall(b'\xd0\x00')
            elif typ == 0xE0:
                pass
        with self.lock:
            self.clients[sock] = buf


def rows(db_path):
    try:
        con = sqlite3.connect(f'file:{db_path}?mode=ro', uri=True, timeout=2)
        r = con.execute('select count(*) from telemetry_messages').fetchone()[0]
        con.close()
        return r
    except Exception:
        return -1


def shot(path):
    try:
        ps = ('Add-Type -AssemblyName System.Windows.Forms,System.Drawing; '
              '$b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds; '
              '$bmp=New-Object System.Drawing.Bitmap $b.Width,$b.Height; '
              '$g=[System.Drawing.Graphics]::FromImage($bmp); '
              '$g.CopyFromScreen($b.Location,[System.Drawing.Point]::Empty,$b.Size); '
              f'$bmp.Save("{path}")')
        subprocess.run(['powershell', '-NoProfile', '-Command', ps], timeout=60)
        return os.path.exists(path)
    except Exception as e:
        return f'screenshot failed: {e}'


SCEN = {
    # 双击等价：cwd = exe 目录；不写 [database]（用默认相对路径），验证锚定
    'S1': dict(cwd=str(EXE_DIR), broker='normal', db=None, mins=MINUTES, shot_at=90),
    # 命令行从用户主目录启动：cwd 漂移档（事故形态），验证不再产生第二份库
    'S2': dict(cwd=r'C:\Users\lt', broker='normal', db=None, mins=MINUTES),
    # 启动时 broker 不可达，第 3 分钟起可用
    'S3': dict(cwd=str(EXE_DIR), broker='late', db='RUNDIR/S3.db', mins=MINUTES),
    # 运行中 broker 断开（第 4 分钟）并恢复（第 7 分钟）
    'S4': dict(cwd=str(EXE_DIR), broker='flap', db='RUNDIR/S4.db', mins=MINUTES),
    # 接受订阅但从不投递（复现「在线、零入库」表观，验证计数与告警可见）
    'S5': dict(cwd=str(EXE_DIR), broker='silent', db='RUNDIR/S5.db', mins=MINUTES),
}


def run(tag):
    cfg = SCEN[tag]
    port = 19100 + int(tag[1:])
    out = EVID / f'{tag}_result.txt'
    logf = RUNDIR / f'{tag}_app.log'
    db = (cfg['db'].replace('EVID', str(EVID)).replace('RUNDIR', str(RUNDIR))
          if cfg['db'] else str(EXE_DIR / 'data' / 'telemetry.db'))
    if logf.exists():
        logf.unlink()
    ini = RUNDIR / f'{tag}_qt-app.ini'
    lines = ['[broker]', 'host=127.0.0.1', f'port={port}', 'clientIdPrefix=cr7',
             'keepAliveSec=15', '',
             '[reconnect]', 'initialMs=500', 'multiplier=2', 'maxMs=2000', '']
    if cfg['db']:
        lines += ['[database]', 'path=' + db.replace('\\', '/'), '']
    lines += ['[command]', 'timeoutMs=5000', '',
              '[logging]', 'level=info', f'file={logf.as_posix()}', '']
    ini.write_text('\n'.join(lines), encoding='utf-8')

    broker = Broker(port, interval=5.0, silent=(cfg['broker'] == 'silent'))
    if cfg['broker'] in ('normal', 'flap', 'silent'):
        broker.start_listener()
    broker.start()

    env = dict(os.environ)
    env['PATH'] = QT_BIN + ';' + env['PATH']
    env['SIO_SMOKE_MS'] = str(cfg['mins'] * 60 * 1000)
    rows0 = rows(db) if os.path.exists(db) else 0
    t0 = time.time()
    args = [str(EXE)] + (['-platform', 'offscreen'] if OFFSCREEN else []) + ['--config', str(ini)]
    app = subprocess.Popen(args, cwd=cfg['cwd'], env=env,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    samples, done, shot_done = [], False, False
    while True:
        el = time.time() - t0
        if cfg['broker'] == 'late' and not broker.srv and el >= 180:
            broker.start_listener()
        if cfg['broker'] == 'flap':
            if 240 <= el < 245 and broker.srv:
                broker.stop_listener()
            if el >= 420 and not broker.srv:
                broker.start_listener()
        if 'shot_at' in cfg and not shot_done and el >= cfg['shot_at']:
            shot_done = shot(str(EVID / f'{tag}_screenshot.png'))
        if app.poll() is not None and not done:
            done = True
            samples.append(dict(t=round(el, 1), rows=rows(db), delivered=broker.delivered,
                                connects=broker.connects, subscribes=broker.subscribes,
                                pingreqs=broker.pingreqs, exiting=True))
            break
        if int(el) % 60 == 0:
            samples.append(dict(t=round(el, 1), rows=rows(db), delivered=broker.delivered,
                                connects=broker.connects, subscribes=broker.subscribes,
                                pingreqs=broker.pingreqs))
            time.sleep(1)
        else:
            time.sleep(0.5)
    rc = app.wait()
    rows1 = rows(db)
    broker.stop.set()
    broker.stop_listener()
    logs = logf.read_text(encoding='utf-8', errors='replace').splitlines() if logf.exists() else []
    key = [l for l in logs if ('接收统计' in l or '入库停滞' in l or '未收到任何消息' in l
                               or '数据库文件' in l or '已连接' in l or '落库失败' in l)]
    res = dict(tag=tag, mode=cfg['broker'], cwd=cfg['cwd'], minutes=cfg['mins'], port=port,
               offscreen=OFFSCREEN,
               db=db, rows_before=rows0, rows_after=rows1, app_rc=rc,
               connects=broker.connects, subscribes=broker.subscribes,
               pingreqs=broker.pingreqs, delivered=broker.delivered,
               samples=samples, key_log=key[-40:], note=broker.frames_log,
               second_db_mtime=os.path.getmtime(r'C:\Users\lt\data\telemetry.db')
               if os.path.exists(r'C:\Users\lt\data\telemetry.db') else 0)
    (EVID / f'{tag}_result.json').write_text(json.dumps(res, ensure_ascii=False, indent=1), encoding='utf-8')
    out.write_text('\n'.join([
        f'== {tag} ({cfg["broker"]}) {time.strftime("%Y-%m-%d %H:%M:%S")} ==',
        f'cwd={cfg["cwd"]}  minutes={cfg["mins"]}  port={port}',
        f'db={db}',
        f'rows {rows0} -> {rows1}  rc={rc}',
        f'broker connects={broker.connects} subscribes={broker.subscribes} pingreqs={broker.pingreqs} delivered={broker.delivered}',
        f'samples(s): ' + ' | '.join(f"{s['t']}s rows={s['rows']} sent={s['delivered']}" for s in samples),
        '--- key log ---'] + key + ['--- end ---']), encoding='utf-8')
    print(f'[{tag}] rows {rows0}->{rows1} delivered={broker.delivered} rc={rc}')
    return 0


if __name__ == '__main__':
    for t in sys.argv[1:]:
        run(t)
