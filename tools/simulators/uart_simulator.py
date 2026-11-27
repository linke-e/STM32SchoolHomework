# -*- coding: utf-8 -*-
"""UART Simulator — STM32↔ESP8266 UART 链路模拟器（Agent 05 测试资产）。

依据：UART_PROTOCOL.md v1.1（帧格式/CRC/payload schema/命令白名单）。

模式：
  decode   — 读取字节流（文件/stdin/串口）→ 参考解析器 → 事件与计数器报告
  send     — 按规格构造合法帧写入目标（串口/文件/stdout），可周期发送遥测/心跳
  attack   — 重放 TV-FRAME 向量字节流（分片/粘连/噪声/坏 CRC/坏长度/坏
             version/未知类型/超时），用于驱动 Agent 01/02 解析器开发期测试
  respond  — 模拟 STM32 命令响应行为（set_sampling_interval → RESPONSE success
             + applied；未知命令 → rejected/1001；get_device_info/get_sensor_status
             → 对应 payload），供 ESP8266 侧开发联调

输出模式（--port / --out / stdout）：
  --port COM3  使用 pyserial 打开串口（115200 8N1）
  --out FILE   写入文件
  缺省         stdout（hex 报告）或 stdin（decode）

示例：
  python uart_simulator.py decode --hex "AA 55 01 01 00 E9 03 19 00 ..."
  python uart_simulator.py attack --vector TV-FRAME-013
  python uart_simulator.py respond --port COM3 --device-id stm32_001
"""

import argparse
import json
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "simulators"))

from protocol import frame as Pframe          # noqa: E402
from protocol import payloads as Ppayloads    # noqa: E402
from protocol import commands as Pcommands    # noqa: E402

VECTORS = REPO_ROOT / "tests" / "vectors" / "TV-FRAME" / "tv-frame.json"


# ---------------------------------------------------------------- 传输层

class Sink:
    """字节输出目标：串口/文件/stdout。"""

    def __init__(self, port: str = None, out: str = None, baud: int = 115200):
        self.mode = "stdout"
        self._ser = None
        self._file = None
        if port:
            import serial  # pyserial 3.5
            self._ser = serial.Serial(port=port, baudrate=baud, bytesize=8,
                                      parity="N", stopbits=1, timeout=0.1)
            self.mode = "serial"
        elif out:
            self._file = open(out, "wb")
            self.mode = "file"

    def write(self, data: bytes) -> int:
        if self._ser is not None:
            return self._ser.write(data)
        if self._file is not None:
            self._file.write(data)
            self._file.flush()
            return len(data)
        sys.stdout.write(data.hex(" ") + "\n")
        return len(data)

    def read(self, n: int = 256) -> bytes:
        if self._ser is not None:
            return self._ser.read(n) or b""
        return b""

    def close(self):
        if self._ser is not None:
            self._ser.close()
        if self._file is not None:
            self._file.close()


class Source:
    """字节输入来源：串口/文件/stdin/内联 hex。"""

    def __init__(self, port: str = None, inp: str = None, baud: int = 115200):
        self._ser = None
        self._file = None
        if port:
            import serial
            self._ser = serial.Serial(port=port, baudrate=baud, bytesize=8,
                                      parity="N", stopbits=1, timeout=0.1)
        elif inp:
            self._file = open(inp, "rb")

    def read(self, n: int = 256) -> bytes:
        if self._ser is not None:
            return self._ser.read(n) or b""
        if self._file is not None:
            return self._file.read(n)
        data = sys.stdin.buffer.read(n)
        return data or b""


# ---------------------------------------------------------------- 帧构造

SAMPLE_TELEMETRY = {
    "device_id": "stm32_001",
    "sequence": 1001,
    "uptime_ms": 1234567,
    "sensors": [
        {"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok",
         "values": {"temperature_c": 25.6, "humidity_rh": 62.3}},
        {"sensor_id": "sensor_002", "sensor_type": "BH1750", "status": "ok",
         "values": {"illuminance_lux": 350.5}},
    ],
}

DEVICE_INFO = {
    "device_id": "stm32_001",
    "device_model": "STM32F103C8T6",
    "firmware_version": "1.0.0",
    "protocol_version": "1.0",
    "capabilities": {
        "sampling_interval_min_ms": 2000,
        "sampling_interval_max_ms": 3600000,
        "sampling_interval_default_ms": 5000,
    },
    "sensors": [
        {"sensor_id": "sensor_001", "sensor_type": "DHT22"},
        {"sensor_id": "sensor_002", "sensor_type": "BH1750"},
    ],
}

SENSOR_STATUS_OK = {
    "device_id": "stm32_001",
    "uptime_ms": 1234567,
    "sensors": [
        {"sensor_id": "sensor_001", "sensor_type": "DHT22",
         "status": "ok", "error_code": 0},
        {"sensor_id": "sensor_002", "sensor_type": "BH1750",
         "status": "ok", "error_code": 0},
    ],
}


def build_from_spec(spec: dict) -> bytes:
    """spec: {message_type, payload_obj|payload_json, sequence, flags, version}"""
    payload = (spec["payload_json"].encode("utf-8")
               if "payload_json" in spec
               else json.dumps(spec["payload_obj"], separators=(",", ":"),
                               ensure_ascii=False).encode("utf-8"))
    return Pframe.build_frame(int(spec["message_type"], 16), payload,
                              sequence=int(spec.get("sequence", 0)),
                              flags=int(spec.get("flags", 0)),
                              version=int(spec.get("version", 1)))


# ---------------------------------------------------------------- 模式实现

def mode_decode(args) -> int:
    src = Source(port=args.port, inp=args.infile)
    parser = Pframe.UartFrameParser()
    t0 = time.monotonic() * 1000.0
    if args.hex:
        data = bytes.fromhex("".join(args.hex.split()))
        events = parser.feed(data, 0)
        report_events(events, parser)
        return 0
    total = 0
    while True:
        chunk = src.read(args.chunk)
        if not chunk:
            break
        now = time.monotonic() * 1000.0 - t0
        events = parser.feed(chunk, now)
        total += len(chunk)
        report_events(events, parser)
    print(f"-- 总字节 {total}, 计数器 {parser.counters.as_dict()}")
    return 0


def report_events(events, parser) -> None:
    for e in events:
        line = {"event": e.kind, "detail": e.detail}
        if e.frame is not None:
            line["frame"] = e.frame.summary()
            try:
                line["payload"] = json.loads(e.frame.payload_text)
            except Exception:
                line["payload_text"] = e.frame.payload_text
        print(json.dumps(line, ensure_ascii=False))


def mode_send(args) -> int:
    sink = Sink(port=args.port, out=args.out, baud=args.baud)
    interval_ms = args.interval_ms
    seq_frame = args.sequence
    seq_payload = 1000
    try:
        while True:
            tel = dict(SAMPLE_TELEMETRY)
            seq_payload += 1
            tel["sequence"] = seq_payload
            data = build_from_spec({"message_type": "0x01",
                                    "payload_obj": tel,
                                    "sequence": seq_frame})
            n = sink.write(data)
            print(f"-- TELEMETRY seq={seq_payload} frame_seq={seq_frame & 0xFFFF} "
                  f"({len(data)} B -> {sink.mode})", file=sys.stderr)
            seq_frame += 1
            hb = build_from_spec({"message_type": "0x03",
                                  "payload_obj": {"device_id": args.device_id,
                                                  "uptime_ms": uptime_ms()},
                                  "sequence": seq_frame})
            sink.write(hb)
            seq_frame += 1
            if not args.loop:
                break
            time.sleep(interval_ms / 1000.0)
    except KeyboardInterrupt:
        pass
    finally:
        sink.close()
    return 0


def mode_attack(args) -> int:
    """重放 TV-FRAME 向量流（时间戳→真实延迟可选）。"""
    vf = json.loads(VECTORS.read_text(encoding="utf-8"))
    vec = next((v for v in vf["vectors"] if v["id"] == args.vector), None)
    if vec is None:
        print(f"未找到向量 {args.vector}", file=sys.stderr)
        return 2
    frames = build_vector_frames(vf, vec)
    sink = Sink(port=args.port, out=args.out, baud=args.baud)
    try:
        for at_ms, chunk in build_stream(vec, frames):
            if args.realtime and at_ms > 0:
                time.sleep(min(at_ms, 200) / 1000.0)  # 超时向量截断到 200 ms
            sink.write(chunk)
            print(f"-- feed {len(chunk)} B @ {at_ms:.1f} ms", file=sys.stderr)
    finally:
        sink.close()
    return 0


def build_vector_frames(vf: dict, vec: dict) -> dict:
    """解析 reuse_build + build，构造命名帧字节。"""
    frames: dict = {}
    for ref in (vec["input"].get("reuse_build") or "").split():
        source_id = ref.split("/", 1)[0]
        name = ref.split("/", 1)[1] if "/" in ref else ref
        if name in frames:
            continue
        for v in vf["vectors"]:
            if v["id"] == source_id and "build" in v.get("input", {}):
                for n, s in v["input"]["build"].items():
                    frames.setdefault(n, build_from_spec_dict(s))
    for n, s in (vec["input"].get("build") or {}).items():
        frames[n] = build_from_spec_dict(s)
    return frames


def build_from_spec_dict(spec: dict) -> bytes:
    if "payload_json_file" in spec:
        doc = json.loads((REPO_ROOT / spec["payload_json_file"])
                         .read_text(encoding="utf-8"))
        payload = doc["payload"].encode("utf-8")
    elif "payload_fill_byte" in spec:
        payload = bytes([int(spec["payload_fill_byte"], 16)]
                        ) * int(spec["payload_length"])
    else:
        payload = spec.get("payload_json", "").encode("utf-8")
    mtype = int(spec["message_type"], 16)
    seq = int(spec.get("sequence", 0))
    ver = int(spec.get("version", 1))
    flags = int(spec.get("flags", 0))
    header = bytes((ver, mtype, flags, seq & 0xFF, (seq >> 8) & 0xFF,
                    len(payload) & 0xFF, (len(payload) >> 8) & 0xFF))
    body = header + payload
    if spec.get("crc_deliberately_corrupt"):
        crc = bytes(int(b, 16) for b in spec["crc_bytes_lsb_first"])
    else:
        from protocol.crc import crc16_modbus_bytes
        crc = crc16_modbus_bytes(body)
    return Pframe.SOF + body + crc


def build_stream(vec: dict, frames: dict):
    """把向量 stream 编译为 (at_ms, bytes) 列表。"""
    out = []
    for op in vec["input"].get("stream", []):
        kind = op["op"]
        at = float(op.get("at_ms", 0))
        if kind == "feed":
            out.append((at, bytes.fromhex("".join(op["hex"].split()))))
        elif kind == "feed_ref":
            data = frames[op["frame"].split("/", 1)[1]
                          if "/" in op["frame"] else op["frame"]]
            s, e = op.get("chunk", [0, -1])
            out.append((at, data[s:] if e == -1 else data[s:e]))
        elif kind == "feed_glued":
            blob = b"".join(frames[f.split("/", 1)[1] if "/" in f else f]
                            for f in op["frames"])
            out.append((at, blob))
        elif kind == "feed_bytewise":
            data = frames[op["frame"].split("/", 1)[1]
                          if "/" in op["frame"] else op["frame"]]
            t = float(op.get("start_at_ms", 0))
            step = float(op.get("ms_per_byte", 0))
            for i in range(len(data)):
                out.append((t + i * step, data[i:i + 1]))
        else:
            print(f"-- op {kind} 在 attack 模式不支持（ring 系列仅参考解析器）",
                  file=sys.stderr)
    return out


def mode_respond(args) -> int:
    """模拟 STM32 命令处理行为（UART_PROTOCOL §4.4/§4.5/§7）。

    输入应为 UART 帧（串口来自真实 ESP，文件来自 send/attack 模式产物）。
    --wrap-json：将裸 JSON 命令文件包装为 COMMAND 帧再处理（离线联调用）。
    """
    src = Source(port=args.port, inp=args.infile)
    sink = Sink(port=args.port, out=args.out, baud=args.baud)
    parser = Pframe.UartFrameParser()
    applied_interval = {"interval_ms": 5000}
    t0 = time.monotonic() * 1000.0
    print(f"-- respond 模式启动（device_id={args.device_id}, "
          f"{'串口 ' + args.port if args.port else 'stdin → stdout/文件'}）",
          file=sys.stderr)
    if args.wrap_json:
        raw = src.read(1 << 20)
        cmd = json.loads(raw.decode("utf-8"))
        framed = Pframe.build_frame(0x10, cmd, sequence=1)
        print(f"-- --wrap-json: 已将裸 JSON 包装为 COMMAND 帧 "
              f"({len(framed)} B)", file=sys.stderr)
        events = parser.feed(framed, 0)
        _process_respond_events(events, parser, sink, applied_interval,
                                args.device_id)
        sink.close()
        return 0
    while True:
        chunk = src.read(args.chunk)
        if not chunk:
            if src._ser is None:
                break  # stdin EOF
            continue
        events = parser.feed(chunk, time.monotonic() * 1000.0 - t0)
        _process_respond_events(events, parser, sink, applied_interval,
                                args.device_id)
    sink.close()
    return 0


def _process_respond_events(events, parser, sink, applied_interval,
                            device_id: str) -> None:
    """处理解析事件：COMMAND 帧 → RESPONSE 帧写回。"""
    for e in events:
        if e.kind != Pframe.EV_FRAME or e.frame is None:
            print(json.dumps({"event": e.kind, "detail": e.detail},
                             ensure_ascii=False))
            continue
        if e.frame.message_type != Pframe.MSG_COMMAND:
            print(json.dumps({"event": "ignored_frame",
                              "detail": f"非 COMMAND 类型 "
                                        f"0x{e.frame.message_type:02X}"},
                             ensure_ascii=False))
            continue
        cmd = json.loads(e.frame.payload_text)
        resp = handle_command(cmd, applied_interval, device_id)
        data = Pframe.build_frame(Pframe.MSG_RESPONSE, resp,
                                  sequence=(e.frame.sequence + 1) & 0xFFFF)
        sink.write(data)
        print(json.dumps({"command": cmd, "response": resp},
                         ensure_ascii=False))


def handle_command(cmd: dict, applied_interval: dict, self_device_id: str) -> dict:
    """按命令白名单生成 RESPONSE payload（UART §4.4/§4.5；MQTT §8 同一注册表）。

    UART COMMAND payload 无 device_id（§4.4）——device 闸门在 ESP 转发前
    完成（MQTT §8），STM32 侧只做内容校验（validate_uart_command）。
    """
    decision = Pcommands.validate_uart_command(cmd)
    if not decision.accepted:
        return {"command_id": cmd.get("command_id", ""),
                "result": decision.result,
                "error_code": decision.error_code,
                "message": decision.message}
    command = cmd["command"]
    if command == "set_sampling_interval":
        applied_interval["interval_ms"] = cmd["parameters"]["interval_ms"]
        return {"command_id": cmd["command_id"], "result": "success",
                "error_code": 0, "message": "sampling interval updated",
                "applied": dict(applied_interval)}
    if command == "get_device_info":
        return {"command_id": cmd["command_id"], "result": "success",
                "error_code": 0, "message": "device info",
                "applied": DEVICE_INFO}
    if command == "get_sensor_status":
        SENSOR_STATUS_OK["uptime_ms"] = uptime_ms()
        return {"command_id": cmd["command_id"], "result": "success",
                "error_code": 0, "message": "sensor status",
                "applied": SENSOR_STATUS_OK}
    return {"command_id": cmd.get("command_id", ""), "result": "rejected",
            "error_code": 1001, "message": "unknown command"}


def uptime_ms() -> int:
    return int(time.monotonic() * 1000)


# ---------------------------------------------------------------- CLI

def main() -> int:
    ap = argparse.ArgumentParser(description="UART Simulator (Agent 05)")
    sub = ap.add_subparsers(dest="mode", required=True)

    d = sub.add_parser("decode", help="解码字节流并报告事件/计数器")
    d.add_argument("--port", help="串口号（如 COM3）")
    d.add_argument("--infile", help="输入文件（缺省 stdin）")
    d.add_argument("--hex", help="内联 hex（空格可选）")
    d.add_argument("--chunk", type=int, default=256)
    d.add_argument("--baud", type=int, default=115200)

    s = sub.add_parser("send", help="周期发送合法遥测/心跳帧")
    s.add_argument("--port"); s.add_argument("--out")
    s.add_argument("--baud", type=int, default=115200)
    s.add_argument("--loop", action="store_true")
    s.add_argument("--interval-ms", type=int, default=5000)
    s.add_argument("--sequence", type=int, default=0)
    s.add_argument("--device-id", default="stm32_001")

    a = sub.add_parser("attack", help="重放 TV-FRAME 向量字节流")
    a.add_argument("--vector", required=True, help="如 TV-FRAME-007")
    a.add_argument("--port"); a.add_argument("--out")
    a.add_argument("--baud", type=int, default=115200)
    a.add_argument("--realtime", action="store_true",
                   help="按向量时间戳实际延迟（超时段截断至 200 ms）")

    r = sub.add_parser("respond", help="模拟 STM32 命令响应行为")
    r.add_argument("--port"); r.add_argument("--out"); r.add_argument("--infile")
    r.add_argument("--baud", type=int, default=115200)
    r.add_argument("--chunk", type=int, default=256)
    r.add_argument("--device-id", default="stm32_001")
    r.add_argument("--wrap-json", action="store_true",
                   help="输入为裸 JSON 命令（包装为 COMMAND 帧后处理）")

    args = ap.parse_args()
    return {"decode": mode_decode, "send": mode_send,
            "attack": mode_attack, "respond": mode_respond}[args.mode](args)


if __name__ == "__main__":
    raise SystemExit(main())
