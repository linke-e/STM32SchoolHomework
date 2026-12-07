# -*- coding: utf-8 -*-
"""soak_telemetry.py - CR-T02-7 acceptance soak watcher (HARDWARE evidence).

判据（CR-T02-7 §5，冻结）：
  W1 连接下，遥测 5 s 节拍连续入云 >= 10 分钟（>=110 帧，无 >15 s 间隙）
  + 命令下行 applied（set_sampling_interval success）
  + 诊断行 [cont] min-free-cont-stack=<n>（串口侧，本脚本不负责）

用法：
  python -B soak_telemetry.py --minutes 12 --out evidence/soak_xxx.json [--cmd-test]

凭据：运行时从 deploy/emqx/.env 解析 DESKTOP_USERNAME/DESKTOP_PASSWORD
（ACL：desktop_app 可订阅四类下行 Topic；网关账号订阅被拒 128）。脚本不内嵌凭据。
"""
import argparse
import json
import os
import re
import sys
import time
import uuid

import paho.mqtt.client as mqtt

HERE = os.path.dirname(os.path.abspath(__file__))
ENV_FILE = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", "deploy", "emqx", ".env"))
GAP_LIMIT_MS = 15000
MIN_FRAMES = 110
MIN_SPAN_S = 600


def load_env():
    env = {}
    with open(ENV_FILE, encoding="utf-8", errors="replace") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            k, v = line.split("=", 1)
            env[k.strip()] = v.strip().strip('"')
    return env


class Recorder(object):
    def __init__(self, device, min_frames=MIN_FRAMES, min_span_s=MIN_SPAN_S):
        self.device = device
        self.min_frames = min_frames
        self.min_span_s = min_span_s
        self.frames = []
        self.status = []
        self.events = []
        self.responses = []
        self.errors = []
        self._t0 = time.monotonic()

    def on_message(self, client, userdata, msg):
        now = time.monotonic()
        rel_ms = int((now - self._t0) * 1000)
        topic = msg.topic
        try:
            doc = json.loads(msg.payload.decode("utf-8"))
        except Exception as exc:  # noqa: BLE001
            self.errors.append({"topic": topic, "error": "json %s" % exc, "rel_ms": rel_ms})
            return
        tail = topic.rsplit("/", 1)[-1]
        if tail == "telemetry":
            data = doc.get("data") or {}
            self.frames.append({
                "rel_ms": rel_ms,
                "uptime": doc.get("gateway_uptime_ms"),
                "ts": doc.get("timestamp_utc_ms"),
                "sequence": data.get("sequence"),
                "mcu_uptime": data.get("mcu_uptime_ms"),
                "msg_id": doc.get("message_id"),
                "mid_dup": False,
            })
        elif tail == "status":
            d = doc.get("data") or {}
            self.status.append({
                "rel_ms": rel_ms,
                "state": d.get("state"),
                "rssi": d.get("wifi_rssi_dbm"),
                "uptime": doc.get("gateway_uptime_ms"),
                "ts": doc.get("timestamp_utc_ms"),
            })
        elif tail == "event":
            d = doc.get("data") or {}
            self.events.append({
                "rel_ms": rel_ms,
                "event_type": d.get("event_type"),
                "severity": d.get("severity"),
                "message": d.get("message"),
                "uptime": doc.get("gateway_uptime_ms"),
            })
        elif tail == "response":
            self.responses.append({"rel_ms": rel_ms, "doc": doc})

    def summary(self):
        frames = self.frames
        out = {"telemetry_frames": len(frames), "window_ms": int((time.monotonic() - self._t0) * 1000)}
        if frames:
            gap_max = 0
            big = []
            for a, b in zip(frames, frames[1:]):
                gap = b["rel_ms"] - a["rel_ms"]
                if gap > gap_max:
                    gap_max = gap
                if gap > GAP_LIMIT_MS:
                    big.append({"after_seq": a.get("sequence"), "gap_ms": gap, "at_rel_ms": b["rel_ms"]})
            seqs = [f["sequence"] for f in frames if isinstance(f.get("sequence"), int)]
            outs = [f["uptime"] for f in frames if isinstance(f.get("uptime"), int)]
            out.update({
                "first_rel_ms": frames[0]["rel_ms"],
                "last_rel_ms": frames[-1]["rel_ms"],
                "continuous_span_s": round((frames[-1]["rel_ms"] - frames[0]["rel_ms"]) / 1000.0, 1),
                "max_gap_ms": gap_max,
                "gaps_over_limit": big,
                "sequence_first": seqs[0] if seqs else None,
                "sequence_last": seqs[-1] if seqs else None,
                "seq_delta": (seqs[-1] - seqs[0]) if len(seqs) >= 2 else None,
                "gw_uptime_first": outs[0] if outs else None,
                "gw_uptime_last": outs[-1] if outs else None,
                "gw_uptime_delta_s": round((outs[-1] - outs[0]) / 1000.0, 1) if len(outs) >= 2 else None,
            })
            out["criterion_frames"] = "PASS" if len(frames) >= self.min_frames else "FAIL"
            out["criterion_span"] = "PASS" if out["continuous_span_s"] >= self.min_span_s else "FAIL"
            out["thresholds"] = {"min_frames": self.min_frames, "min_span_s": self.min_span_s}
            out["criterion_gap"] = "PASS" if gap_max <= GAP_LIMIT_MS else "FAIL"
            out["criterion"] = ("PASS" if all(out[k] == "PASS" for k in
                                ("criterion_frames", "criterion_span", "criterion_gap")) else "FAIL")
        else:
            out["criterion"] = "FAIL"
        states = [s["state"] for s in self.status]
        out["status_msgs"] = len(self.status)
        out["status_states"] = sorted(set(s for s in states if s))
        out["status_last"] = self.status[-1] if self.status else None
        out["events"] = [e for e in self.events if e["event_type"]]
        out["responses"] = [r["doc"] for r in self.responses]
        out["parse_errors"] = self.errors
        return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--minutes", type=float, default=12.0)
    ap.add_argument("--out", default="")
    ap.add_argument("--device", default="stm32_001")
    ap.add_argument("--cmd-test", action="store_true", help="末段下发 set_sampling_interval 并等待 response")
    ap.add_argument("--min-frames", type=int, default=MIN_FRAMES,
                    help="判据帧数下限（CR-T02-7 正式判据=110；短窗口复核可下调）")
    ap.add_argument("--min-span-s", type=float, default=MIN_SPAN_S,
                    help="判据连续跨度下限秒（CR-T02-7 正式判据=600）")
    ap.add_argument("--interval-ms", type=int, default=6000)
    args = ap.parse_args()

    env = load_env()
    host = env.get("MQTT_HOST", "192.168.0.102")
    port = int(env.get("MQTT_PORT", "1883") or 1883)
    user = env.get("DESKTOP_USERNAME") or None
    pw = env.get("DESKTOP_PASSWORD") or None

    rec = Recorder(args.device, args.min_frames, args.min_span_s)
    client = mqtt.Client(client_id="desktop_soak_%s" % uuid.uuid4().hex[:8], clean_session=True, protocol=mqtt.MQTTv311)
    if user:
        client.username_pw_set(user, pw)
    client.on_message = rec.on_message
    client.connect(host, port, keepalive=30)
    client.loop_start()
    client.subscribe([("iot/v1/devices/+/telemetry", 1),
                      ("iot/v1/devices/+/status", 1),
                      ("iot/v1/devices/+/event", 1),
                      ("iot/v1/devices/+/response", 1)])
    print("SOAK start %.1f min, broker %s:%d, device %s" % (args.minutes, host, port, args.device))
    sys.stdout.flush()

    deadline = time.time() + args.minutes * 60.0
    last_report = 0.0
    while time.time() < deadline:
        time.sleep(1.0)
        now = time.time()
        if now - last_report >= 30.0:
            last_report = now
            print("  t+%3ds frames=%d" % (int(args.minutes * 60 - (deadline - now)), len(rec.frames)))
            sys.stdout.flush()

    cmd_id = None
    if args.cmd_test:
        cmd_id = "cmd-%s" % uuid.uuid4().hex[:12]
        payload = {
            "schema_version": "1.0",
            "message_id": "msg-command-%s" % uuid.uuid4().hex[:12],
            "timestamp_utc_ms": int(time.time() * 1000),
            "command_id": cmd_id,
            "device_id": args.device,
            "type": "command",
            "command": "set_sampling_interval",
            "parameters": {"interval_ms": args.interval_ms},
        }
        topic = "iot/v1/devices/%s/command" % args.device
        client.publish(topic, json.dumps(payload), qos=1)
        print("CMD sent %s interval_ms=%d -> %s" % (cmd_id, args.interval_ms, topic))
        sys.stdout.flush()
        t_end = time.time() + 8.0
        while time.time() < t_end:
            time.sleep(0.2)
            if any(r.get("command_id") == cmd_id for r in rec.responses):
                break

    client.loop_stop()
    client.disconnect()
    summ = rec.summary()
    summ["device"] = args.device
    summ["command_id_sent"] = cmd_id
    print(json.dumps(summ, ensure_ascii=False, indent=1)[:6000])
    if args.out:
        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        with open(args.out, "w", encoding="utf-8") as fh:
            json.dump(summ, fh, ensure_ascii=False, indent=1)
        print("WROTE %s" % os.path.abspath(args.out))
    return 0 if summ.get("criterion") == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
