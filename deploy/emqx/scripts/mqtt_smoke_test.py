#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""mqtt_smoke_test.py — EMQX 认证 + ACL 冒烟测试（Agent 06 / T-06 O2 判据）

纯 Python 标准库实现的 MQTT 3.1.1 最小客户端（无需 paho/pip，见 deploy/emqx/README.md）。

判据：认证 + ACL 必须与 docs/protocol/MQTT_PROTOCOL.md v1.2 §2 Topic 矩阵精确一致：
  网关（username=device_id）：仅发布自身 telemetry/status/event/response；仅订阅自身 command。
  桌面（desktop_app）：订阅 iot/v1/devices/+/telemetry|status|event|response；发布 +/command。
  错误凭据 / 匿名 / 未知用户 → 拒绝；越权发布/订阅 → 拒绝。

前置：docker compose up + python scripts/bootstrap_emqx.py 全部 PASS。

用法：
  python mqtt_smoke_test.py [--env-file PATH] [--out JSON_REPORT_PATH]
退出码：0=全部 PASS；1=存在 FAIL；3=Broker 不可达；2=.env 配置错误。
"""
import argparse
import json
import socket
import struct
import sys
import time
from pathlib import Path

CONNECT, CONNACK, PUBLISH, PUBACK = 1, 2, 3, 4
SUBSCRIBE, SUBACK = 8, 9
DISCONNECT = 14

QOS_POS = 1


def load_env(path):
    p = Path(path)
    if not p.is_file():
        print("[FAIL] env file not found: %s" % p)
        sys.exit(2)
    env = {}
    for line in p.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            env[k.strip()] = v.strip()
    return env


def enc_str(s):
    b = s.encode("utf-8")
    return struct.pack(">H", len(b)) + b


def enc_varint(n):
    out = b""
    while True:
        d = n % 128
        n //= 128
        if n:
            d |= 0x80
        out += bytes([d])
        if not n:
            return out


class MqttError(Exception):
    pass


class MiniMqtt:
    """MQTT 3.1.1 最小客户端：connect/subscribe/publish/recv，QoS 0/1。"""

    def __init__(self, host, port, client_id, username=None, password=None,
                 keepalive=30, net_timeout=6.0):
        self.host, self.port = host, port
        self.client_id = client_id
        self.username, self.password = username, password
        self.keepalive = keepalive
        self.net_timeout = net_timeout
        self.sock = None
        self.rc = None
        self._buf = b""
        self._pubs = []          # (topic, payload, retain, qos)
        self._pending = {}       # packet_id -> {"type": SUBACK|PUBACK, "data": ...}
        self._pid = 0

    # ---- 基础 I/O ----
    def _recv_exact(self, n, deadline):
        data = b""
        while len(data) < n:
            remain = deadline - time.time()
            if remain <= 0:
                raise MqttError("recv timeout (%d/%d bytes)" % (len(data), n))
            self.sock.settimeout(remain)
            try:
                chunk = self.sock.recv(n - len(data))
            except (TimeoutError, socket.timeout):
                # 窗口耗尽且无数据——"没有更多消息"的正常结束（Python 3.10+:
                # socket.timeout 即 TimeoutError）
                raise MqttError("recv timeout (%d/%d bytes)" % (len(data), n))
            if not chunk:
                raise MqttError("connection closed by broker")
            data += chunk
        return data

    def _recv_packet(self, deadline):
        """读一帧（fixed header + body），返回 (ptype, flags, body)。"""
        b1 = self._recv_exact(1, deadline)[0]
        ptype, flags = b1 >> 4, b1 & 0x0F
        mult, rl = 1, 0
        while True:
            d = self._recv_exact(1, deadline)[0]
            rl += (d & 0x7F) * mult
            if not (d & 0x80):
                break
            mult *= 128
        return ptype, flags, self._recv_exact(rl, deadline) if rl else b""

    def _pump(self, until_type, timeout):
        """读包并分发，直到收到 until_type 类型包或超时。"""
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                ptype, flags, body = self._recv_packet(deadline)
            except MqttError as e:
                if "recv timeout" in str(e):
                    return None
                raise
            if ptype == PUBLISH:
                qos = (flags >> QOS_POS) & 0x03
                retain = flags & 0x01
                tl = struct.unpack(">H", body[:2])[0]
                topic = body[2:2 + tl].decode("utf-8")
                pos = 2 + tl
                pid = None
                if qos > 0:
                    pid = struct.unpack(">H", body[pos:pos + 2])[0]
                    pos += 2
                payload = body[pos:]
                self._pubs.append((topic, payload, retain, qos))
                if qos > 0 and pid is not None:
                    self._send_raw(PUBACK, 0, struct.pack(">H", pid))
            elif ptype == SUBACK:
                pid = struct.unpack(">H", body[:2])[0]
                codes = list(body[2:])
                self._pending.setdefault(pid, {})["suback"] = codes
                if until_type == "suback" and pid in self._pending and "suback" in self._pending[pid]:
                    return codes
            elif ptype == PUBACK:
                pid = struct.unpack(">H", body[:2])[0]
                self._pending.setdefault(pid, {})["puback"] = True
                if until_type == "puback" and pid in self._pending and "puback" in self._pending[pid]:
                    return pid
            elif ptype == CONNACK:
                self.rc = body[1]
                return self.rc
        return None

    def _send_raw(self, ptype, flags, body):
        self.sock.sendall(bytes([(ptype << 4) | flags]) + enc_varint(len(body)) + body)

    # ---- MQTT 动作 ----
    def connect(self):
        self.sock = socket.create_connection((self.host, self.port), timeout=self.net_timeout)
        vh = enc_str("MQTT") + bytes([0x04])          # MQTT 3.1.1, level 4
        flags = 0x02                                   # clean session
        payload = enc_str(self.client_id)
        if self.username is not None:
            flags |= 0x80
            payload += enc_str(self.username)
            if self.password is not None:
                flags |= 0x40
                payload += enc_str(self.password)
        vh += bytes([flags]) + struct.pack(">H", self.keepalive)
        self._send_raw(CONNECT, 0, vh + payload)
        deadline = time.time() + self.net_timeout
        while True:
            rc = self._pump(None, self.net_timeout)
            if self.rc is not None:
                return self.rc
            if time.time() > deadline:
                raise MqttError("no CONNACK")

    def subscribe(self, filters):
        """filters: {topic_filter: qos} → {topic_filter: granted(0..2 或 0x80)}"""
        self._pid += 1
        pid = self._pid
        body = struct.pack(">H", pid)
        for tf, qos in filters.items():
            body += enc_str(tf) + bytes([qos])
        self._send_raw(SUBSCRIBE, 0x02, body)
        codes = self._pump("suback", self.net_timeout)
        if codes is None:
            raise MqttError("no SUBACK for pid %d" % pid)
        return dict(zip(filters.keys(), codes))

    def publish(self, topic, payload, qos=1, retain=False, wait_puback=True):
        payload = payload.encode("utf-8") if isinstance(payload, str) else payload
        flags = (qos << QOS_POS) | (1 if retain else 0)
        body = enc_str(topic)
        pid = None
        if qos > 0:
            self._pid += 1
            pid = self._pid
            body += struct.pack(">H", pid)
        body += payload
        self._send_raw(PUBLISH, flags, body)
        if qos > 0 and wait_puback:
            deadline = time.time() + self.net_timeout
            while time.time() < deadline:
                if self._pump("puback", self.net_timeout) == pid:
                    return pid
                if time.time() > deadline:
                    raise MqttError("no PUBACK for pid %d" % pid)
        return pid

    def drain_pubs(self, window_s):
        self._pump(None, window_s)
        pubs, self._pubs = self._pubs, []
        return pubs

    def disconnect(self):
        try:
            self._send_raw(DISCONNECT, 0, b"")
            self.sock.close()
        except OSError:
            pass


# =====================================================================
# 冒烟用例矩阵
# =====================================================================
ROOT = "iot/v1/devices"


def check(name, ok, detail):
    print("[%s] %s — %s" % ("PASS" if ok else "FAIL", name, detail))
    return {"case": name, "status": "PASS" if ok else "FAIL", "detail": detail}


def run(env):
    host = env.get("MQTT_HOST", "127.0.0.1")
    port = int(env.get("MQTT_PORT", "1883"))
    gw_user, gw_pass = env["GW_USERNAME"], env["GW_PASSWORD"]
    dt_user, dt_pass = env["DESKTOP_USERNAME"], env["DESKTOP_PASSWORD"]
    results = []

    # 预检：TCP 端口
    try:
        socket.create_connection((host, port), timeout=3).close()
    except OSError as e:
        print("[BLOCKED] broker %s:%d unreachable: %s" % (host, port, e))
        sys.exit(3)

    spoof_dev = "spoofer_001"          # 不存在的 device_id（符合 DATA_SCHEMA §1 正则）
    gw_ana = gw_user                    # ESP 按约定 username = device_id（deploy README）
    gw_cid = "gateway_%s" % gw_user     # MQTT §1 ClientID 约定
    dt_cid = "desktop_smoke01"          # MQTT §1：desktop_<≥6字符后缀>

    # ---------- T1/T2/T3：网关认证 + 自身订阅 + 越权订阅 ----------
    gw = MiniMqtt(host, port, gw_cid, gw_user, gw_pass)
    rc = gw.connect()
    results.append(check("T1 gateway auth accepted", rc == 0, "CONNACK rc=%s" % rc))
    if rc != 0:
        print("[BLOCKED] gateway auth failed; aborting ACL cases (need bootstrap first)")
        print("SMOKE RESULT: FAIL (%d PASS / %d FAIL)"
              % (sum(1 for r in results if r["status"] == "PASS"),
                 sum(1 for r in results if r["status"] == "FAIL")))
        sys.exit(1)

    grants = gw.subscribe({ROOT + "/" + gw_user + "/command": 1})
    results.append(check("T2 gateway subscribe own command granted",
                         grants.get(ROOT + "/" + gw_user + "/command") == 1,
                         "SUBACK=%s" % grants))

    # 混合订阅探针：自身 command（应允许）+ 全局遥测通配（应 0x80 拒绝）
    probe = MiniMqtt(host, port, gw_cid + "_probe", gw_user, gw_pass)
    rc2 = probe.connect()
    if rc2 == 0:
        grants2 = probe.subscribe({ROOT + "/" + gw_user + "/command": 1,
                                   ROOT + "/+/telemetry": 1})
        own_ok = grants2.get(ROOT + "/" + gw_user + "/command") == 1
        wild_deny = grants2.get(ROOT + "/+/telemetry") == 0x80
        results.append(check("T3 gateway wildcard subscribe denied (0x80)",
                             own_ok and wild_deny, "SUBACK=%s" % grants2))
        probe.disconnect()
    else:
        results.append(check("T3 gateway wildcard subscribe denied (0x80)", False,
                             "probe conn rc=%s" % rc2))

    # ---------- T4/T5：桌面认证 + 通配订阅 + 遥测路由 ----------
    dt = MiniMqtt(host, port, dt_cid, dt_user, dt_pass)
    rc = dt.connect()
    results.append(check("T4 desktop auth accepted", rc == 0, "CONNACK rc=%s" % rc))
    dsub = {}
    if rc == 0:
        dsub = dt.subscribe({ROOT + "/+/telemetry": 1, ROOT + "/+/status": 1,
                             ROOT + "/+/event": 1, ROOT + "/+/response": 1})
        results.append(check("T5 desktop wildcard subscribes granted",
                             all(v == 1 for v in dsub.values()), "SUBACK=%s" % dsub))

    # ---------- T6/T7：合法遥测发布 → 桌面收到；越权发布 → 桌面收不到 ----------
    msg_id = "smoke-tel-20261129-0001"
    tel_payload = json.dumps({
        "schema_version": "1.0", "message_id": msg_id, "device_id": gw_ana,
        "type": "telemetry", "timestamp_utc_ms": 1795750000000,
        "gateway_uptime_ms": 123456,
        "data": {"sequence": 1001, "mcu_uptime_ms": 1234567,
                 "sensors": [{"sensor_id": "sensor_001", "sensor_type": "DHT22",
                              "status": "ok",
                              "values": {"temperature_c": 25.6, "humidity_rh": 62.3}}]}})
    if rc == 0 and dsub:
        gw.publish(ROOT + "/" + gw_user + "/telemetry", tel_payload, qos=1)
        time.sleep(0.4)
        pubs = dt.drain_pubs(3.0)
        got = [p for p in pubs if p[0] == ROOT + "/" + gw_user + "/telemetry"
               and msg_id.encode() in p[1]]
        results.append(check("T6 telemetry routed to desktop subscriber", len(got) == 1,
                             "desktop received %d matching/%d total" % (len(got), len(pubs))))

        gw.publish(ROOT + "/" + spoof_dev + "/telemetry",
                   tel_payload.replace(msg_id, "smoke-spoof-0001"), qos=0)
        time.sleep(0.5)
        pubs2 = dt.drain_pubs(2.5)
        spoofed = [p for p in pubs2 if spoof_dev in p[0]]
        results.append(check("T7 gateway spoofed-device publish denied",
                             len(spoofed) == 0,
                             "desktop got %d spoof pubs (deny_action=ignore: 静默丢弃)"
                             % len(spoofed)))
    else:
        results.append(check("T6/T7 route+deny cases", False, "skipped: desktop not ready"))

    # ---------- T8：桌面 command 下行 → 网关收到 ----------
    cmd_id = "smoke-cmd-20261129-0001"
    cmd_payload = json.dumps({
        "schema_version": "1.0", "message_id": "smoke-cmd-msg-0001", "device_id": gw_ana,
        "type": "command", "timestamp_utc_ms": 1795750000000,
        "command_id": cmd_id, "command": "set_sampling_interval",
        "parameters": {"interval_ms": 5000}})
    pubs = gw.drain_pubs(0.2)
    dt.publish(ROOT + "/" + gw_user + "/command", cmd_payload, qos=1)
    pubs = gw.drain_pubs(3.0)
    got = [p for p in pubs if p[0] == ROOT + "/" + gw_user + "/command"
           and cmd_id.encode() in p[1]]
    results.append(check("T8 command routed to gateway subscriber", len(got) == 1,
                         "gateway received %d matching/%d total" % (len(got), len(pubs))))

    # ---------- T9：retained status（LWT/在线状态路径）----------
    st_payload = json.dumps({
        "schema_version": "1.0", "message_id": "smoke-sta-20261129-0001",
        "device_id": gw_ana, "type": "status", "timestamp_utc_ms": None,
        "gateway_uptime_ms": 123456,
        "data": {"state": "online", "firmware_version": "1.0.0",
                 "wifi_rssi_dbm": -58, "broker_connected": True}})
    gw.publish(ROOT + "/" + gw_user + "/status", st_payload, qos=1, retain=True)
    # 桌面重连后按 retain 语义必须收到（保留位=1）
    dt.disconnect()
    time.sleep(0.5)
    dt2 = MiniMqtt(host, port, dt_cid + "b", dt_user, dt_pass)
    rc = dt2.connect()
    ok = False
    detail = "desktop reconnect rc=%s" % rc
    if rc == 0:
        dt2.subscribe({ROOT + "/+/status": 1})
        pubs = dt2.drain_pubs(3.0)
        ret = [p for p in pubs if p[0] == ROOT + "/" + gw_user + "/status"
               and b'"state": "online"' in p[1] and p[2] == 1]
        ok = len(ret) == 1
        detail = "retained status received=%d (retain flag=%s)" % (
            len(ret), [p[2] for p in pubs])
    results.append(check("T9 retained status delivered on (re)subscribe", ok, detail))
    dt2.disconnect()
    gw.publish(ROOT + "/" + gw_user + "/status", "", qos=1, retain=True)  # 清除保留消息
    gw.drain_pubs(0.5)

    # ---------- T10–T12：认证拒绝路径 ----------
    bad = MiniMqtt(host, port, gw_cid + "_badpw", gw_user, "wrong-password")
    rc = bad.connect()
    results.append(check("T10 wrong password rejected", rc in (4, 5), "CONNACK rc=%s" % rc))
    if rc == 0:
        bad.disconnect()

    anon = MiniMqtt(host, port, "desktop_anon01", None, None)
    rc = anon.connect()
    results.append(check("T11 anonymous rejected", rc in (4, 5), "CONNACK rc=%s" % rc))
    if rc == 0:
        anon.disconnect()

    unk = MiniMqtt(host, port, "desktop_intr01", "intruder_user", "whatever")
    rc = unk.connect()
    results.append(check("T12 unknown user rejected", rc in (4, 5), "CONNACK rc=%s" % rc))
    if rc == 0:
        unk.disconnect()

    # 桌面越权订阅 $SYS（管理面）必须拒绝
    dt3 = MiniMqtt(host, port, dt_cid + "c", dt_user, dt_pass)
    rc3 = dt3.connect()
    if rc3 == 0:
        g3 = dt3.subscribe({"$SYS/#": 1})
        results.append(check("T13 desktop subscribe $SYS denied (0x80)",
                             g3.get("$SYS/#") == 0x80, "SUBACK=%s" % g3))
        dt3.disconnect()
    else:
        results.append(check("T13 desktop subscribe $SYS denied (0x80)", False,
                             "conn rc=%s" % rc3))

    gw.disconnect()
    if dt.sock:
        dt.disconnect()
    return results


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--env-file", default=str(Path(__file__).resolve().parent.parent / ".env"))
    ap.add_argument("--out", default=None)
    args = ap.parse_args()
    env = load_env(args.env_file)
    missing = [k for k in ("GW_USERNAME", "GW_PASSWORD", "DESKTOP_USERNAME", "DESKTOP_PASSWORD")
               if not env.get(k)]
    if missing:
        print("[FAIL] missing .env keys: %s" % ", ".join(missing))
        sys.exit(2)
    if any(env[k].startswith("CHANGE_ME") for k in
           ("GW_PASSWORD", "DESKTOP_PASSWORD")):
        print("[FAIL] placeholders not replaced (CHANGE_ME_*)")
        sys.exit(2)
    results = run(env)
    n_fail = sum(1 for r in results if r["status"] == "FAIL")
    n_pass = sum(1 for r in results if r["status"] == "PASS")
    overall = "PASS" if n_fail == 0 and n_pass > 0 else "FAIL"
    host = env.get("MQTT_HOST", "127.0.0.1")
    port = int(env.get("MQTT_PORT", "1883"))
    print("=" * 62)
    print("SMOKE RESULT: %s  (%d PASS / %d FAIL)  broker=%s:%d"
          % (overall, n_pass, n_fail, host, port))
    for r in results:
        print("  %-4s %s" % (r["status"], r["case"]))
    if args.out:
        Path(args.out).write_text(json.dumps({
            "script": "mqtt_smoke_test.py",
            "broker": "%s:%d" % (host, port),
            "overall": overall, "pass": n_pass, "fail": n_fail,
            "cases": results}, indent=2), encoding="utf-8")
        print("report written: %s" % args.out)
    sys.exit(0 if overall == "PASS" else 1)


if __name__ == "__main__":
    main()
