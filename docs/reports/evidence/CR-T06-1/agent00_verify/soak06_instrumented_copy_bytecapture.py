#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""soak_crt027_06verify.py — Agent 06 独立复验浸泡窗（CR-T02-7 B1/B2 + CR-T02-8）
判据：
  B1  遥测 5s 节拍连续入云 ≥10min（≥110 帧，无 >15s 间隙，sequence 无跳号）
  B2  会话零重连（EMQX connected_at 前后对照，API 二次查询）
  T8  心跳抖动 = 0 对 lost/recovered（修复前 72 对/12min；验收线：≤1 对/10min）
用法: python soak_crt027_06verify.py <seconds> <outfile>
"""
import json
import struct
import sys
import time
import urllib.request
import base64
import uuid

sys.path.insert(0, r"E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/deploy/emqx/scripts")
from mqtt_smoke_test import MiniMqtt, load_env, MqttError


# --- Agent 00 instrumentation (temp copy only) ---
_trace = open(r"C:\Windows\TEMP\a00r5\soak06_instr3_trace.txt", "w", encoding="utf-8", buffering=1)
_ring = []
def _ring_bytes():
    return b"".join(_ring)[-1600:]
def _dump(tag):
    b = _ring_bytes()
    _trace.write("%.3f %s recv_total=%d" % (time.time(), tag, sum(len(x) for x in _ring)) + chr(10))
    for i in range(0, len(b), 32):
        chunk = b[i:i + 32]
        _trace.write("  %04x  %-96s |%s|" % (i, chunk.hex(" "), "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)) + chr(10))
class _RecSock:
    def __init__(self, s):
        self._s = s
    def recv(self, n):
        c = self._s.recv(n)
        if c:
            _ring.append(c)
            if sum(len(x) for x in _ring) > 4000:
                del _ring[:len(_ring) // 2]
        return c
    def settimeout(self, t):
        return self._s.settimeout(t)
    def sendall(self, b):
        _trace.write("%.3f SEND %s" % (time.time(), bytes(b).hex(" ")) + chr(10))
        return self._s.sendall(b)
    def close(self):
        return self._s.close()
_BaseMqtt = MiniMqtt
class _LoggedMqtt(_BaseMqtt):
    def connect(self):
        rc = _BaseMqtt.connect(self)
        self.sock = _RecSock(self.sock)
        return rc
    def _recv_exact(self, n, deadline):
        try:
            return _BaseMqtt._recv_exact(self, n, deadline)
        except MqttError as e:
            s = str(e)
            if not s.startswith("recv timeout (0/"):
                _trace.write("%.3f DISCARD-PARTIAL %s" % (time.time(), s) + chr(10))
                _dump("after-discard")
            raise
    def _recv_packet(self, deadline):
        r = _BaseMqtt._recv_packet(self, deadline)
        if r[0] not in (3, 4, 9, 13, 2):
            _trace.write("%.3f ODD-PACKET type=%d flags=%d len=%d body=%s" % (time.time(), r[0], r[1], len(r[2]), r[2][:60].hex(" ")) + chr(10))
            _dump("at-odd-packet")
        return r
MiniMqtt = _LoggedMqtt
seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 660
outfile = sys.argv[2] if len(sys.argv) > 2 else "soak_06verify_out.txt"

env = load_env(r"E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/deploy/emqx/.env")
host = env.get("MQTT_HOST", "127.0.0.1")
port = int(env.get("MQTT_PORT", "1883"))

# EMQX API：浸泡前 connected_at 基线
def api_connected_at():
    try:
        tok = base64.b64encode(("%s:%s" % (env["EMQX_DASHBOARD_USER"],
                                           env["EMQX_DASHBOARD_PASS"])).encode()).decode()
        # login 换 bearer
        rq = urllib.request.Request("http://127.0.0.1:%d/api/v5/login" % int(env.get("EMQX_HTTP_PORT", "18083")),
                                    data=json.dumps({"username": env["EMQX_DASHBOARD_USER"],
                                                     "password": env["EMQX_DASHBOARD_PASS"]}).encode(),
                                    headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(rq, timeout=6) as r:
            token = json.loads(r.read().decode()).get("token")
        rq2 = urllib.request.Request("http://127.0.0.1:%d/api/v5/clients?username=stm32_001" % int(env.get("EMQX_HTTP_PORT", "18083")),
                                     headers={"Authorization": "Bearer " + token})
        with urllib.request.urlopen(rq2, timeout=6) as r:
            data = json.loads(r.read().decode())
        if isinstance(data, dict) and data.get("data"):
            return data["data"][0].get("connected_at"), data["data"][0].get("connected")
        return None, "empty_client_list"
    except Exception as e:
        return None, "api_error:%s" % e

ca0, conn0 = api_connected_at()
print("T0 connected_at=%s connected=%s" % (ca0, conn0))

cid = "soak06-" + uuid.uuid4().hex[:8]
dt = MiniMqtt(host, port, cid, env["DESKTOP_USERNAME"], env["DESKTOP_PASSWORD"], keepalive=300)
rc = dt.connect()
dt.subscribe({"iot/v1/devices/+/telemetry": 1, "iot/v1/devices/+/status": 1, "iot/v1/devices/+/event": 1, "iot/v1/devices/+/response": 1})  # Agent 00: force the subscribed path
out = ["T0 connect rc=%s cid=%s" % (rc, cid), "T0 connected_at=%s connected=%s" % (ca0, conn0)]
print(out[-1])

tel = []          # (recv_t, seq, uptime)
hb_events = []    # (recv_t, kind, uptime)
other = 0
reconnects = 0

t_end = time.time() + seconds
while time.time() < t_end:
    try:
        pubs = dt.drain_pubs(1.0)
    except (MqttError, struct.error, ConnectionError, OSError):
        reconnects += 1
        out.append("%.3f | [!] broker drop — reconnect #%d" % (time.time(), reconnects))
        try:
            dt.disconnect()
        except Exception:
            pass
        time.sleep(2)
        try:
            dt = MiniMqtt(host, port, "soak06-" + uuid.uuid4().hex[:8],
                          env["DESKTOP_USERNAME"], env["DESKTOP_PASSWORD"], keepalive=300)
            dt.connect()
            dt.subscribe({"iot/v1/devices/+/telemetry": 1,
                          "iot/v1/devices/+/status": 1,
                          "iot/v1/devices/+/event": 1,
                          "iot/v1/devices/+/response": 1})
        except Exception as e:
            out.append("reconnect failed: %s" % e)
            time.sleep(3)
        continue
    for topic, payload, retain, qos in pubs:
        txt = payload.decode("utf-8", "replace")
        now = time.time()
        if "/telemetry" in topic:
            try:
                seq = int(txt.split('"sequence":')[1].split(",")[0])
            except (ValueError, IndexError):
                seq = -1
            up = None
            if '"mcu_uptime_ms":' in txt:
                try:
                    up = int(txt.split('"mcu_uptime_ms":')[1].split("}")[0])
                except (ValueError, IndexError):
                    up = None
            tel.append((now, seq, up))
        elif "/event" in topic:
            kind = ""
            if '"event_type":"' in txt:
                kind = txt.split('"event_type":"')[1].split('"')[0]
            hb_events.append((now, kind, txt[:200]))
        else:
            other += 1
        if "/event" in topic or other <= 3:
            out.append("%.3f | %s | %s" % (now, topic.split("/")[-1], txt[:180]))

ca1, conn1 = api_connected_at()
out.append("T1 connected_at=%s connected=%s" % (ca1, conn1))

# ---- 判定 ----
res = {"T0_connected_at": ca0, "T1_connected_at": ca1, "T1_connected": conn1,
       "reconnects": reconnects, "telemetry_frames": len(tel),
       "hb_events": [(str(k), u) for _, k, u in hb_events]}
if len(tel) >= 2:
    span = tel[-1][0] - tel[0][0]
    gaps = [tel[i+1][0] - tel[i][0] for i in range(len(tel)-1)]
    max_gap = max(gaps) if gaps else 0
    seqs = [s for _, s, _ in tel if s >= 0]
    seq_jump = (max(seqs) - min(seqs) + 1 - len(set(seqs))) if seqs else None
    res.update({"span_s": round(span, 1), "max_gap_s": round(max_gap, 2),
                "seq_first": seqs[0] if seqs else None, "seq_last": seqs[-1] if seqs else None,
                "seq_gap_count": seq_jump})
    res["B1_pass"] = (span >= 600 and len(tel) >= 110 and max_gap < 15 and seq_jump == 0)
hb_lost = [e for e in hb_events if e[1] == "stm32_heartbeat_lost"]
hb_rec = [e for e in hb_events if e[1] == "stm32_heartbeat_recovered"]
res["hb_lost_n"] = len(hb_lost)
res["hb_recovered_n"] = len(hb_rec)
res["T8_pass"] = (len(hb_lost) == 0 and len(hb_rec) == 0)
res["B2_pass"] = (ca0 == ca1 and conn1 is True)
res["overall"] = "PASS" if (res.get("B1_pass") and res.get("B2_pass") and res.get("T8_pass")) else "FAIL"

out.append("=== VERDICT ===")
out.append(json.dumps(res, ensure_ascii=False, indent=1))
open(outfile, "w", encoding="utf-8").write("\n".join(out))
print(json.dumps(res, ensure_ascii=False, indent=1))
print("--- %d lines -> %s" % (len(out), outfile))
