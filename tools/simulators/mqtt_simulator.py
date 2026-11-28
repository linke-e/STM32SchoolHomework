# -*- coding: utf-8 -*-
"""MQTT Simulator — ESP8266 网关行为模拟器（Agent 05 测试资产）。

依据：MQTT_PROTOCOL.md v1.1（Topic/QoS-retain 矩阵/envelope/event 注册表/
      命令白名单/LWT/幂等）、DATA_SCHEMA.md v1.1。

模式：
  validate — 离线校验一条 MQTT 消息（envelope+data 全量规则），无需 Broker。
             本机当前可执行（无外部依赖）。
  attack   — 向 Broker 注入测试流量：重复投递（message_id 相同）、乱序
             （sequence 回退）、限频违规 event（<60 s 重复 lost）——用于
             驱动 Qt 幂等/事件处理测试。需要传输层。
  gateway  — 完整 ESP8266 网关模拟：retained online → 订阅 command →
             校验（1001–1004）→ 转发 UART COMMAND 帧 → RESPONSE → 发布
             response；周期 telemetry/status；LWT offline。
             需要 Broker + 传输层。

传输层（--transport）：
  paho      — paho-mqtt ≥1.6（推荐；`pip install paho-mqtt`）
  mqttx-cli — D:\BuildRequire\MQTT\MQTTX_CLI_BIN\mqttx.exe 子进程（尽力支持，
              pub 稳定、sub 解析依赖其输出格式）
  auto      — 依可用性自动选择

凭据不写入本仓库（AGENTS.md）：用 --username/--password 或环境变量
MQTT_USERNAME/MQTT_PASSWORD 传入；日志不得输出明文密码。
"""

import argparse
import json
import os
import subprocess
import sys
import time
import uuid
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "simulators"))

from protocol import mqtt as Pmqtt             # noqa: E402
from protocol import commands as Pcommands    # noqa: E402
from protocol import frame as Pframe           # noqa: E402

MQTTX_CLI = r"D:\BuildRequire\MQTT\MQTTX_CLI_BIN\mqttx.exe"


# ---------------------------------------------------------------- envelope

def make_envelope(device_id: str, mtype: str, data: dict, *,
                  command_id: str = None, result: str = None,
                  error_code: int = None, message: str = None,
                  applied: dict = None, command: str = None,
                  parameters: dict = None, synced: bool = True) -> dict:
    """按 §3.1/§7 构造 envelope（message_id 随机 UUIDv4）。"""
    env = {
        "schema_version": Pmqtt.SCHEMA_VERSION_CURRENT,
        "message_id": str(uuid.uuid4()),
        "device_id": device_id,
    }
    if mtype in ("telemetry", "status", "event"):
        env["timestamp_utc_ms"] = int(time.time() * 1000) if synced else None
        env["gateway_uptime_ms"] = int(time.monotonic() * 1000)
        env["type"] = mtype
        env["data"] = data
    elif mtype == "command":
        # v1.2 §3.2：command 必填 timestamp_utc_ms（Qt 生成命令时刻，
        # 非 null）；gateway_uptime_ms/data 不得携带
        env["timestamp_utc_ms"] = int(time.time() * 1000)
        env["command_id"] = command_id or str(uuid.uuid4())
        env["type"] = "command"
        env["command"] = command
        env["parameters"] = parameters or {}
    elif mtype == "response":
        # v1.2 §3.2：response 必填两个时间字段（网关四类共用构造路径）
        env["timestamp_utc_ms"] = int(time.time() * 1000) if synced else None
        env["gateway_uptime_ms"] = int(time.monotonic() * 1000)
        env["command_id"] = command_id or str(uuid.uuid4())
        env["type"] = "response"
        if result is not None:
            env["result"] = result
        if error_code is not None:
            env["error_code"] = error_code
        env["message"] = message or ""
        if applied is not None:
            env["applied"] = applied
    return env


SAMPLE_TELEMETRY_DATA = {
    "sequence": 1001,
    "mcu_uptime_ms": 1234567,
    "sensors": [
        {"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok",
         "values": {"temperature_c": 25.6, "humidity_rh": 62.3}},
        {"sensor_id": "sensor_002", "sensor_type": "BH1750", "status": "ok",
         "values": {"illuminance_lux": 350.5}},
    ],
}


# ---------------------------------------------------------------- 传输层

class TransportResult:
    OK, NO_TRANSPORT, CONNECT_FAIL = "ok", "no_transport", "connect_fail"


def pick_transport(name: str):
    """→ (transport_name, factory) 或 (None, reason)。"""
    if name == "paho":
        try:
            import paho.mqtt.client as mqtt  # noqa: F401
            return "paho", None
        except ImportError:
            return None, ("paho-mqtt 未安装。安装：pip install paho-mqtt "
                          "（本机 pip 代理不可用时见 tests/scripts/README.md）")
    if name == "mqttx-cli":
        if os.path.exists(MQTTX_CLI):
            return "mqttx-cli", None
        return None, f"未找到 MQTTX CLI: {MQTTX_CLI}"
    # auto
    try:
        import paho.mqtt.client  # noqa: F401
        return "paho", None
    except ImportError:
        pass
    if os.path.exists(MQTTX_CLI):
        return "mqttx-cli", None
    return None, ("无可用传输层：paho-mqtt 未安装且未找到 "
                  f"{MQTTX_CLI}。安装 paho-mqtt 后重试。")


class PahoLink:
    """paho-mqtt 连接封装：QoS/retain 矩阵 + LWT。"""

    def __init__(self, host, port, client_id, username, password,
                 lwt_device_id=None, keepalive=30):
        import paho.mqtt.client as mqtt
        self._mqtt = mqtt
        self.cli = mqtt.Client(client_id=client_id,
                               clean_session=True)
        if username:
            self.cli.username_pw_set(username, password)
        if lwt_device_id:
            topic, payload = Pmqtt.build_lwt_offline(
                lwt_device_id, int(time.monotonic() * 1000))
            self.lwt_topic = topic
            self.lwt_payload = json.dumps(payload, separators=(",", ":"))
            self.cli.will_set(self.lwt_topic, self.lwt_payload, qos=1,
                              retain=True)
        self.cli.connect(host, port, keepalive=keepalive)

    def publish(self, topic, obj, mtype):
        qos, retain = Pmqtt.TOPIC_QOS_RETAIN[mtype]
        payload = json.dumps(obj, separators=(",", ":"),
                             ensure_ascii=False)
        info = self.cli.publish(topic, payload, qos=qos, retain=retain)
        try:
            info.wait_for_publish(timeout=5)
        except (RuntimeError, ValueError) as exc:
            raise ConnectionError(f"paho publish 失败: {exc}") from exc
        return info.rc

    def subscribe(self, topic, qos=1, callback=None):
        self.cli.on_message = callback
        self.cli.subscribe(topic, qos=qos)

    def loop_start(self):
        self.cli.loop_start()

    def loop_stop(self):
        self.cli.loop_stop()
        self.cli.disconnect()
        try:
            self.cli.loop_stop()  # 幂等；确保网络线程已收尾
        except Exception:
            pass


class MqttxCliLink:
    """MQTTX CLI 传输（尽力支持）：pub 稳定；sub 依赖 CLI 输出格式。"""

    def __init__(self, host, port, client_id, username, password):
        self.base = [MQTTX_CLI]
        self.host, self.port = host, port
        self.user = ["-u", username] if username else []
        self.pass_ = ["-P", password] if password else []
        self.client_id = client_id

    def publish(self, topic, obj, mtype):
        qos, retain = Pmqtt.TOPIC_QOS_RETAIN[mtype]
        cmd = self.base + ["pub", "-h", self.host, "-p", str(self.port),
                           "-i", self.client_id + "-pub",
                           "-t", topic, "-q", str(qos),
                           ] + self.user + self.pass_ + \
              (["-r"] if retain else []) + \
              ["-m", json.dumps(obj, separators=(",", ":"),
                                ensure_ascii=False)]
        # 注意：不能用 capture_output（PIPE）——Windows 上 mqttx（node）超时
        # 被杀后其孤儿子进程仍握住管道，导致 communicate 永久阻塞。
        # 改用临时文件重定向。
        import tempfile
        fd, out_path = tempfile.mkstemp(prefix="mqttx_pub_")
        os.close(fd)
        with open(out_path, "w", encoding="utf-8") as outf:
            try:
                r = subprocess.run(cmd, stdout=outf, stderr=outf,
                                   stdin=subprocess.DEVNULL,
                                   timeout=15, shell=False)
                return r.returncode
            except subprocess.TimeoutExpired as exc:
                raise ConnectionError(
                    f"mqttx pub 超时（Broker {self.host}:{self.port} "
                    f"不可达或认证失败）"
                ) from exc
            finally:
                try:
                    os.remove(out_path)
                except OSError:
                    pass

    def subscribe(self, topic, qos=1, callback=None):
        cmd = self.base + ["sub", "-h", self.host, "-p", str(self.port),
                           "-i", self.client_id + "-sub",
                           "-t", topic, "-q", str(qos),
                           ] + self.user + self.pass_ + ["--verbose"]
        self._proc = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                                      stderr=subprocess.DEVNULL,
                                      text=True, shell=False)
        import threading
        threading.Thread(target=self._pump, args=(callback,),
                         daemon=True).start()

    def _pump(self, callback):
        for line in self._proc.stdout:
            line = line.rstrip()
            if not callback or not line:
                continue
            # mqttx --verbose 输出形如：[timestamp] topic 'payload'
            if line.startswith("[") and "' " in line:
                payload = line.split("' ", 1)[1]
                try:
                    callback(None, None, payload.rstrip("'"))
                except Exception:
                    pass

    def loop_start(self):
        pass

    def loop_stop(self):
        if getattr(self, "_proc", None):
            self._proc.terminate()
            try:
                self._proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self._proc.kill()


# ---------------------------------------------------------------- 模式

def mode_validate(args) -> int:
    raw = Path(args.message).read_text(encoding="utf-8") \
        if args.message else sys.stdin.read()
    msg = json.loads(raw)
    topic = args.topic
    outcome = Pmqtt.validate_mqtt_message(msg, topic)
    result = {
        "topic": topic,
        "valid": outcome["valid"],
        "errors": outcome["errors"],
        "warnings": outcome["warnings"],
        "label": "SIMULATED",
    }
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0 if outcome["valid"] else 2


def preflight_broker(host: str, port: int, timeout: float = 3.0) -> bool:
    """TCP 层预检 Broker 可达性。

    mqttx pub 连接失败也返回码 0（实测 v1.13.2），返回码不可靠；
    以 socket 直连作为 gateway/attack 的快速失败判据。
    """
    import socket
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


def _connect_or_block(args, gateway_id):
    name, reason = pick_transport(args.transport)
    if name is None:
        print(json.dumps({
            "status": "BLOCKED",
            "reason": reason,
            "label": "SIMULATED",
            "hint": "validate 模式不依赖 Broker，当前可用。",
        }, ensure_ascii=False, indent=2))
        return None, None
    client_id = f"simgateway_{args.device_id}_{uuid.uuid4().hex[:6]}"
    if name == "paho":
        link = PahoLink(args.host, args.port, client_id,
                        args.username, args.password,
                        lwt_device_id=args.device_id,
                        keepalive=args.keepalive)
    else:
        link = MqttxCliLink(args.host, args.port, client_id,
                            args.username, args.password)
    return link, name


def mode_gateway(args) -> int:
    """ESP8266 网关模拟：启动 → retained online → 订阅 command → 处理。"""
    if not preflight_broker(args.host, args.port):
        print(json.dumps({
            "status": "BLOCKED",
            "reason": f"Broker {args.host}:{args.port} TCP 不可达（preflight）",
            "label": "SIMULATED",
            "hint": "先由 Agent 06 部署 EMQX（deploy/emqx/README.md）；"
                    "validate 模式不依赖 Broker。",
        }, ensure_ascii=False, indent=2))
        return 3  # BLOCKED
    link, transport = _connect_or_block(args, args.device_id)
    if link is None:
        return 3  # BLOCKED

    dev = args.device_id
    root = f"{Pmqtt.TOPIC_ROOT}/{dev}"
    cmd_topic = f"{root}/command"
    uart_out = None
    if args.uart_out:
        uart_out = open(args.uart_out, "ab")

    def publish(mtype, obj):
        topic = f"{root}/{mtype}"
        rc = link.publish(topic, obj, mtype)
        print(json.dumps({"pub": mtype, "topic": topic,
                          "message_id": obj.get("message_id"),
                          "rc": rc}, ensure_ascii=False))

    # 1) retained online（§1/§5）；失败即 Broker 不可达 → 快速失败报告
    online = make_envelope(dev, "status", {
        "state": "online", "firmware_version": "sim-1.0.0",
        "wifi_rssi_dbm": -58, "broker_connected": True})
    try:
        publish("status", online)
    except ConnectionError as exc:
        print(json.dumps({
            "status": "BLOCKED",
            "reason": f"Broker {args.host}:{args.port} 不可达：{exc}",
            "label": "SIMULATED",
            "hint": "先由 Agent 06 部署 EMQX（deploy/emqx/README.md），"
                    "或本地临时 Broker 冒烟；validate 模式不依赖 Broker。",
        }, ensure_ascii=False, indent=2))
        return 3  # BLOCKED
    # 2) gateway_started 事件
    publish("event", make_envelope(dev, "event", {
        "event_type": "gateway_started", "severity": "info",
        "message": f"simulator gateway up ({transport})"}))

    def on_command(_client, _userdata, raw):
        try:
            msg = json.loads(raw)
        except json.JSONDecodeError as exc:
            print(json.dumps({"error": "command JSON 非法", "detail": str(exc)},
                             ensure_ascii=False))
            return
        decision = Pcommands.validate_command_request(
            msg, self_device_id=dev)
        print(json.dumps({"rx": "command", "command_id": msg.get("command_id"),
                          "decision": decision.as_dict()}, ensure_ascii=False))
        if not decision.accepted:
            publish("response", make_envelope(
                dev, "response", {}, command_id=msg.get("command_id"),
                result=decision.result, error_code=decision.error_code,
                message=decision.message))
            return
        # 转发 UART COMMAND 帧（§9 映射：ESP→STM32）
        uart_cmd = {"command_id": msg["command_id"],
                    "command": msg["command"],
                    "parameters": msg.get("parameters", {})}
        framed = Pframe.build_frame(Pframe.MSG_COMMAND, uart_cmd,
                                    sequence=int(time.monotonic() * 1000)
                                    & 0xFFFF)
        if uart_out is not None:
            uart_out.write(framed)
            uart_out.flush()
        if args.loopback_response:  # 无真实 STM32 时由模拟器自答（SIMULATED）
            resp_uart = {"command_id": msg["command_id"],
                         "result": "success", "error_code": 0,
                         "message": "simulated device accepted",
                         "applied": msg.get("parameters", {})}
            publish("response", make_envelope(
                dev, "response", {}, command_id=msg["command_id"],
                result="success", error_code=0,
                message="simulated device accepted",
                applied=msg.get("parameters", {})))
            _ = resp_uart

    link.subscribe(cmd_topic, qos=1, callback=on_command)
    link.loop_start()
    print(json.dumps({"gateway": dev, "transport": transport,
                      "subscribed": cmd_topic,
                      "uart_out": args.uart_out or "无（loopback_response 可选）"},
                     ensure_ascii=False))
    seq = 1000
    try:
        while True:
            time.sleep(args.telemetry_ms / 1000.0)
            seq += 1
            data = dict(SAMPLE_TELEMETRY_DATA)
            data["sequence"] = seq
            data["mcu_uptime_ms"] = int(time.monotonic() * 1000)
            publish("telemetry", make_envelope(dev, "telemetry", data))
    except KeyboardInterrupt:
        pass
    finally:
        link.loop_stop()
        if uart_out is not None:
            uart_out.close()
    return 0


def mode_attack(args) -> int:
    """注入 QoS 1 重复/乱序/限频违规流量（Qt 侧幂等/限频测试）。"""
    if not preflight_broker(args.host, args.port):
        print(json.dumps({
            "status": "BLOCKED",
            "reason": f"Broker {args.host}:{args.port} TCP 不可达（preflight）",
            "label": "SIMULATED",
        }, ensure_ascii=False, indent=2))
        return 3  # BLOCKED
    link, transport = _connect_or_block(args, args.device_id)
    if link is None:
        return 3  # BLOCKED
    dev = args.device_id
    root = f"{Pmqtt.TOPIC_ROOT}/{dev}"
    plan = []

    # A. 同一 telemetry message_id 重复 3 次（Qt 必须只处理一次）
    tel = make_envelope(dev, "telemetry", dict(SAMPLE_TELEMETRY_DATA))
    for _ in range(3):
        plan.append(("telemetry", tel))
    # B. sequence 乱序（1002 → 1001）
    t2 = make_envelope(dev, "telemetry",
                       {**SAMPLE_TELEMETRY_DATA, "sequence": 1002})
    t1 = make_envelope(dev, "telemetry",
                       {**SAMPLE_TELEMETRY_DATA, "sequence": 1001})
    plan += [("telemetry", t2), ("telemetry", t1)]
    # C. 限频违规：stm32_heartbeat_lost 5 s 内两条
    e1 = make_envelope(dev, "event", {
        "event_type": "stm32_heartbeat_lost", "severity": "error",
        "message": "lost (rate-limit violation test #1)"})
    e2 = make_envelope(dev, "event", {
        "event_type": "stm32_heartbeat_lost", "severity": "error",
        "message": "lost (rate-limit violation test #2, <60s)"})
    plan += [("event", e1), ("event", e2)]
    # D. schema_version 主版本不同（Qt 须拒绝并记 schema_mismatch）
    bad = make_envelope(dev, "telemetry", dict(SAMPLE_TELEMETRY_DATA))
    bad["schema_version"] = "2.0"
    plan.append(("telemetry", bad))
    # E. device_id 与 Topic 不一致
    mismatch = make_envelope("stm32_999", "telemetry",
                             dict(SAMPLE_TELEMETRY_DATA))
    plan.append(("telemetry", mismatch))

    print(json.dumps({"attack_plan": len(plan), "transport": transport,
                      "target": args.host}, ensure_ascii=False))
    for mtype, obj in plan:
        rc = link.publish(f"{root}/{mtype}", obj, mtype)
        print(json.dumps({"pub": mtype, "message_id": obj.get("message_id"),
                          "rc": rc}, ensure_ascii=False))
        time.sleep(args.gap_ms / 1000.0)
    link.loop_stop()
    print(json.dumps({"done": True,
                      "note": "Qt 侧断言：A 仅 1 条入库；B 按到达序记录；"
                              "C 第 2 条为 ESP 限频违约（Qt 可记录）；"
                              "D/E 必须被拒且记 schema_mismatch/丢弃"},
                     ensure_ascii=False))
    return 0


# ---------------------------------------------------------------- CLI

def main() -> int:
    ap = argparse.ArgumentParser(description="MQTT Simulator (Agent 05)")
    sub = ap.add_subparsers(dest="mode", required=True)

    v = sub.add_parser("validate", help="离线校验一条 MQTT 消息")
    v.add_argument("--message", help="消息 JSON 文件（缺省 stdin）")
    v.add_argument("--topic", required=True)

    def common(p):
        p.add_argument("--host", default="127.0.0.1")
        p.add_argument("--port", type=int, default=1883)
        p.add_argument("--device-id", default="stm32_001")
        p.add_argument("--transport", choices=["auto", "paho", "mqttx-cli"],
                       default="auto")
        p.add_argument("--username", default=os.environ.get("MQTT_USERNAME"))
        p.add_argument("--password", default=os.environ.get("MQTT_PASSWORD"))
        p.add_argument("--keepalive", type=int, default=30)

    g = sub.add_parser("gateway", help="ESP8266 网关模拟（需 Broker）")
    common(g)
    g.add_argument("--telemetry-ms", type=int, default=5000)
    g.add_argument("--uart-out", help="UART COMMAND 帧输出文件（或串口扩展）")
    g.add_argument("--loopback-response", action="store_true",
                   help="无真实 STM32 时自答 success（SIMULATED）")

    a = sub.add_parser("attack", help="注入重复/乱序/限频违规流量（需 Broker）")
    common(a)
    a.add_argument("--gap-ms", type=int, default=200)

    args = ap.parse_args()
    return {"validate": mode_validate, "gateway": mode_gateway,
            "attack": mode_attack}[args.mode](args)


if __name__ == "__main__":
    raise SystemExit(main())
