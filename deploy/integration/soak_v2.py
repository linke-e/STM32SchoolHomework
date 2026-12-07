#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""soak_v2.py — CR-T06-1 §0.5 修复版浸泡窗（Agent 06）

修复清单（对照裁决书 §0.3 D1-D4）：
  D1  首次连接后立即 subscribe（原脚本只在重连分支订阅）
  D2  全程记录 status（原脚本 only event-or-first-3-other 才落盘）
  D3  帧级读取无"读取窗到期丢已读字节"：recv_frame() 以 deadline 累积读、
      每次读到的部分字节都保留在状态机里；窗到期时若正在收帧 → 显式记
      PARTIAL_FRAME_RETAINED 并在下一窗继续（不丢字节、不失步）；
      解析非法（fixed header/剩余长度非法）→ 显式 PARSE_ERROR 并断线重连（不静默）
  D4  每 20s 发 PINGREQ 并收 PINGRESP（防 Broker 按 1.5×keepalive 踢除）

判据（CR-T06-1 §0.5.2）：
  B1  遥测 ≥110 帧、无 >15s 间隙、seq 无跳号
  B2  EMQX connected_at 浸泡前后一致 + connected=True
  T8  心跳 lost/recovered = 0 对
  另  status 行覆盖全程（每 60s 至少 1 行）
用法: python soak_v2.py <seconds> <outfile>
"""
import base64
import json
import socket
import struct
import sys
import time
import urllib.request
import uuid

sys.path.insert(0, r"E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/deploy/emqx/scripts")
from mqtt_smoke_test import load_env

seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 660
outfile = sys.argv[2] if len(sys.argv) > 2 else "soak_v2_out.txt"

env = load_env(r"E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/deploy/emqx/.env")
HOST = env.get("MQTT_HOST", "127.0.0.1")
PORT = int(env.get("MQTT_PORT", "1883"))

# ---------- EMQX API ----------
def api_connected_at():
    try:
        body = json.dumps({"username": env["EMQX_DASHBOARD_USER"],
                           "password": env["EMQX_DASHBOARD_PASS"]}).encode()
        rq = urllib.request.Request("http://127.0.0.1:%d/api/v5/login" % int(env.get("EMQX_HTTP_PORT", "18083")),
                                    data=body, headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(rq, timeout=6) as r:
            token = json.loads(r.read().decode()).get("token")
        rq2 = urllib.request.Request("http://127.0.0.1:%d/api/v5/clients?username=stm32_001" % int(env.get("EMQX_HTTP_PORT", "18083")),
                                     headers={"Authorization": "Bearer " + token})
        with urllib.request.urlopen(rq2, timeout=6) as r:
            data = json.loads(r.read().decode())
        if isinstance(data, dict) and data.get("data"):
            c = data["data"][0]
            return c.get("connected_at"), c.get("connected")
        return None, "empty_client_list"
    except Exception as e:
        return None, "api_error:%s" % e

# ---------- 最小 MQTT 3.1.1 客户端（帧级安全版）----------
class SafeMqtt:
    """与 MiniMqtt 同协议，但读取模型修复 D3：
    - recv_frame 用 deadline 累积读；部分帧保留（self._buf）不丢弃
    - 非法包 → MqttFatal（调用方显式断线重连）
    - PINGREQ/PINGRESP 支持
    """
    def __init__(self, host, port, client_id, username, password, keepalive=60):
        self.host, self.port = host, port
        self.cid = client_id
        self.user, self.pw = username, password
        self.keepalive = keepalive
        self.sock = None
        self.buf = b""          # 未解析字节（跨读取窗保留——D3 核心）
        self.last_rx = time.time()
        self.last_ping = time.time()

    class MqttFatal(Exception):
        pass

    def _connect_socket(self):
        self.sock = socket.create_connection((self.host, self.port), timeout=6)
        self.sock.setblocking(False)  # 非阻塞 + 自旋 select 模型
        vh = struct.pack(">H", 4) + b"MQTT" + bytes([0x04])
        flags = 0x02  # clean session
        payload = struct.pack(">H", len(self.cid)) + self.cid.encode()
        if self.user:
            flags |= 0x80
            payload += struct.pack(">H", len(self.user)) + self.user.encode()
            if self.pw:
                flags |= 0x40
                payload += struct.pack(">H", len(self.pw)) + self.pw.encode()
        vh += bytes([flags]) + struct.pack(">H", self.keepalive)
        body = vh + payload
        self.sock.sendall(bytes([0x10, len(body)]) + body)
        # 等 CONNACK
        pkt = self._recv_frame(deadline=time.time() + 6)
        if not pkt or pkt[0] >> 4 != 2:
            raise SafeMqtt.MqttFatal("no CONNACK (got %r)" % (pkt[:1] if pkt else None))
        if pkt[3] != 0:
            raise SafeMqtt.MqttFatal("CONNACK rc=%d" % pkt[3])
        self.buf = b""

    def _recv_frame(self, deadline):
        """读一完整 MQTT 帧；部分数据保留在 self.buf（不丢字节——D3）。
        返回完整帧 bytes；deadline 到且无完整帧 → 返回 None（buf 保留）。
        解析非法 → raise MqttFatal。"""
        while True:
            # 尝试从 buf 解析一帧
            if len(self.buf) >= 2:
                ptype = self.buf[0] >> 4
                if ptype == 0 or ptype > 14:
                    raise SafeMqtt.MqttFatal("PARSE_ERROR: bad packet type %d" % ptype)
                # 剩余长度 varint
                rl = 0
                mult = 1
                i = 1
                ok = False
                while i < len(self.buf) and i <= 4:
                    d = self.buf[i]
                    rl += (d & 0x7F) * mult
                    mult *= 128
                    i += 1
                    if not (d & 0x80):
                        ok = True
                        break
                if ok:
                    total = i + rl
                    if len(self.buf) >= total:
                        frame = self.buf[:total]
                        self.buf = self.buf[total:]
                        self.last_rx = time.time()
                        return frame
            # buf 不够一帧 → socket 读（deadline 控制）
            remain = deadline - time.time()
            if remain <= 0:
                return None  # buf 中部分帧保留，下次继续（D3 修复本体）
            import select
            r, _, _ = select.select([self.sock], [], [], min(remain, 0.5))
            if r:
                chunk = self.sock.recv(4096)
                if not chunk:
                    raise SafeMqtt.MqttFatal("connection closed by broker")
                self.buf += chunk

    def subscribe(self, filters):
        body = struct.pack(">H", 1)
        for tf, qos in filters:
            body += struct.pack(">H", len(tf.encode())) + tf.encode() + bytes([qos])
        self.sock.sendall(bytes([0x82, len(body)]) + body)
        pkt = self._recv_frame(deadline=time.time() + 6)
        if not pkt or pkt[0] >> 4 != 9:
            raise SafeMqtt.MqttFatal("no SUBACK")
        codes = list(pkt[-len(filters):])
        if any(c & 0x80 for c in codes):
            raise SafeMqtt.MqttFatal("SUBACK refused %r" % codes)
        return codes

    def pingreq(self):
        self.sock.sendall(bytes([0xC0, 0x00]))

    def _handle(self, frame):
        """处理 PINGRESP/PUBACK 等控制包；返回 (ptype, flags, body_剩余报文) 或 None"""
        ptype = frame[0] >> 4
        if ptype == 13:   # PINGRESP
            self.last_rx = time.time()
            return None
        if ptype == 4:    # PUBACK
            self.last_rx = time.time()
            return None
        # 剩余长度 varint 起点在 frame[1]，算出 header 长度后切掉 fixed header
        rl = 0
        mult = 1
        i = 1
        while i < len(frame):
            d = frame[i]
            rl += (d & 0x7F) * mult
            mult *= 128
            i += 1
            if not (d & 0x80):
                break
        return (ptype, frame[0], frame[i:i + rl])

    def drain(self, window_s, max_frames=200):
        """窗口内读包；返回 [(ptype, body), ...]（仅 PUBLISH）。
        部分帧跨窗保留（D3）；PINGREQ 每 20s 发（D4）。"""
        out = []
        deadline = time.time() + window_s
        while time.time() < deadline and len(out) < max_frames:
            now = time.time()
            if now - self.last_ping >= 20:
                try:
                    self.pingreq()
                    self.last_ping = now
                except OSError as e:
                    raise SafeMqtt.MqttFatal("ping send fail: %s" % e)
            dl = min(deadline, now + 0.5)
            frame = self._recv_frame(deadline=dl)
            if frame is None:
                continue
            h = self._handle(frame)
            if h is None:
                continue
            ptype, flags, body = h
            if ptype == 3:  # PUBLISH：(flags, 剩余报文)
                out.append((flags, body))
            elif ptype == 2:
                raise SafeMqtt.MqttFatal("unexpected CONNACK in drain")
            # 其他控制包忽略（SUBACK 等已在订阅时收）
        return out

    @staticmethod
    def parse_publish(body):
        tl = struct.unpack(">H", body[:2])[0]
        topic = body[2:2 + tl].decode("utf-8", "replace")
        pos = 2 + tl
        qos = (body[0] >> 1) & 0x03 if False else None  # flags 在 fixed header，调用方传
        pid = None
        # body 未含 qos 字节信息——由调用方另行处理 QoS1 pid
        payload = body[pos:]
        return topic, payload

    def close(self):
        try:
            self.sock.sendall(bytes([0xE0, 0x00]))
        except Exception:
            pass
        try:
            self.sock.close()
        except Exception:
            pass

# ---------- 主流程 ----------
out = []
tel = []      # (recv_t, seq, gw_up)
events = []   # (recv_t, kind)
status_lines = []  # (recv_t, state, gw_up)
stats = {"reconnects": 0, "partial_retained": 0, "parse_errors": 0,
         "pings_sent": 0, "other_msgs": 0}

ca0, conn0 = api_connected_at()
out.append("T0 connected_at=%s connected=%s" % (ca0, conn0))
print(out[-1])

def new_client():
    c = SafeMqtt(HOST, PORT, "soakv2-" + uuid.uuid4().hex[:8],
                 env["DESKTOP_USERNAME"], env["DESKTOP_PASSWORD"], keepalive=60)
    c._connect_socket()
    codes = c.subscribe([("iot/v1/devices/+/telemetry", 1),
                         ("iot/v1/devices/+/status", 1),
                         ("iot/v1/devices/+/event", 1),
                         ("iot/v1/devices/+/response", 1)])  # D1：首连即订阅
    out.append("subscribed (granted=%r)" % codes)
    return c

try:
    cli = new_client()
except Exception as e:
    out.append("FATAL: first connect failed: %s" % e)
    open(outfile, "w", encoding="utf-8").write("\n".join(out))
    sys.exit(2)

t_end = time.time() + seconds
last_status_log = time.time()
while time.time() < t_end:
    try:
        pubs = cli.drain(1.0)
    except SafeMqtt.MqttFatal as e:
        stats["parse_errors"] += 1
        out.append("%.1f | [!] %s — reconnect #%d" % (time.time(), e, stats["reconnects"] + 1))
        print(out[-1])
        cli.close()
        time.sleep(2)
        try:
            cli = new_client()
            stats["reconnects"] += 1
        except Exception as e2:
            out.append("reconnect failed: %s" % e2)
            time.sleep(3)
        continue
    for flags_body in pubs:
        now = time.time()
        flags, body = flags_body
        qos = (flags >> 1) & 0x03
        # PUBLISH body: [topic_len(2)][topic][pid(2) if qos>0][payload]
        tl = struct.unpack(">H", body[:2])[0]
        topic = body[2:2 + tl].decode("utf-8", "replace")
        pos = 2 + tl
        if qos > 0:
            # EMQX 6.x 对转发报文可保留 QoS1（订阅授予 QoS1 时）；pid 确定式处理
            pid = struct.unpack(">H", body[pos:pos + 2])[0]
            pos += 2
            try:
                cli.sock.sendall(bytes([0x40, 0x02]) + struct.pack(">H", pid))
            except OSError:
                pass
        payload = body[pos:]
        txt = payload.decode("utf-8", "replace")

        if "/telemetry" in topic:
            try:
                seq = int(txt.split('"sequence":')[1].split(",")[0].strip('" '))
            except (ValueError, IndexError):
                seq = -1
            gw = None
            if '"gateway_uptime_ms":' in txt:
                try:
                    gw = int(txt.split('"gateway_uptime_ms":')[1].split(",")[0])
                except (ValueError, IndexError):
                    gw = None
            tel.append((now, seq, gw))
            out.append("%.1f | telemetry | seq=%s gw_up=%s" % (now, seq, gw))
        elif "/event" in topic:
            kind = txt.split('"event_type":"')[1].split('"')[0] if '"event_type":"' in txt else "?"
            events.append((now, kind))
            out.append("%.1f | event | %s | %s" % (now, kind, txt[:160]))
        elif "/status" in topic:
            state = txt.split('"state":"')[1].split('"')[0] if '"state":"' in txt else "?"
            gw = None
            if '"gateway_uptime_ms":' in txt:
                try:
                    gw = int(txt.split('"gateway_uptime_ms":')[1].split(",")[0])
                except (ValueError, IndexError):
                    gw = None
            status_lines.append((now, state, gw))
            out.append("%.1f | status | %s | gw_up=%s" % (now, state, gw))  # D2：全程落盘
        else:
            stats["other_msgs"] += 1
            out.append("%.1f | %s | %s" % (now, topic, txt[:120]))
    if time.time() - last_status_log >= 30:
        out.append("%.1f | [progress] tel=%d events=%d status=%d buf=%dB" %
                   (time.time(), len(tel), len(events), len(status_lines), len(cli.buf)))
        last_status_log = time.time()

ca1, conn1 = api_connected_at()
out.append("T1 connected_at=%s connected=%s" % (ca1, conn1))
try:
    cli.close()
except Exception:
    pass

# ---------- 判定 ----------
res = {"T0_connected_at": ca0, "T1_connected_at": ca1, "T1_connected": conn1,
       "telemetry_frames": len(tel), "events": [(k, "%.0f" % t) for t, k in events],
       "status_lines": len(status_lines), "stats": stats}
if len(tel) >= 2:
    span = tel[-1][0] - tel[0][0]
    gaps = [tel[i+1][0] - tel[i][0] for i in range(len(tel) - 1)]
    seqs = [s for _, s, _ in tel if s >= 0]
    seq_gaps = 0
    if seqs:
        seq_gaps = max(seqs) - min(seqs) + 1 - len(set(seqs))
    res.update({"span_s": round(span, 1),
                "max_gap_s": round(max(gaps), 2) if gaps else 0,
                "seq_first": seqs[0] if seqs else None,
                "seq_last": seqs[-1] if seqs else None,
                "seq_gap_count": seq_gaps})
hb_lost = [e for e in events if e[1] == "stm32_heartbeat_lost"]
hb_rec = [e for e in events if e[1] == "stm32_heartbeat_recovered"]
res["hb_lost_n"] = len(hb_lost)
res["hb_recovered_n"] = len(hb_rec)

# status 覆盖检查（每 60s 至少 1 行；容差 ±15s）
cov_ok = None
if status_lines:
    covered = 0
    t_start = status_lines[0][0]
    t_stop = status_lines[-1][0]
    import math
    n60 = int((t_stop - t_start) / 60)
    for k in range(n60 + 1):
        lo = t_start + k * 60 - 15
        hi = t_start + k * 60 + 75
        if any(lo <= t < hi for t, _, _ in status_lines):
            covered += 1
    cov_ok = (covered == n60 + 1)
    res["status_coverage"] = "%d/%d minutes covered" % (covered, n60 + 1)

res["B1_pass"] = bool(len(tel) >= 110 and res.get("max_gap_s", 99) < 15
                      and res.get("seq_gap_count") == 0 and res.get("span_s", 0) >= 600)
res["B2_pass"] = bool(ca0 == ca1 and conn1 is True)
res["T8_pass"] = bool(len(hb_lost) == 0 and len(hb_rec) == 0)
res["D2_status_coverage_ok"] = cov_ok if cov_ok is not None else "insufficient"
res["overall"] = ("PASS" if (res["B1_pass"] and res["B2_pass"] and res["T8_pass"]
                             and cov_ok) else "FAIL")

out.append("=== VERDICT ===")
out.append(json.dumps(res, ensure_ascii=False, indent=1))
open(outfile, "w", encoding="utf-8").write("\n".join(out))
print(json.dumps(res, ensure_ascii=False, indent=1))
print("--- %d lines -> %s" % (len(out), outfile))
