# -*- coding: utf-8 -*-
"""CR-T03-8 §4.4 真实 Broker 验证：真实 EMQX(127.0.0.1:1883，用户名/口令取自部署 INI)
+ TCP 代理（可控断开）×3；网关正在真实发布，测量「断开 → 重新收到并入库」用时（≤30 s）。
"""
import json, os, socket, sqlite3, subprocess, sys, threading, time
from pathlib import Path

EV = Path(r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app/src/infrastructure/docs/reports/CR-T03-8_evidence')
DEPLOY_INI = Path(r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app/build/qt-app.ini')
EXE = Path(r'D:/BuildRequire/Qt/_src/qtapp-build/qt_app.exe')
RUN = Path(r'D:/BuildRequire/qtapp-cr8')
RUN.mkdir(parents=True, exist_ok=True)
DB, LOG, INI = RUN / 'real.db', RUN / 'real_app.log', RUN / 'qt-app.ini'
PROXY_PORT, UPSTREAM = 19088, ('127.0.0.1', 1883)


def read_creds():
    # 凭据不落仓库：优先环境变量（CR8_USER/CR8_PASS），其次部署 INI（若存在）
    user = os.environ.get('CR8_USER', '')
    pwd = os.environ.get('CR8_PASS', '')
    if user and pwd:
        return user, pwd
    if DEPLOY_INI.exists():
        for line in DEPLOY_INI.read_text(encoding='utf-8', errors='replace').splitlines():
            if line.startswith('username='):
                user = line.split('=', 1)[1].strip()
            if line.startswith('password='):
                pwd = line.split('=', 1)[1].strip()
    return user, pwd


class Proxy(threading.Thread):
    def __init__(self):
        super().__init__(daemon=True)
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(('127.0.0.1', PROXY_PORT))
        self.srv.listen(8)
        self.srv.settimeout(0.3)
        self.pairs = []
        self.lock = threading.Lock()
        self.stop = False
        self.cuts = 0

    def pump(self, a, b):
        try:
            while True:
                d = a.recv(4096)
                if not d:
                    break
                b.sendall(d)
        except OSError:
            pass
        finally:
            for s in (a, b):
                try:
                    s.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                try:
                    s.close()
                except OSError:
                    pass

    def run(self):
        while not self.stop:
            try:
                c, _ = self.srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            try:
                u = socket.create_connection(UPSTREAM, timeout=2)
            except OSError:
                c.close()
                continue
            # 关键：create_connection 的 2 s 超时会留在 socket 上，空闲 recv 会超时
            # 并被我方的异常分支当成断链（实测每 ~2 s 断一次）→ 恢复阻塞模式。
            u.settimeout(None)
            c.settimeout(None)
            with self.lock:
                self.pairs.append((c, u))
            threading.Thread(target=self.pump, args=(c, u), daemon=True).start()
            threading.Thread(target=self.pump, args=(u, c), daemon=True).start()

    def cut_all(self):
        with self.lock:
            pairs, self.pairs = self.pairs, []
        for a, b in pairs:
            for s in (a, b):
                try:
                    s.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                try:
                    s.close()
                except OSError:
                    pass
        self.cuts += 1
        return len(pairs)


def rows():
    try:
        c = sqlite3.connect(f'file:{DB}?mode=ro', uri=True, timeout=2)
        n = c.execute('select count(*) from telemetry_messages').fetchone()[0]
        c.close()
        return n
    except Exception:
        return -1


def main():
    user, pwd = read_creds()
    if not user or not pwd:
        print('FAIL: 缺少 Broker 凭据（设置 CR8_USER/CR8_PASS）')
        return 2
    for f in (DB, LOG):
        if f.exists():
            f.unlink()
    INI.write_text('\n'.join([
        '[broker]', 'host=127.0.0.1', f'port={PROXY_PORT}', f'username={user}', f'password={pwd}',
        'clientIdPrefix=crt8real', 'keepAliveSec=15', '',
        '[reconnect]', 'initialMs=500', 'multiplier=2', 'maxMs=2000', '',
        '[database]', 'path=' + DB.as_posix(), '',
        '[command]', 'timeoutMs=5000', '',
        '[logging]', 'level=info', 'file=' + LOG.as_posix(), '']), encoding='utf-8')

    proxy = Proxy()
    proxy.start()
    env = dict(os.environ)
    env['PATH'] = r'D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin;' + env['PATH']
    app = subprocess.Popen([str(EXE), '-platform', 'offscreen', '--config', str(INI)],
                           cwd=str(EXE.parent), env=env,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(12)
    base = rows()
    print('baseline rows:', base)
    results = []
    for i in range(3):
        before = rows()
        time.sleep(1)
        t0 = time.time()
        ncut = proxy.cut_all()
        recovered = None
        while time.time() - t0 < 60:
            time.sleep(0.5)
            if rows() > before:
                recovered = round(time.time() - t0, 1)
                break
        results.append(dict(round=i + 1, rows_before=before, cut_sockets=ncut,
                            recovery_s=recovered))
        print(f'round {i+1}: cut {ncut}, rows {before} -> {rows()}, recovery={recovered}s')
        time.sleep(4)
    app.terminate()
    try:
        app.wait(timeout=15)
    except Exception:
        app.kill()
    proxy.stop = True

    log = LOG.read_text(encoding='utf-8', errors='replace').splitlines() if LOG.exists() else []
    key = [l for l in log if ('订阅已完成' in l or '订阅未确认' in l or 'Broker 已连接' in l
                              or 'Broker 连接断开' in l or '接收统计' in l)]
    ev = EV / 'cr8_real_broker.txt'
    ev.write_text('\n'.join([
        '== CR-T03-8 §4.4 真实 EMQX（127.0.0.1:1883）经 TCP 代理断开 ×3 ==',
        f'time: {time.strftime("%Y-%m-%d %H:%M:%S")}',
        'publisher: 真实网关（gateway_stm32_001，约 5 s/帧）',
        f'app db={DB}',
        f'baseline rows={base}',
        json.dumps(results, ensure_ascii=False),
        f'final rows={rows()}',
        '--- 连接/订阅/统计日志 ---'] + key[-60:]), encoding='utf-8')
    print('final rows:', rows())
    ok = base > 0 and all(r['recovery_s'] is not None and r['recovery_s'] <= 30 for r in results)
    print('[RESULT]', 'PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
