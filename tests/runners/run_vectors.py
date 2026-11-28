# -*- coding: utf-8 -*-
"""TV-* 测试向量执行器（Agent 05 / M0 Gate O1；v1.2 判据，REVIEW_T05-001 CR-05）。

用法：
    python -I -B tests/runners/run_vectors.py                  # 全部域
    python -I -B tests/runners/run_vectors.py --domain TV-CRC  # 单域
    python -I -B tests/runners/run_vectors.py --impl product   # TV-DB 用产品迁移（缺省 fixture）

    -I  隔离模式（不注入用户 site-packages）；-B 不写 __pycache__（OD-12：
    避免向仓库写入字节码；.gitignore 维护属 Agent 00）

输出：
    <out>/report.json  机器可读
    <out>/report.md    人类可读
状态词汇（AGENTS.md 强制）：PASS / FAIL / NOT_RUN / BLOCKED / NOT_APPLICABLE
本执行器对 tools/simulators/protocol/ 参考实现（test oracle）运行向量；
对产品实现（Agent 01/02/03）的测试由各自模块复用同一向量集。
"""

import argparse
import json
import os
import platform
import re
import shutil
import sqlite3
import sys
import tempfile
import time
import traceback
from datetime import datetime, timezone
from pathlib import Path
from typing import Optional

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "simulators"))

from protocol import crc as Pcrc                       # noqa: E402
from protocol import frame as Pframe                   # noqa: E402
from protocol import payloads as Ppayloads             # noqa: E402
from protocol import mqtt as Pmqtt                     # noqa: E402
from protocol import commands as Pcommands             # noqa: E402

VECTORS_DIR = REPO_ROOT / "tests" / "vectors"
REPORTS_DIR = REPO_ROOT / "tests" / "reports"
PAYLOAD512 = REPO_ROOT / "tests" / "vectors" / "TV-CRC" / "payload_512.json"
FIXTURE_001 = REPO_ROOT / "tests" / "db_fixture" / "migration_001_reference.sql"

DOMAIN_FILES = {
    "TV-CRC": "TV-CRC/tv-crc.json",
    "TV-FRAME": "TV-FRAME/tv-frame.json",
    "TV-PAYLOAD": "TV-PAYLOAD/tv-payload.json",
    "TV-MQTT": "TV-MQTT/tv-mqtt.json",
    "TV-CMD": "TV-CMD/tv-cmd.json",
    "TV-DB": "TV-DB/tv-db.json",
}


# ---------------------------------------------------------------- 工具

def _hex(s: str) -> bytes:
    return bytes.fromhex(re.sub(r"[^0-9a-fA-F]", "", s))


class VectorFailure(AssertionError):
    pass


def check(cond: bool, msg: str) -> None:
    if not cond:
        raise VectorFailure(msg)


class FrameRegistry:
    """跨向量共享的命名帧仓库（reuse_build 引用）。"""

    def __init__(self):
        self.frames: dict = {}

    def build(self, name: str, spec: dict) -> bytes:
        payload: bytes
        if "payload_json_file" in spec:
            doc = json.loads(PAYLOAD512.read_text(encoding="utf-8"))
            payload = doc["payload"].encode("utf-8")
        elif "payload_fill_byte" in spec:
            payload = bytes([int(spec["payload_fill_byte"], 16)]
                            ) * int(spec["payload_length"])
        else:
            payload = spec.get("payload_json", "").encode("utf-8")
        if "payload_length" in spec:
            check(len(payload) == int(spec["payload_length"]),
                  f"帧 {name}: payload 实际长度 {len(payload)} ≠ 向量声明 "
                  f"{spec['payload_length']}（向量文件缺陷）")
        version = int(spec.get("version", 1))
        seq = int(spec.get("sequence", 0))
        flags = int(spec.get("flags", 0))
        mtype = int(spec["message_type"], 16)
        header = bytes((version, mtype, flags,
                        seq & 0xFF, (seq >> 8) & 0xFF,
                        len(payload) & 0xFF, (len(payload) >> 8) & 0xFF))
        body = header + payload
        calc = Pcrc.crc16_modbus(body)
        crc_bytes = bytes((calc & 0xFF, (calc >> 8) & 0xFF))
        if "crc_bytes_lsb_first" in spec:
            declared = bytes(int(b, 16) for b in spec["crc_bytes_lsb_first"])
            if spec.get("crc_deliberately_corrupt"):
                # 坏 CRC 向量：声明的 CRC 是有意损坏值，仅断言确实不同
                check(declared != crc_bytes,
                      f"帧 {name}: 声明为故意损坏的 CRC 却与计算值相同")
                crc_bytes = declared
            else:
                check(declared == crc_bytes,
                      f"帧 {name}: 构造 CRC {crc_bytes.hex()} ≠ 向量声明 "
                      f"{declared.hex()}（向量文件缺陷或参考 CRC 漂移）")
        data = Pframe.SOF + body + crc_bytes
        self.frames[name] = data
        return data

    def resolve(self, ref: str) -> bytes:
        """引用格式：TV-XXX-NNN/frame_name（跨向量）或 frame_name（本向量）。"""
        if "/" in ref:
            ref = ref.split("/", 1)[1]
        check(ref in self.frames, f"引用的帧未构造: {ref}")
        return self.frames[ref]


# ---------------------------------------------------------------- TV-CRC

def exec_crc(vec: dict, ctx: dict):
    inp, exp = vec["input"], vec["expected"]
    vid = vec["id"]
    if vid == "TV-CRC-001":
        data = inp["data_ascii"].encode("ascii")
        a, b = Pcrc.crc16_modbus_bitwise(data), Pcrc.crc16_modbus_table(data)
        check(a == b, f"双实现不一致: {a:#06x} vs {b:#06x}")
        check(a == int(exp["crc"], 16),
              f"验签失败: got {a:#06x}, expect {exp['crc']}")
        return {"crc_bitwise": hex(a), "crc_table": hex(b)}
    if vid in ("TV-CRC-002", "TV-CRC-003", "TV-CRC-004"):
        data = _hex(inp["data_hex"])
        a, b = Pcrc.crc16_modbus_bitwise(data), Pcrc.crc16_modbus_table(data)
        check(a == b, "双实现不一致")
        check(a == int(exp["crc"], 16), f"got {a:#06x} expect {exp['crc']}")
        return {"crc": hex(a)}
    if vid == "TV-CRC-005":
        frame = _hex(inp["frame_hex"])
        plen = frame[7] | (frame[8] << 8)
        body = frame[2:9 + plen]
        crc_field = frame[9 + plen] | (frame[10 + plen] << 8)
        calc = Pcrc.crc16_modbus(body)
        check(calc == crc_field, f"帧内 CRC 字段 {crc_field:#06x} ≠ 计算 {calc:#06x}")
        check(calc == int(exp["crc_over_version_to_payload"], 16),
              f"计算范围 CRC {calc:#06x} ≠ 预期 {exp['crc_over_version_to_payload']}")
        with_sof = Pcrc.crc16_modbus(frame[0:9 + plen])
        check(with_sof == int(exp["crc_if_sof_wrongly_included"], 16),
              "含 SOF 的错误范围值不符")
        check(with_sof != crc_field, "含 SOF 计算竟与正确值相同？")
        with_crcfield = Pcrc.crc16_modbus(frame[2:])
        check(with_crcfield == int(exp["crc_if_crc_field_wrongly_included"], 16),
              "含 CRC 字段的错误范围值不符")
        check(with_crcfield != crc_field, "含 CRC 字段计算竟与正确值相同？")
        return {"crc": hex(calc), "crc_if_sof_included": hex(with_sof),
                "crc_if_crcfield_included": hex(with_crcfield)}
    if vid == "TV-CRC-006":
        v = int(inp["crc_value"], 16)
        wire = bytes([v & 0xFF, (v >> 8) & 0xFF])
        expect = bytes([int(exp["first_byte_on_wire"], 16),
                        int(exp["second_byte_on_wire"], 16)])
        check(wire == expect, f"LSB 在前序列 {wire.hex()} ≠ {expect.hex()}")
        return {"wire_order": "LSB,MSB"}
    if vid == "TV-CRC-007":
        x, data = 1, bytearray()
        for _ in range(512):
            data.append(x % 256)
            x = (13 * x + 7) % 251
        a, b = Pcrc.crc16_modbus_bitwise(data), Pcrc.crc16_modbus_table(data)
        check(a == b, f"512B 序列双实现不一致: {a:#06x} vs {b:#06x}")
        return {"lcg_len": len(data), "crc": hex(a)}
    if vid == "TV-CRC-008":
        doc = json.loads(PAYLOAD512.read_text(encoding="utf-8"))
        payload = doc["payload"].encode("utf-8")
        check(len(payload) == 512, f"payload {len(payload)} ≠ 512（字面值文件缺陷）")
        frame = Pframe.build_frame(0x01, payload, sequence=0)
        check(len(frame) == int(exp["total_frame_length"]),
              f"总帧长 {len(frame)} ≠ {exp['total_frame_length']}")
        declared = bytes(int(b, 16) for b in inp["crc_bytes_lsb_first"])
        check(frame[-2:] == declared, f"帧内 CRC {frame[-2:].hex()} ≠ 声明 {declared.hex()}")
        parser = Pframe.UartFrameParser()
        events = parser.feed(frame, 0)
        kinds = [e.kind for e in events]
        check(kinds == ["frame"], f"事件 {kinds} ≠ ['frame']")
        check(all(v == 0 for v in parser.counters.as_dict().values()),
              "计数器非零")
        return {"frame_len": len(frame), "decoded": 1}
    raise VectorFailure(f"未实现的 TV-CRC 向量 {vid}")


# ---------------------------------------------------------------- TV-FRAME

def exec_frame(vec: dict, ctx: dict):
    reg: FrameRegistry = ctx["frames"]
    inp = vec.get("input", {})
    exp = vec["expected"]

    for ref in (inp.get("reuse_build") or "").split():
        ref_name = ref.split("/", 1)[1] if "/" in ref else ref
        if ref_name not in reg.frames:
            source = ref.split("/", 1)[0]
            vf = json.loads((VECTORS_DIR / DOMAIN_FILES["TV-FRAME"]
                             ).read_text(encoding="utf-8"))
            for v in vf["vectors"]:
                if v["id"] == source and "build" in v.get("input", {}):
                    for n, s in v["input"]["build"].items():
                        if n not in reg.frames:
                            reg.build(n, s)
        check(ref_name in reg.frames, f"reuse_build 解析失败: {ref}")

    for name, spec in (inp.get("build") or {}).items():
        reg.build(name, spec)

    # 多相位向量（TV-FRAME-024：洪泛后由字节间超时恢复）
    if "first_feed" in exp:
        return _exec_frame_multiphase(inp, exp, reg)

    parser_cfg = inp.get("parser_config", {})
    parser = Pframe.UartFrameParser(
        validate_payload_json=parser_cfg.get("validate_payload_json", True))
    events = []
    ring = None
    if "ring" in inp:
        ring = Pframe.RxRing(capacity=int(inp["ring"]["capacity"]))

    for op in inp.get("stream", []):
        kind = op["op"]
        at = float(op.get("at_ms", 0))
        if kind == "feed":
            chunk = _hex(op["hex"]) * int(op.get("repeat", 1))
            events += parser.feed(chunk, at)
        elif kind == "feed_ref":
            data = reg.resolve(op["frame"])
            s, e = op.get("chunk", [0, -1])
            chunk = data[s:] if e == -1 else data[s:e]
            events += parser.feed(chunk, at)
        elif kind == "feed_spliced":
            # 构造 RX overrun 形态：整帧去掉 [cut0, cut1) 区间字节后喂入
            data = reg.resolve(op["frame"])
            c0, c1 = op["cut"]
            events += parser.feed(data[:c0] + data[c1:], at)
        elif kind == "feed_glued":
            blob = b"".join(reg.resolve(f) for f in op["frames"])
            events += parser.feed(blob, at)
        elif kind == "feed_bytewise":
            data = reg.resolve(op["frame"])
            t = float(op.get("start_at_ms", 0))
            step = float(op.get("ms_per_byte", 0))
            for i in range(len(data)):
                events += parser.feed(bytes([data[i]]), t + i * step)
        elif kind == "ring_push":
            chunk = _hex(op["hex"]) * int(op.get("repeat", 1))
            ring.push(chunk)
        elif kind == "ring_push_ref":
            ring.push(reg.resolve(op["frame"]))
        elif kind == "ring_drain":
            events += ring.drain_to(parser, at)
        else:
            raise VectorFailure(f"未知 stream op: {kind}")

    kinds = [e.kind for e in events]
    check(kinds == exp["events"],
          f"事件序列 {kinds} ≠ 预期 {exp['events']}；详情："
          f"{[e.as_dict() for e in events]}")
    got_frames = [{"message_type": e.frame.message_type,
                   "sequence": e.frame.sequence}
                  for e in events if e.kind == Pframe.EV_FRAME]
    check(got_frames == exp.get("frames", []),
          f"帧摘要 {got_frames} ≠ 预期 {exp.get('frames', [])}")
    got_counters = parser.counters.as_dict()
    check(got_counters == exp["counters"],
          f"计数器 {got_counters} ≠ 预期 {exp['counters']}")
    if "ring_overflow_events" in exp:
        check(ring.overflow_events == exp["ring_overflow_events"],
              f"ring 溢出事件 {ring.overflow_events} ≠ {exp['ring_overflow_events']}")
        check(ring.lost_bytes == exp["ring_lost_bytes"],
              f"ring 丢字节 {ring.lost_bytes} ≠ {exp['ring_lost_bytes']}")
    return {"events": kinds, "frames": got_frames, "counters": got_counters}


def _exec_frame_multiphase(inp: dict, exp: dict, reg) -> dict:
    """TV-FRAME-024：两相位（洪泛+真实帧 @t=0 → 新帧 @t=60000）。

    已知局限（ADR-0003/UART §2.3）：回扫在周期性 AA 55 洪泛后会吞掉紧邻的
    真实帧，由 100 ms 字节间超时恢复（多丢 1 帧）。length_error 次数依赖
    实现细节（参考值 37），按审查要求如实记录、不作硬断言。"""
    parser = Pframe.UartFrameParser()

    def run_stream(stream):
        evs = []
        for op in stream:
            at = float(op.get("at_ms", 0))
            if op["op"] == "feed":
                evs += parser.feed(_hex(op["hex"]) * int(op.get("repeat", 1)), at)
            elif op["op"] == "feed_ref":
                data = reg.resolve(op["frame"])
                s, e = op.get("chunk", [0, -1])
                evs += parser.feed(data[s:] if e == -1 else data[s:e], at)
            else:
                raise VectorFailure(f"多相位不支持 op {op['op']}")
        return evs

    first = run_stream(inp["first_stream"])
    first_kinds = [e.kind for e in first]
    fe = exp["first_feed"]
    if fe.get("no_frame"):
        check(Pframe.EV_FRAME not in first_kinds,
              f"首次 feed 不应解出任何帧，实际 {first_kinds}")
    for counter in ("crc_errors", "unknown_type", "buffer_overflow"):
        if counter in fe:
            check(parser.counters.as_dict()[counter] == fe[counter],
                  f"{counter}={parser.counters.as_dict()[counter]} ≠ {fe[counter]}")
    length_errors = parser.counters.as_dict()["length_errors"]
    if fe.get("length_errors_recorded_only"):
        check(length_errors >= 1,
              f"洪泛应产生 length_error（实际 {length_errors}）")

    second = run_stream(inp["second_stream"])
    se = exp["second_feed"]
    second_kinds = [e.kind for e in second]
    check(second_kinds == se["events"],
          f"第二相位事件 {second_kinds} ≠ {se['events']}")
    second_frames = [{"message_type": e.frame.message_type,
                      "sequence": e.frame.sequence}
                     for e in second if e.kind == Pframe.EV_FRAME]
    check(second_frames == se.get("frames", []),
          f"第二相位帧 {second_frames} ≠ {se.get('frames', [])}")
    total = parser.counters.as_dict()
    check(total["dropped_frames"] == se["dropped_frames_total"],
          f"dropped_frames={total['dropped_frames']} ≠ {se['dropped_frames_total']}")
    return {"first_events": {"frame": 0, "length_errors": length_errors,
                             "reference_length_errors":
                                 fe.get("length_errors_reference")},
            "second_events": second_kinds,
            "counters_total": total}


# ---------------------------------------------------------------- TV-PAYLOAD

def exec_payload(vec: dict, ctx: dict):
    inp, exp = vec["input"], vec["expected"]

    def _outcome_for(case_or_inp):
        """layer=frame（缺省，含 512 B/UTF-8 字节层校验）或 mqtt_data
        （MQTT data 对象层——无 512 B 上限，元素规则两路径共用）。"""
        if case_or_inp.get("layer") == "mqtt_data":
            obj = json.loads(case_or_inp["data_json"])
            return Ppayloads.validate_telemetry_data_mqtt(obj)
        mtype = int(case_or_inp["message_type"], 16)
        if "payload_bytes_hex" in case_or_inp:
            payload = _hex(case_or_inp["payload_bytes_hex"])
        else:
            payload = case_or_inp["payload_json"].encode("utf-8")
        return Ppayloads.validate_frame_payload(mtype, payload)

    if "cases" in inp:
        results = []
        for case in inp["cases"]:
            outcome = _outcome_for(case)
            want = case["expected"]["valid"]
            check(outcome["valid"] == want,
                  f"用例 {case.get('name', '?')}: valid={outcome['valid']} "
                  f"≠ {want}；errors={outcome['errors'][:3]}")
            for sub in case["expected"].get("error_must_include", []):
                check(sub in " | ".join(outcome["errors"]),
                      f"用例 {case.get('name', '?')} 错误集合缺少 '{sub}'")
            results.append({"case": case.get("name", "?"),
                            "valid": outcome["valid"]})
        return {"cases": results}
    outcome = _outcome_for(inp)
    if exp["valid"]:
        check(outcome["valid"], f"应合法却失败: {outcome['errors']}")
    else:
        check(not outcome["valid"], f"应失败却合法: {outcome}")
    for sub in exp.get("error_must_include", []):
        joined = " | ".join(outcome["errors"])
        check(sub in joined, f"错误集合缺少子串 '{sub}'；实际: {outcome['errors']}")
    for sub in exp.get("warning_must_include", []):
        joined = " | ".join(outcome["warnings"])
        check(sub in joined, f"告警集合缺少子串 '{sub}'；实际: {outcome['warnings']}")
    return {"valid": outcome["valid"],
            "errors": outcome["errors"], "warnings": outcome["warnings"]}


# ---------------------------------------------------------------- TV-MQTT

def _check_msg_expectation(outcome, exp, label):
    if exp["valid"]:
        check(outcome["valid"], f"{label}: 应合法却失败: {outcome['errors']}")
    else:
        check(not outcome["valid"], f"{label}: 应失败却合法: {outcome}")
        for sub in exp.get("error_must_include", []):
            check(sub in " | ".join(outcome["errors"]),
                  f"{label}: 错误集合缺少 '{sub}': {outcome['errors'][:4]}")
    if exp.get("schema_mismatch"):
        check("schema_mismatch" in " | ".join(outcome["errors"]),
              f"{label}: 必须伴随 schema_mismatch 记录义务: {outcome['errors']}")


def exec_mqtt(vec: dict, ctx: dict):
    inp, exp, vid = vec["input"], vec["expected"], vec["id"]

    if vid == "TV-MQTT-037":  # 心跳看门狗（先于通用 sequence 分支判定）
        w = Pmqtt.HeartbeatWatchdog(int(inp["timeout_ms"]))
        events = []
        for step in inp["sequence"]:
            action = step["action"]
            if action == "heartbeat":
                events += w.on_heartbeat(int(step["now_ms"]))
            elif action == "poll":
                events += w.poll(int(step["now_ms"]))
        check(events == exp["events"], f"看门狗事件 {events} ≠ {exp['events']}")
        return {"events": events}

    if "sequence" in inp:  # 限频向量
        limiter = Pmqtt.EventRateLimiter()
        got = []
        reasons = []
        for step in inp["sequence"]:
            ok, why = limiter.allow(step["event_type"], int(step["now_ms"]))
            got.append(ok)
            reasons.append(why)
        check(got == exp["allowed"], f"限频判定 {got} ≠ {exp['allowed']}；{reasons}")
        return {"allowed": got}

    if "deliveries" in inp:  # 幂等向量
        dedup = Pmqtt.MessageIdDedup()
        got = [dedup.first_time(d["device_id"], d["message_id"],
                                d.get("type"))
               for d in inp["deliveries"]]
        check(got == exp["first_time"], f"幂等判定 {got} ≠ {exp['first_time']}")
        check(dedup.duplicates == exp["duplicate_count"],
              f"重复计数 {dedup.duplicates} ≠ {exp['duplicate_count']}")
        return {"first_time": got, "duplicates": dedup.duplicates}

    if inp.get("matrix") == "reference":  # QoS/retain 矩阵
        for leaf, spec in exp["qos_retain"].items():
            got = Pmqtt.TOPIC_QOS_RETAIN[leaf]
            check(got == (spec["qos"], spec["retain"]),
                  f"{leaf} QoS/retain {got} ≠ {spec}")
        check(Pmqtt.KEEPALIVE_DEFAULT_S == exp["keepalive"]["default_s"]
              and Pmqtt.KEEPALIVE_MIN_S == exp["keepalive"]["min_s"]
              and Pmqtt.KEEPALIVE_MAX_S == exp["keepalive"]["max_s"],
              "KeepAlive 常量不符")
        return {"qos_retain": {k: list(v) for k, v in
                               Pmqtt.TOPIC_QOS_RETAIN.items()}}

    if inp.get("policy") == "reference":  # 连接策略常量（向量列出待验名清单）
        got_constants = {}
        for key in exp["constants"]:
            got = getattr(Pmqtt, key)
            want = inp["constants"][key]
            check(got == want, f"{key}={got} ≠ {want}")
            got_constants[key] = got
        return {"constants": got_constants}

    if vid == "TV-MQTT-029":  # schema_version 格式 + 三步判定
        got = []
        for case in inp["cases"]:
            ok, reason, mismatch = Pmqtt.schema_version_ok(case["value"])
            check(ok == case["valid"],
                  f"schema_version {case['value']!r}: {ok} ≠ {case['valid']}（{reason}）")
            if not case["valid"]:
                check(mismatch, f"{case['value']!r} 拒绝须伴随 schema_mismatch")
            if case.get("full_message_probe"):
                # 整消息级验证一条代表用例：八步校验同样拒绝并带 mismatch 义务
                msg = {"schema_version": case["value"], "message_id": "m",
                       "device_id": "stm32_001", "timestamp_utc_ms": None,
                       "gateway_uptime_ms": 1, "type": "telemetry",
                       "data": {"sequence": 1, "mcu_uptime_ms": 1,
                                "sensors": []}}
                outcome = Pmqtt.validate_mqtt_message(
                    msg, "iot/v1/devices/stm32_001/telemetry")
                check(not outcome["valid"],
                      f"格式 {case['value']!r} 整消息应拒绝")
                check("schema_mismatch" in " | ".join(outcome["errors"]),
                      "整消息拒绝须伴随 schema_mismatch")
            got.append({"value": case["value"], "ok": ok})
        return {"cases": got}

    if vid == "TV-MQTT-031":  # Topic 尾随换行
        check(Pmqtt.parse_topic(inp["topic"]) is None,
              f"Topic {inp['topic']!r} 应判定非法")
        return {"topic_illegal": True}

    if "cases" in inp:  # 多用例向量（每用例独立期望）
        results = []
        for case in inp["cases"]:
            msg = case["message"]
            topic = case["topic"]
            outcome = Pmqtt.validate_mqtt_message(
                msg, topic, query_command=case.get("query_command"))
            _check_msg_expectation(outcome, case["expected"],
                                   case.get("name", "?"))
            results.append({"case": case.get("name", "?"),
                            "valid": outcome["valid"]})
        return {"cases": results}

    msg = inp["message"]
    topic = inp["topic"]
    outcome = Pmqtt.validate_mqtt_message(msg, topic,
                                          query_command=inp.get("query_command"))
    _check_msg_expectation(outcome, exp, vid)
    return {"valid": outcome["valid"], "errors": outcome["errors"],
            "warnings": outcome["warnings"]}


# ---------------------------------------------------------------- TV-CMD

_RE_ACTIONS = None  # 编译于首次使用（模块级惰性）
def _re_actions_get():
    global _RE_ACTIONS
    if _RE_ACTIONS is None:
        import re as _re
        _RE_ACTIONS = _re.compile(r"actions_(\d+)_(\w+)")
    return _RE_ACTIONS

_re_actions = _re_actions_get()


def exec_cmd(vec: dict, ctx: dict):
    inp, exp, vid = vec["input"], vec["expected"], vec["id"]

    if "command_envelope" in inp:  # ESP 侧裁决向量（步 2–5）
        d = Pcommands.validate_command_request(
            inp["command_envelope"], self_device_id=inp["self_device_id"])
        got = d.as_dict()
        for key in ("accepted", "result", "error_code", "forward_to_uart"):
            check(got[key] == exp[key],
                  f"{vid}: {key}={got[key]} ≠ 预期 {exp[key]}（detail: {got}）")
        if "response_device_id" in exp:
            check(got["response_device_id"] == exp["response_device_id"],
                  f"response 路由 {got['response_device_id']} ≠ {exp['response_device_id']}")
        return got

    if "cases" in inp:  # 多用例（TV-CMD-022/023/025）
        results = []
        for case in inp["cases"]:
            got = _exec_cmd_case(case)
            for key, want in case["expected"].items():
                m = _re_actions.fullmatch(key)
                if m:
                    idx, field = int(m.group(1)), m.group(2)
                    acts = got.get("actions", [])
                    check(len(acts) > idx and acts[idx].get(field) == want,
                          f"用例 {case.get('name','?')}: actions[{idx}].{field}"
                          f" ≠ {want}（got {acts[idx:idx + 1]}，full {got}）")
                    continue
                if key.endswith("_forwarded_count"):
                    cid = key[:-len("_forwarded_count")]
                    got_count = got.get("forwarded_ids", []).count(cid)
                    check(got_count == want,
                          f"用例 {case.get('name','?')}: {cid} 转发次数 "
                          f"{got_count} ≠ {want}（ids {got.get('forwarded_ids')}）")
                    continue
                if key == "detail_contains":
                    blob = json.dumps(got, ensure_ascii=False)
                    for sub in want:
                        check(sub in blob,
                              f"用例 {case.get('name','?')}: detail 缺少 '{sub}'"
                              f"（got {got}）")
                    continue
                check(got.get(key) == want,
                      f"用例 {case.get('name','?')}: {key}={got.get(key)} ≠ {want}"
                      f"（got {got}）")
            results.append({"case": case.get("name", "?"), **{
                k: v for k, v in got.items()
                if k in ("action", "error_code", "respond", "forwarded",
                         "dropped_while_busy", "cache_size")}})
        return {"cases": results}

    if "attempts" in inp:  # 重发策略（UART §7 v1.2：单次 1200/间隔 300/3 次）
        cont = [Pcommands.retry_policy(a)[0] for a in inp["attempts"]]
        gaps = [Pcommands.retry_policy(a)[1] for a in inp["attempts"]]
        check(cont == exp["continue_retry"],
              f"重试继续判定 {cont} ≠ {exp['continue_retry']}")
        check(Pcommands.ESP_ATTEMPT_WAIT_MS == inp["per_attempt_wait_ms"]
              and Pcommands.ESP_RETRY_GAP_MS == inp["attempt_spacing_ms"],
              f"ESP 等待/间隔常量不符：{Pcommands.ESP_ATTEMPT_WAIT_MS}/"
              f"{Pcommands.ESP_RETRY_GAP_MS}")
        resp = Pcommands.esp_timeout_response("cmd-x", "stm32_001", "m-x")
        check(resp["result"] == exp["after_exhausted"]["result"]
              and resp["error_code"] == exp["after_exhausted"]["error_code"],
              f"超时响应 {resp['result']}/{resp['error_code']} 不符")
        return {"continue_retry": cont, "gaps_ms": gaps,
                "timeout_response": resp}

    if "timeline" in inp:  # 生命周期向量
        lc = Pcommands.CommandLifecycle("cmd-A", timeout_ms=inp["timeout_ms"])
        orphan = False
        late = 0
        for step in inp["timeline"]:
            ev = step["event"]
            if ev == "publish":
                pass  # → pending（初态即 pending）
            elif ev == "timeout":
                lc.on_timeout()
            elif ev == "response":
                cid = step.get("command_id", "cmd-A")
                after_to = lc.state == "timeout"
                if cid != lc.command_id:
                    orphan = True  # 无法关联：仅记录（J6 裁决）
                    continue
                if after_to:
                    late += 1
                lc.on_response(step.get("result", "success"),
                               arrived_after_timeout=after_to)
        if "final_state" in exp:
            check(lc.state == exp["final_state"],
                  f"终态 {lc.state} ≠ {exp['final_state']}")
        if "late_response_recorded" in exp:
            check(len(lc.late_responses) == exp["late_response_recorded"],
                  f"迟到记录 {len(lc.late_responses)} ≠ {exp['late_response_recorded']}")
        if exp.get("orphan_response_recorded"):
            check(orphan, "孤立 response 未被记录")
        return lc.as_dict()

    if "results" in inp:  # UI 映射
        got = [Pcommands.ui_command_state(r) for r in inp["results"]]
        check(got == exp["ui_states"], f"UI 映射 {got} ≠ {exp['ui_states']}")
        return {"ui_states": got}

    if "uart_response_payload" in inp:  # 直传向量
        exp_mqtt = inp["expected_mqtt_response"]
        uart_out = Ppayloads.validate_payload_obj(
            "response", inp["uart_response_payload"])
        check(uart_out["valid"], f"UART RESPONSE 应合法: {uart_out['errors']}")
        check(inp["uart_response_payload"]["result"] ==
              exp_mqtt["result"], "result 直传被改写")
        check(inp["uart_response_payload"]["error_code"] ==
              exp_mqtt["error_code"], "error_code 直传被改写")
        return {"passthrough": True}

    if "valid_combinations" in inp:  # 矩阵完备性（含类别对应）
        for combo in inp["valid_combinations"]:
            o = Ppayloads.validate_payload_obj(
                "response", {"command_id": "c", "result": combo["result"],
                             "error_code": combo["error_code"],
                             "message": combo.get("message", "ok")},
                mqtt_layer=True)
            check(o["valid"], f"合法组合被拒: {combo} {o['errors']}")
        for combo in inp["invalid_combinations"]:
            o = Ppayloads.validate_payload_obj(
                "response", {"command_id": "c", "result": combo["result"],
                             "error_code": combo["error_code"],
                             "message": "x"},
                mqtt_layer=True)
            check(not o["valid"], f"非法组合被接受: {combo}")
        return {"valid": len(inp["valid_combinations"]),
                "invalid": len(inp["invalid_combinations"])}

    if "budget" in inp:  # TV-CMD-024 时序预算
        b = Pcommands.worst_case_budget_ms()
        check(b == exp["worst_case_ms"], f"预算 {b} ≠ {exp['worst_case_ms']}")
        check(b < Pcommands.QT_COMMAND_TIMEOUT_MS_DEFAULT,
              f"预算 {b} 必须 < Qt 超时 {Pcommands.QT_COMMAND_TIMEOUT_MS_DEFAULT}")
        check((Pcommands.ESP_MAX_ATTEMPTS, Pcommands.ESP_ATTEMPT_WAIT_MS,
               Pcommands.ESP_RETRY_GAP_MS, Pcommands.STM32_EXEC_DEADLINE_MS)
              == (inp["max_attempts"], inp["per_attempt_wait_ms"],
                  inp["retry_gap_ms"], inp["stm32_exec_deadline_ms"]),
              "时序常量不符")
        return {"worst_case_ms": b,
                "qt_timeout": Pcommands.QT_COMMAND_TIMEOUT_MS_DEFAULT}

    raise VectorFailure(f"未实现的 TV-CMD 向量 {vid}")


def _exec_cmd_case(case: dict) -> dict:
    if case["kind"] == "esp_order":
        # §7.4 处理顺序：先跑 envelope 校验，再 esp_process_command
        msg = case["message"]
        env_out = Pmqtt.validate_mqtt_message(msg, case["topic"])
        d = Pcommands.esp_process_command(
            msg, self_device_id=case["self_device_id"],
            envelope_valid=env_out["valid"])
        got = d.as_dict()
        got["envelope_valid"] = env_out["valid"]
        if got.get("response_device_id"):
            got["response_topic"] = Pcommands.response_topic_for(
                got["response_device_id"])
        return got
    if case["kind"] == "worker":
        # §11 串行 + command_id 幂等缓存
        worker = Pcommands.EspCommandWorker(case["self_device_id"])
        actions = []
        for step in case["steps"]:
            act = step["action"]
            if act == "submit":
                r = worker.submit(step["message"],
                                  envelope_valid=step.get("envelope_valid", True))
                actions.append({k: r.get(k) for k in
                                ("action", "respond", "error_code",
                                 "response_topic", "response")})
            elif act == "complete":
                worker.complete(step["response"])
            elif act == "set_busy":
                worker.busy = bool(step["value"])
        return {"actions": actions,
                "forwarded_ids": [f["command_id"] for f in worker.forwarded],
                "dropped_while_busy": worker.dropped_while_busy,
                "cache_size": len(worker.cache._store)}
    raise VectorFailure(f"未知 cmd 用例 kind: {case.get('name', '?')}")


# ---------------------------------------------------------------- TV-DB

METRIC_UNIT = {k: v["unit"] for k, v in Ppayloads.METRIC_REGISTRY.items()}
METRIC_RANGE = {k: (v["min"], v["max"])
                for k, v in Ppayloads.METRIC_REGISTRY.items()}

SENSOR_ERROR_RATE_LIMIT_MS = 60_000  # DB §4.3：同一 device+sensor 60 s 最多 1 条

PAGE_QUERY = ("SELECT m.received_at_utc_ms, v.sensor_id, v.metric_key, v.value "
              "FROM telemetry_messages m "
              "JOIN telemetry_values v ON v.message_id = m.message_id "
              "WHERE m.device_id = ? AND m.received_at_utc_ms BETWEEN ? AND ? "
              "ORDER BY m.received_at_utc_ms DESC LIMIT 1000")
SERIES_QUERY = ("SELECT m.received_at_utc_ms, v.value "
                "FROM telemetry_messages m "
                "JOIN telemetry_values v ON v.message_id = m.message_id "
                "WHERE m.device_id = ? AND m.received_at_utc_ms BETWEEN ? AND ? "
                "AND v.sensor_id = ? AND v.metric_key = ?")


class FixtureRepo:
    """DATABASE_SCHEMA v1.2 §4 写入规则的 fixture 实现（非产品代码）。

    v1.2 变化（ADR-0003 J15/J2/J9）：sensors 以 (device_id, sensor_id) 注册；
    telemetry_values 冗余 device_id（复合外键）；status≠ok 或越界 metric 的
    sensor 生成 sensor_error 事件（同一 device+sensor 60 s 限频）；
    status 消息不做 message_id 去重。"""

    def __init__(self, conn: sqlite3.Connection):
        self.conn = conn
        self.idempotent_skips = 0
        self._sensor_error_last_ms: dict = {}

    # ---- §4.1 自动注册 ----
    def _upsert_device(self, device_id: str, now_ms: int,
                       status: Optional[str] = None,
                       firmware_version: Optional[str] = None) -> None:
        row = self.conn.execute(
            "SELECT 1 FROM devices WHERE device_id=?", (device_id,)).fetchone()
        if row is None:
            self.conn.execute(
                "INSERT INTO devices (device_id, display_name, status, "
                "created_at_utc_ms, updated_at_utc_ms, last_seen_utc_ms) "
                "VALUES (?, ?, ?, ?, ?, ?)",
                (device_id, device_id, status or "unknown", now_ms, now_ms,
                 now_ms))
        else:
            if status:
                self.conn.execute(
                    "UPDATE devices SET status=?, last_seen_utc_ms=?, "
                    "updated_at_utc_ms=? WHERE device_id=?",
                    (status, now_ms, now_ms, device_id))
            else:
                self.conn.execute(
                    "UPDATE devices SET last_seen_utc_ms=?, "
                    "updated_at_utc_ms=? WHERE device_id=?",
                    (now_ms, now_ms, device_id))
            if firmware_version:
                self.conn.execute(
                    "UPDATE devices SET firmware_version=? WHERE device_id=?",
                    (firmware_version, device_id))

    def _upsert_sensor(self, device_id: str, sensor_id: str,
                       sensor_type: str) -> None:
        self.conn.execute(
            "INSERT INTO sensors (device_id, sensor_id, sensor_type, "
            "display_name) VALUES (?, ?, ?, ?) "
            "ON CONFLICT(device_id, sensor_id) DO UPDATE SET "
            "sensor_type=excluded.sensor_type",
            (device_id, sensor_id, sensor_type, sensor_id))

    # ---- §4.3 sensor_error 事件（限频）----
    def _emit_sensor_error(self, device_id: str, sensor_id: str,
                           now_ms: int, message: str) -> None:
        key = (device_id, sensor_id)
        last = self._sensor_error_last_ms.get(key)
        if last is not None and (now_ms - last) < SENSOR_ERROR_RATE_LIMIT_MS:
            return  # 同一 device+sensor 60 s 最多 1 条
        self._sensor_error_last_ms[key] = now_ms
        self.conn.execute(
            "INSERT INTO device_events (device_id, event_type, severity, "
            "message, occurred_at_utc_ms) VALUES (?, 'sensor_error', "
            "'warning', ?, ?)", (device_id, message, now_ms))

    # ---- §4.2 遥测写入 ----
    def insert_telemetry(self, tel: dict, inject_failure_at_value: int = 0) \
            -> bool:
        """→ True=写入，False=幂等跳过（message_id 主键冲突整条跳过）。"""
        cur = self.conn.execute(
            "SELECT 1 FROM telemetry_messages WHERE message_id=?",
            (tel["message_id"],))
        if cur.fetchone():
            self.idempotent_skips += 1
            return False
        raw = json.dumps(tel, ensure_ascii=False, sort_keys=True)
        now = int(tel["received_at_utc_ms"])
        try:
            self.conn.execute("BEGIN IMMEDIATE")
            self._upsert_device(tel["device_id"], now)
            for s in tel["sensors"]:
                self._upsert_sensor(tel["device_id"], s["sensor_id"],
                                    s["sensor_type"])
            self.conn.execute(
                "INSERT INTO telemetry_messages (message_id, device_id, "
                "sequence, device_timestamp_utc_ms, received_at_utc_ms, "
                "raw_json) VALUES (?, ?, ?, ?, ?, ?)",
                (tel["message_id"], tel["device_id"], tel["sequence"],
                 tel.get("device_timestamp_utc_ms"), now, raw))
            idx = 0
            for s in tel["sensors"]:
                sensor_status = s.get("status")
                out_of_range = []
                if sensor_status != "ok":
                    self._emit_sensor_error(
                        tel["device_id"], s["sensor_id"], now,
                        f"sensor {s['sensor_id']} status={sensor_status} "
                        f"error_code={s.get('error_code')}")
                    continue  # 仅 ok 入库（§4.2）
                for k, v in (s.get("values") or {}).items():
                    idx += 1
                    rng = METRIC_RANGE.get(k)
                    if rng and not (rng[0] <= v <= rng[1]):
                        out_of_range.append(f"{k}={v}")
                        continue  # 逐 metric 拒收（J2）
                    if inject_failure_at_value and idx == inject_failure_at_value:
                        # 受控注入：status CHECK(status='ok') 必然违反
                        self.conn.execute(
                            "INSERT INTO telemetry_values (message_id, "
                            "device_id, sensor_id, metric_key, value, unit, "
                            "status) VALUES (?, ?, ?, ?, ?, ?, 'error')",
                            (tel["message_id"], tel["device_id"],
                             s["sensor_id"], k, v, METRIC_UNIT.get(k, "?")))
                        continue
                    self.conn.execute(
                        "INSERT INTO telemetry_values (message_id, device_id, "
                        "sensor_id, metric_key, value, unit, status) "
                        "VALUES (?, ?, ?, ?, ?, ?, 'ok')",
                        (tel["message_id"], tel["device_id"], s["sensor_id"],
                         k, v, METRIC_UNIT.get(k, "?")))
                if out_of_range:
                    self._emit_sensor_error(
                        tel["device_id"], s["sensor_id"], now,
                        f"sensor {s['sensor_id']} 越界 metric "
                        f"被逐项拒收: {', '.join(out_of_range)}")
            self.conn.execute("COMMIT")
            return True
        except Exception:
            # SQLITE_FULL 等错误会触发 SQLite 隐式回滚，事务可能已不存在
            if self.conn.in_transaction:
                self.conn.execute("ROLLBACK")
            raise

    # ---- §4.4 status（不做 message_id 去重）----
    def process_status(self, msg: dict) -> None:
        """status 消息处理：以最后到达者为准；message_id 不参与去重。"""
        now = int(msg.get("received_at_utc_ms")
                  or msg.get("device_timestamp_utc_ms") or 0)
        data = msg["data"]
        self.conn.execute("BEGIN IMMEDIATE")
        try:
            self._upsert_device(msg["device_id"], now,
                                status=data["state"],
                                firmware_version=data.get("firmware_version"))
            self.conn.execute("COMMIT")
        except Exception:
            if self.conn.in_transaction:
                self.conn.execute("ROLLBACK")
            raise

    def insert_command(self, command_id: str, created_at: int) -> None:
        self.conn.execute(
            "INSERT INTO command_history (command_id, device_id, command, "
            "request_json, status, created_at_utc_ms) "
            "VALUES (?, 'stm32_001', 'set_sampling_interval', '{}', "
            "'pending', ?)", (command_id, created_at))

    def transition_command(self, command_id: str, status: str,
                           completed_at: int) -> None:
        self.conn.execute(
            "UPDATE command_history SET status=?, completed_at_utc_ms=?, "
            "response_json='{}' WHERE command_id=?",
            (status, completed_at, command_id))

    def count(self, table: str) -> int:
        return self.conn.execute(f"SELECT COUNT(*) FROM {table}").fetchone()[0]


def _new_db(tmpdir: str) -> sqlite3.Connection:
    fd, path = tempfile.mkstemp(prefix="tvdb_", suffix=".db", dir=tmpdir)
    os.close(fd)
    conn = sqlite3.connect(path)
    conn.execute("PRAGMA journal_mode=WAL")
    conn.execute("PRAGMA synchronous=NORMAL")
    conn.execute("PRAGMA foreign_keys=ON")
    conn.execute("PRAGMA busy_timeout=5000")
    conn.executescript(FIXTURE_001.read_text(encoding="utf-8"))
    conn.commit()
    return conn


def exec_db(vec: dict, ctx: dict):
    inp, exp, vid = vec["input"], vec["expected"], vec["id"]
    if ctx.get("impl") == "product":
        raise VectorFailure("product 迁移尚未由 Agent 03 交付——应标记 BLOCKED")

    tmpdir = ctx["tmpdir"]
    if vid == "TV-DB-001":
        conn = _new_db(tmpdir)
        uv = conn.execute("PRAGMA user_version").fetchone()[0]
        check(uv == exp["user_version"], f"user_version={uv} ≠ 1")
        tables = {r[0] for r in conn.execute(
            "SELECT name FROM sqlite_master WHERE type='table'")}
        for t in exp["tables"]:
            check(t in tables, f"缺表 {t}")
        idx = {r[0] for r in conn.execute(
            "SELECT name FROM sqlite_master WHERE type='index'")}
        for i in exp["indexes"]:
            check(i in idx, f"缺索引 {i}")
        check("idx_telemetry_values_sensor_metric" not in idx,
              "v1.1 有害索引 idx_telemetry_values_sensor_metric 应已废止"
              "（DATABASE_SCHEMA v1.2 §3）")
        # sensors 复合主键（J15）
        pk_cols = [r[1] for r in conn.execute("PRAGMA table_info(sensors)")
                   if r[5] > 0]
        check(pk_cols == exp["sensors_pk_columns"],
              f"sensors 主键列 {pk_cols} ≠ {exp['sensors_pk_columns']}")
        # telemetry_values.device_id 冗余列（J15）
        tv_cols = {r[1] for r in
                   conn.execute("PRAGMA table_info(telemetry_values)")}
        check("device_id" in tv_cols, "telemetry_values 缺 device_id 列")
        conn.close()
        return {"user_version": uv, "tables": len(tables), "indexes": len(idx),
                "sensors_pk": pk_cols}

    if vid == "TV-DB-002":
        conn = _new_db(tmpdir)
        jm = conn.execute("PRAGMA journal_mode").fetchone()[0]
        sy = conn.execute("PRAGMA synchronous").fetchone()[0]
        fk = conn.execute("PRAGMA foreign_keys").fetchone()[0]
        bt = conn.execute("PRAGMA busy_timeout").fetchone()[0]
        check(jm == exp["journal_mode"], f"journal_mode={jm}")
        check(sy == exp["synchronous"], f"synchronous={sy}")
        check(fk == exp["foreign_keys"], f"foreign_keys={fk}")
        check(bt == exp["busy_timeout"], f"busy_timeout={bt}")
        conn.close()
        return {"journal_mode": jm, "synchronous": sy, "foreign_keys": fk,
                "busy_timeout": bt}

    if vid == "TV-DB-003":
        # 迁移 001 重放（OD-10 修复：真实重放并断言闸门，非空断言）
        conn = _new_db(tmpdir)
        objects_before = conn.execute(
            "SELECT COUNT(*) FROM sqlite_master WHERE type IN "
            "('table','index') AND name NOT LIKE 'sqlite_%'").fetchone()[0]
        uv_before = conn.execute("PRAGMA user_version").fetchone()[0]
        # 迁移器闸门语义：user_version ≥ 1 → 跳过（§6）
        gate_skipped = uv_before >= 1
        check(gate_skipped, "闸门失效：user_version=1 却未跳过")
        # 反证：绕过闸门直接重放 DDL 必然失败（对象已存在）
        forced_failed = False
        try:
            conn.executescript(FIXTURE_001.read_text(encoding="utf-8"))
        except sqlite3.Error:
            forced_failed = True
        if conn.in_transaction:
            conn.execute("ROLLBACK")
        objects_after = conn.execute(
            "SELECT COUNT(*) FROM sqlite_master WHERE type IN "
            "('table','index') AND name NOT LIKE 'sqlite_%'").fetchone()[0]
        uv_after = conn.execute("PRAGMA user_version").fetchone()[0]
        check(objects_after == objects_before,
              f"对象数变化 {objects_before} → {objects_after}")
        check(uv_after == exp["user_version_stays"], f"user_version={uv_after}")
        conn.close()
        return {"gate_skipped": gate_skipped,
                "forced_replay_rejected": forced_failed,
                "objects_unchanged": objects_after == objects_before,
                "user_version_stays": uv_after}

    if vid == "TV-DB-004":
        conn = _new_db(tmpdir)
        try:
            conn.execute("BEGIN")
            # 注意不能用 executescript：它会对挂起事务隐式 COMMIT，
            # 迁移必须在逐语句的事务内执行（§6）
            for stmt in [s.strip() for s in
                         inp["migration_002_sql"].split(";") if s.strip()]:
                conn.execute(stmt)
            conn.execute("COMMIT")
            check(False, "坏迁移竟然成功")
        except sqlite3.Error:
            if conn.in_transaction:
                conn.execute("ROLLBACK")
        uv = conn.execute("PRAGMA user_version").fetchone()[0]
        check(uv == exp["user_version_stays"], f"user_version={uv}")
        tables = {r[0] for r in conn.execute(
            "SELECT name FROM sqlite_master WHERE type='table'")}
        check("broken_should_not_exist" not in tables, "回滚不干净：残留表")
        conn.close()
        return {"user_version_stays": uv, "rolled_back": True}

    repo_vectors = {
        "TV-DB-005": "insert_telemetry_twice",
        "TV-DB-006": "insert_telemetry_from_unknown_device",
        "TV-DB-007": "insert_telemetry_mixed_status",
        "TV-DB-008": "insert_telemetry_out_of_range",
        "TV-DB-009": "insert_telemetry_null_timestamp",
        "TV-DB-010": "insert_telemetry_with_forced_failure",
        "TV-DB-015": "two_devices_same_sensor_name",
        "TV-DB-017": "status_not_idempotent",
        "TV-DB-018": "out_of_range_generates_sensor_error",
        "TV-DB-019": "composite_fk_violation",
    }
    if vid in repo_vectors:
        conn = _new_db(tmpdir)
        repo = FixtureRepo(conn)
        act = inp["action"]
        if act == "insert_telemetry_twice":
            repo.insert_telemetry(inp["telemetry"])
            repo.insert_telemetry(inp["telemetry"])
            check(repo.count("telemetry_messages") ==
                  exp["telemetry_messages_rows"], "messages 行数不符")
            check(repo.count("telemetry_values") ==
                  exp["telemetry_values_rows"], "values 行数不符")
            check(repo.idempotent_skips ==
                  exp["idempotent_skip_counted"], "幂等统计不符")
            out = {"messages": repo.count("telemetry_messages"),
                   "values": repo.count("telemetry_values"),
                   "skips": repo.idempotent_skips}
        elif act == "insert_telemetry_from_unknown_device":
            repo.insert_telemetry(inp["telemetry"])
            dv = conn.execute("SELECT COUNT(*), MIN(status) FROM devices"
                              ).fetchone()
            check(dv[0] == exp["devices_rows_after_first"], "首条后设备数")
            check(dv[1] == exp["new_device_initial_status"], "初始状态应 unknown")
            sv = conn.execute("SELECT device_id, sensor_id FROM sensors"
                              ).fetchall()
            check([(r[0], r[1]) for r in sv] ==
                  [(exp["composite_key"][0], exp["composite_key"][1])],
                  f"传感器注册键 {sv} ≠ 复合主键 {exp['composite_key']}")
            repo.insert_telemetry(inp["second_message"])
            dv2 = conn.execute("SELECT COUNT(*) FROM devices").fetchone()[0]
            sv2 = conn.execute("SELECT COUNT(*) FROM sensors").fetchone()[0]
            ls = conn.execute("SELECT last_seen_utc_ms FROM devices WHERE "
                              "device_id='stm32_042'").fetchone()[0]
            check(dv2 == exp["devices_rows_after_second"], "二次后设备数")
            check(sv2 == exp["sensors_rows_after_second"], "二次后传感器数")
            check(ls == exp["last_seen_updated_after_second"], "last_seen 未更新")
            out = {"devices": dv2, "sensors": sv2, "last_seen": ls,
                   "sensor_key": [list(r) for r in sv]}
        elif act == "insert_telemetry_mixed_status":
            repo.insert_telemetry(inp["telemetry"])
            ids = [r[0] for r in conn.execute(
                "SELECT DISTINCT sensor_id FROM telemetry_values")]
            stat = [r[0] for r in conn.execute(
                "SELECT DISTINCT status FROM telemetry_values")]
            raw = conn.execute("SELECT raw_json FROM telemetry_messages"
                               ).fetchone()[0]
            check(sorted(ids) == sorted(exp["values_sensor_ids"]),
                  f"values 传感器 {ids}")
            check(all(s == "ok" for s in stat), "status 列必须恒 ok")
            check("sensor_002" in raw and "2001" in raw,
                  "错误传感器信息未保留于 raw_json")
            evs = conn.execute(
                "SELECT COUNT(*) FROM device_events "
                "WHERE event_type='sensor_error'").fetchall()
            check(len(evs) == exp["sensor_error_events"],
                  f"status≠ok sensor 应生成 sensor_error 事件（§4.3），"
                  f"实际 {len(evs)}")
            out = {"value_sensor_ids": ids, "status_values": stat,
                   "sensor_error_events": len(evs)}
        elif act == "insert_telemetry_out_of_range":
            repo.insert_telemetry(inp["telemetry"])
            keys = [r[0] for r in conn.execute(
                "SELECT metric_key FROM telemetry_values")]
            check(sorted(keys) == sorted(exp["inserted_metric_keys"]),
                  f"入库指标 {keys} ≠ {exp['inserted_metric_keys']}")
            out = {"metric_keys": keys}
        elif act == "insert_telemetry_null_timestamp":
            repo.insert_telemetry(inp["telemetry"])
            ts = conn.execute("SELECT device_timestamp_utc_ms FROM "
                              "telemetry_messages").fetchone()[0]
            check(ts is None, f"device_timestamp_utc_ms={ts}，必须 NULL")
            out = {"device_timestamp_utc_ms": ts}
        elif act == "insert_telemetry_with_forced_failure":
            try:
                repo.insert_telemetry(inp["telemetry"],
                                      inject_failure_at_value=2)
                check(False, "注入失败未触发")
            except sqlite3.Error:
                pass
            check(repo.count("telemetry_messages") ==
                  exp["telemetry_messages_rows"], "messages 残留（原子性破坏）")
            check(repo.count("telemetry_values") ==
                  exp["telemetry_values_rows"], "values 残留（原子性破坏）")
            out = {"atomicity": "rolled_back"}
        elif act == "two_devices_same_sensor_name":
            # J15 实证回归：两设备同名 sensor_001，读数各归其主
            for tel in inp["telemetry_messages"]:
                repo.insert_telemetry(tel)
            rows = conn.execute(
                "SELECT v.device_id, v.value FROM telemetry_values v "
                "WHERE v.sensor_id='sensor_001' AND v.metric_key="
                "'temperature_c' ORDER BY v.device_id").fetchall()
            check([tuple(r) for r in rows] ==
                  [tuple(x) for x in exp["values_by_device"]],
                  f"按设备归属 {rows} ≠ {exp['values_by_device']}")
            sensors = conn.execute(
                "SELECT device_id, sensor_id FROM sensors ORDER BY device_id"
                ).fetchall()
            check(len(sensors) == exp["sensors_rows"],
                  f"sensors 应有 {exp['sensors_rows']} 行（复合主键），"
                  f"实际 {sensors}")
            out = {"values_by_device": [list(r) for r in rows],
                   "sensors_rows": len(sensors)}
        elif act == "status_not_idempotent":
            # J9 实证回归：同一 message_id 的 status 第二次到达仍处理
            repo.process_status(inp["status_message"])
            s1 = conn.execute("SELECT status FROM devices WHERE device_id=?",
                              (inp["status_message"]["device_id"],)).fetchone()[0]
            repo.process_status(inp["status_message"])
            s2 = conn.execute("SELECT status, last_seen_utc_ms FROM devices "
                              "WHERE device_id=?",
                              (inp["status_message"]["device_id"],)).fetchone()
            check(s1 == exp["state_after_first"], f"首次后 status={s1}")
            check(s2[0] == exp["state_after_second"],
                  f"二次后 status={s2[0]}（遗嘱固定 message_id 不应被吞）")
            check(s2[1] == exp["last_seen_after_second"],
                  f"二次后 last_seen={s2[1]} 未更新")
            out = {"processed_twice": True,
                   "state_after_first": s1, "state_after_second": s2[0],
                   "last_seen_after_second": s2[1]}
        elif act == "out_of_range_generates_sensor_error":
            # J2 实证回归：status=ok 但越界 metric → 逐 metric 拒收 + sensor_error
            t0 = int(inp["telemetry"]["received_at_utc_ms"])
            repo.insert_telemetry(inp["telemetry"])
            keys = [r[0] for r in conn.execute(
                "SELECT metric_key FROM telemetry_values")]
            check(inp["rejected_metric"] not in keys,
                  f"越界指标 {inp['rejected_metric']} 竟入库")
            evs = conn.execute(
                "SELECT COUNT(*) FROM device_events WHERE "
                "event_type='sensor_error'").fetchone()[0]
            check(evs == exp["sensor_error_events_after_first"],
                  f"sensor_error 事件 {evs} ≠ "
                  f"{exp['sensor_error_events_after_first']}")
            # 限频：60 s 内第二次越界 → 不再生成事件
            tel2 = json.loads(json.dumps(inp["telemetry"]))
            tel2["message_id"] = inp["second_message_id"]
            tel2["sequence"] = int(tel2["sequence"]) + 1
            tel2["received_at_utc_ms"] = t0 + inp["second_gap_ms"]
            repo.insert_telemetry(tel2)
            evs2 = conn.execute(
                "SELECT COUNT(*) FROM device_events WHERE "
                "event_type='sensor_error'").fetchone()[0]
            check(evs2 == exp["sensor_error_events_after_second"],
                  f"限频后事件 {evs2} ≠ "
                  f"{exp['sensor_error_events_after_second']}")
            out = {"rejected_metric_absent": True,
                   "sensor_error_events": evs2}
        elif act == "composite_fk_violation":
            # J15：telemetry_values(device_id, sensor_id) 复合外键
            repo.insert_telemetry(inp["telemetry"])
            violated = False
            try:
                conn.execute("BEGIN")
                conn.execute(
                    "INSERT INTO telemetry_values (message_id, device_id, "
                    "sensor_id, metric_key, value, unit, status) "
                    "VALUES (?, ?, ?, ?, ?, ?, 'ok')",
                    (inp["violation"]["message_id"],
                     inp["violation"]["device_id"],
                     inp["violation"]["sensor_id"],
                     "temperature_c", 25.0, "°C"))
                conn.execute("COMMIT")
            except sqlite3.Error:
                violated = True
                if conn.in_transaction:
                    conn.execute("ROLLBACK")
            check(violated, "复合外键违例竟被接受")
            check(repo.count("telemetry_values") ==
                  exp["telemetry_values_rows"], "values 行数不符")
            out = {"violation_rejected": violated,
                   "values_rows": repo.count("telemetry_values")}
        else:
            raise VectorFailure(f"未知 action {act}")
        conn.close()
        return out

    if vid == "TV-DB-011":
        conn = _new_db(tmpdir)
        repo = FixtureRepo(conn)
        n = inp["insert_rows"]
        base = 1795750000000
        repo.conn.execute("BEGIN IMMEDIATE")
        repo._upsert_device("stm32_001", base)
        repo._upsert_sensor("stm32_001", "sensor_001", "DHT22")
        for i in range(n):
            conn.execute(
                "INSERT INTO telemetry_messages (message_id, device_id, "
                "sequence, device_timestamp_utc_ms, received_at_utc_ms, "
                "raw_json) VALUES (?, ?, ?, ?, ?, ?)",
                (f"bulk-{i}", "stm32_001", i, base + i * 1000,
                 base + i * 1000, "{}"))
            conn.execute(
                "INSERT INTO telemetry_values (message_id, device_id, "
                "sensor_id, metric_key, value, unit, status) "
                "VALUES (?, ?, ?, ?, ?, ?, 'ok')",
                (f"bulk-{i}", "stm32_001", "sensor_001", "temperature_c",
                 25.0, "°C"))
        conn.execute("COMMIT")
        limit = exp["returned_rows_max"]  # 仓储默认 LIMIT
        rows = conn.execute(
            "SELECT message_id FROM telemetry_messages "
            "WHERE received_at_utc_ms BETWEEN ? AND ? "
            "ORDER BY received_at_utc_ms DESC LIMIT ?",
            (base, base + 30 * 86400 * 1000, limit)).fetchall()
        check(len(rows) <= exp["returned_rows_max"],
              f"返回 {len(rows)} 行 > 默认上限")
        total = conn.execute("SELECT COUNT(*) FROM telemetry_messages"
                             ).fetchone()[0]
        check(total == n, f"总行数 {total} ≠ {n}")
        check(total > len(rows), "has_more 语义不成立")
        conn.close()
        return {"returned": len(rows), "total": total}

    if vid == "TV-DB-012":
        fd, path = tempfile.mkstemp(prefix="tvdb_diskfull_", suffix=".db",
                                    dir=tmpdir)
        os.close(fd)
        conn = sqlite3.connect(path)
        conn.execute("PRAGMA journal_mode=WAL")
        conn.execute("PRAGMA foreign_keys=ON")
        conn.executescript(FIXTURE_001.read_text(encoding="utf-8"))
        repo = FixtureRepo(conn)
        pages = conn.execute("PRAGMA page_count").fetchone()[0]
        conn.execute(f"PRAGMA max_page_count={pages}")
        tel = {"message_id": "diskfull-1", "device_id": "stm32_001",
               "sequence": 1, "device_timestamp_utc_ms": None,
               "received_at_utc_ms": 1795750000000,
               "sensors": [{"sensor_id": "sensor_001", "sensor_type": "DHT22",
                            "status": "ok",
                            "values": {"temperature_c": 25.0}}]}
        failed = False
        try:
            for i in range(2000):
                tel = dict(tel)
                tel["message_id"] = f"diskfull-{i}"
                tel["sequence"] = i
                tel["received_at_utc_ms"] = 1795750000000 + i
                repo.insert_telemetry(tel)
        except sqlite3.Error:
            failed = True
        check(failed, "磁盘满（max_page_count）未触发写失败")
        check(repo.count("telemetry_messages") < 2000, "仍有残留？")
        conn.execute("PRAGMA max_page_count=1073741823")  # 恢复默认上限
        tel2 = dict(tel)
        tel2["message_id"] = "after-recovery"
        ok2 = repo.insert_telemetry(tel2)
        check(ok2, "解除限制后仍不可写")
        rows_before_full = repo.count("telemetry_messages")
        conn.close()
        os.remove(path)
        return {"write_failed_then_recovered": True,
                "rows_before_full": rows_before_full}

    if vid == "TV-DB-013":
        conn = _new_db(tmpdir)
        now = 1795750000000
        conn.execute("INSERT INTO devices (device_id, display_name, status,"
                     " created_at_utc_ms, updated_at_utc_ms) "
                     "VALUES ('stm32_001','stm32_001','online',?,?)",
                     (now, now))
        repo = FixtureRepo(conn)
        t0 = now
        for c in inp["commands"]:
            repo.insert_command(c["command_id"], t0)
            if c["terminal"]:
                repo.transition_command(c["command_id"], c["terminal"],
                                        t0 + 1500)
        states = dict(conn.execute(
            "SELECT command_id, status FROM command_history").fetchall())
        check(states == exp["final_states"],
              f"终态 {states} ≠ {exp['final_states']}")
        bad = conn.execute("SELECT COUNT(*) FROM command_history WHERE "
                           "status='pending' AND completed_at_utc_ms IS NOT "
                           "NULL").fetchone()[0]
        bad += conn.execute("SELECT COUNT(*) FROM command_history WHERE "
                            "status!='pending' AND completed_at_utc_ms IS NULL"
                            ).fetchone()[0]
        check(bad == 0, "completed_at 与 pending 语义矛盾")
        try:
            conn.execute("INSERT INTO command_history (command_id, device_id,"
                         " command, request_json, status, created_at_utc_ms) "
                         "VALUES ('x-bad','stm32_001','set_sampling_interval',"
                         "'{}','won''t-work',?)", (t0,))
            check(False, "非法 status 竟被接受")
        except sqlite3.Error:
            pass
        conn.close()
        return {"states": states, "enum_closed": True}

    if vid == "TV-DB-014":
        conn = _new_db(tmpdir)
        t0 = 1795750000000
        conn.execute("INSERT INTO devices (device_id, display_name, status,"
                     " created_at_utc_ms, updated_at_utc_ms) "
                     "VALUES ('stm32_001','stm32_001','online',?,?)",
                     (t0, t0))
        for i, e in enumerate(inp["events"]):
            conn.execute(
                "INSERT INTO device_events (device_id, event_type, severity,"
                " message, occurred_at_utc_ms) "
                "VALUES ('stm32_001', ?, ?, ?, ?)",
                (e["event_type"], e["severity"], e["event_type"], t0 + i))
        check(conn.execute("SELECT COUNT(*) FROM device_events"
                           ).fetchone()[0] == exp["valid_events_inserted"],
              "合法事件数不符")
        bad = inp["invalid_event"]
        try:
            conn.execute(
                "INSERT INTO device_events (device_id, event_type, severity,"
                " message, occurred_at_utc_ms) "
                "VALUES ('stm32_001', ?, ?, 'invalid', ?)",
                (bad["event_type"], bad["severity"], t0 + 99))
            check(False, f"非法 severity '{bad['severity']}' 竟被接受")
        except sqlite3.Error:
            pass
        conn.close()
        return {"inserted": exp["valid_events_inserted"],
                "invalid_rejected": True}

    if vid == "TV-DB-016":
        # J16 实证回归：v1.2 索引集下分页/曲线查询计划无 SCAN；计时仅记录
        conn = _new_db(tmpdir)
        n = inp["insert_rows"]                  # 60000（对齐 E2 数据量）
        values_per = inp["values_per_message"]  # 3
        base = 1795750000000
        t_write0 = time.perf_counter()
        repo = FixtureRepo(conn)
        repo.conn.execute("BEGIN IMMEDIATE")
        repo._upsert_device("stm32_001", base)
        repo._upsert_sensor("stm32_001", "sensor_001", "DHT22")
        msgs, vals = [], []
        for i in range(n):
            mid = f"perf-{i}"
            msgs.append((mid, "stm32_001", i, base + i * 1000,
                         base + i * 1000, "{}"))
            for k in ("temperature_c", "humidity_rh", "illuminance_lux"):
                vals.append((mid, "stm32_001", "sensor_001", k, 25.0,
                             METRIC_UNIT[k]))
            if len(msgs) >= 5000:
                conn.executemany(
                    "INSERT INTO telemetry_messages (message_id, device_id, "
                    "sequence, device_timestamp_utc_ms, received_at_utc_ms, "
                    "raw_json) VALUES (?, ?, ?, ?, ?, ?)", msgs)
                conn.executemany(
                    "INSERT INTO telemetry_values (message_id, device_id, "
                    "sensor_id, metric_key, value, unit, status) "
                    "VALUES (?, ?, ?, ?, ?, ?, 'ok')", vals)
                msgs, vals = [], []
        if msgs:
            conn.executemany(
                "INSERT INTO telemetry_messages (message_id, device_id, "
                "sequence, device_timestamp_utc_ms, received_at_utc_ms, "
                "raw_json) VALUES (?, ?, ?, ?, ?, ?)", msgs)
            conn.executemany(
                "INSERT INTO telemetry_values (message_id, device_id, "
                "sensor_id, metric_key, value, unit, status) "
                "VALUES (?, ?, ?, ?, ?, ?, 'ok')", vals)
        conn.execute("COMMIT")
        write_s = time.perf_counter() - t_write0

        page_end = base + 3600 * 1000  # 1 小时窗口
        t0 = time.perf_counter()
        page_rows = conn.execute(PAGE_QUERY,
                                 ("stm32_001", base, page_end)).fetchall()
        page_s = time.perf_counter() - t0
        t0 = time.perf_counter()
        series_rows = conn.execute(
            SERIES_QUERY, ("stm32_001", base, page_end,
                           "sensor_001", "temperature_c")).fetchall()
        series_s = time.perf_counter() - t0
        plan_page = conn.execute("EXPLAIN QUERY PLAN " + PAGE_QUERY,
                                 ("stm32_001", base, page_end)).fetchall()
        plan_series = conn.execute("EXPLAIN QUERY PLAN " + SERIES_QUERY,
                                   ("stm32_001", base, page_end,
                                    "sensor_001", "temperature_c")).fetchall()
        plan_page_txt = " | ".join(r[3] for r in plan_page)
        plan_series_txt = " | ".join(r[3] for r in plan_series)
        bad_word = exp["plan_must_not_contain_scan"]
        check(bad_word.lower() not in (plan_page_txt + plan_series_txt).lower(),
              f"查询计划含全表扫描: PAGE={plan_page_txt} "
              f"SERIES={plan_series_txt}")
        conn.close()
        return {"rows": n * values_per,
                "page_rows": len(page_rows), "series_rows": len(series_rows),
                "write_s": round(write_s, 3),
                "page_ms": round(page_s * 1000, 2),
                "series_ms": round(series_s * 1000, 2),
                "plan_page": plan_page_txt, "plan_series": plan_series_txt,
                "note": "计时仅记录不作硬断言（±5% 波动，见 REVIEW 附录 A）"}

    raise VectorFailure(f"未实现的 TV-DB 向量 {vid}")


# ---------------------------------------------------------------- 主流程

EXECUTORS = {"TV-CRC": exec_crc, "TV-FRAME": exec_frame,
             "TV-PAYLOAD": exec_payload, "TV-MQTT": exec_mqtt,
             "TV-CMD": exec_cmd, "TV-DB": exec_db}


def environment_info() -> dict:
    def _module_version(name):
        try:
            mod = __import__(name)
            return getattr(mod, "__version__", "installed")
        except Exception:
            return None
    return {
        "python": sys.version.split()[0],
        "platform": platform.platform(),
        "sqlite3": sqlite3.sqlite_version,
        "pyserial": _module_version("serial"),
        "paho_mqtt": _module_version("paho"),
        "repo_root": str(REPO_ROOT),
    }


def collect_interpretations(all_vecs: dict) -> list:
    out = []
    for domain, vf in all_vecs.items():
        for v in vf.get("vectors", []):
            if v.get("interpretation"):
                out.append({"vector": v["id"], "note": v["interpretation"]})
    return out


def main() -> int:
    # OD-12 卫生项：控制台可能为 GBK（无法编码 ⇔/°C 等），报告打印不得影响退出码
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    ap = argparse.ArgumentParser(description="TV-* 向量执行器")
    ap.add_argument("--domain", choices=list(DOMAIN_FILES), default=None)
    ap.add_argument("--impl", choices=["fixture", "product"], default="fixture",
                    help="TV-DB 执行目标：fixture（缺省）或 product（需 Agent 03 迁移）")
    ap.add_argument("--out", default=str(REPORTS_DIR / "latest"))
    args = ap.parse_args()

    domains = {args.domain: DOMAIN_FILES[args.domain]} if args.domain \
        else dict(DOMAIN_FILES)
    all_vecs = {}
    for d, rel in domains.items():
        p = VECTORS_DIR / rel
        all_vecs[d] = json.loads(p.read_text(encoding="utf-8"))

    # CR-05-08（OD-9）：vector_set_version 从向量文件读取，不硬编码
    versions = {d: vf.get("vector_set_version") for d, vf in all_vecs.items()}
    distinct = set(versions.values())
    check(len(distinct) == 1,
          f"各域 vector_set_version 不一致: {versions}（须同号升版）")
    vector_set_version = distinct.pop()

    ctx = {"frames": FrameRegistry(), "impl": args.impl,
           "tmpdir": tempfile.mkdtemp(prefix="tvdb_run_")}
    results = []
    t_start = time.perf_counter()

    for d in ["TV-CRC", "TV-FRAME", "TV-PAYLOAD", "TV-MQTT", "TV-CMD", "TV-DB"]:
        if d not in all_vecs:
            continue
        vf = all_vecs[d]
        for vec in vf["vectors"]:
            vid = vec["id"]
            t0 = time.perf_counter()
            entry = {"id": vid, "title": vec["title"], "mode": vec["mode"],
                     "basis": vec["basis"], "tags": vec.get("tags", []),
                     "domain": d}
            if vec.get("interpretation"):
                entry["interpretation"] = vec["interpretation"]
            try:
                if d == "TV-DB" and args.impl == "product":
                    entry["status"] = "BLOCKED"
                    entry["detail"] = ("Agent 03 产品迁移未交付；"
                                       "fixture 结果见 --impl fixture")
                else:
                    detail = EXECUTORS[d](vec, ctx)
                    entry["status"] = "PASS"
                    entry["detail"] = detail
            except VectorFailure as exc:
                entry["status"] = "FAIL"
                entry["detail"] = str(exc)
            except Exception as exc:  # noqa: BLE001
                entry["status"] = "FAIL"
                entry["detail"] = (f"{type(exc).__name__}: {exc} | "
                                   + traceback.format_exc(limit=3))
            entry["duration_ms"] = round((time.perf_counter() - t0) * 1000, 2)
            results.append(entry)

    # OD-12：清理临时 DB 目录
    shutil.rmtree(ctx["tmpdir"], ignore_errors=True)

    summary = {"total": len(results)}
    for s in ("PASS", "FAIL", "NOT_RUN", "BLOCKED", "NOT_APPLICABLE"):
        summary[s.lower()] = sum(1 for r in results if r["status"] == s)

    # 已声明但 M0 不可执行的测试（强制 NOT_RUN），附加进报告
    deferred = []
    deferred_path = REPO_ROOT / "tests" / "reports" / "deferred_tests.json"
    if deferred_path.exists():
        deferred = json.loads(
            deferred_path.read_text(encoding="utf-8")).get("declared_tests", [])
        for t in deferred:
            t["status"] = "NOT_RUN"  # 强制词汇（AGENTS.md）
        summary["total"] += len(deferred)
        summary["not_run"] += len(deferred)

    # CR-05-19 自检：解释性约定不得残留"待确认"字样
    pending_interpretations = [it for it in collect_interpretations(all_vecs)
                               if "待" in it["note"]]

    report = {
        "report_id": f"RPT-T05-RUN-{datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ')}",
        "generated_at_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "runner": "tests/runners/run_vectors.py",
        "vector_set_version": vector_set_version,
        "doc_basis_versions": {d: vf["doc_basis"]
                               for d, vf in all_vecs.items()},
        "impl": args.impl,
        "label": "SIMULATED",
        "environment": environment_info(),
        "summary": summary,
        "interpretations": collect_interpretations(all_vecs),
        "pending_interpretations": pending_interpretations,
        "results": results,
        "deferred_tests": deferred,
        "wall_ms": round((time.perf_counter() - t_start) * 1000, 1),
    }

    outdir = Path(args.out)
    outdir.mkdir(parents=True, exist_ok=True)
    (outdir / "report.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")

    # ---- 人类可读 Markdown ----
    lines = [
        "# TV-* 向量执行报告（SIMULATED）",
        "",
        f"- **Report ID**: {report['report_id']}",
        f"- **执行时间(UTC)**: {report['generated_at_utc']}",
        f"- **执行器**: {report['runner']}（impl={args.impl}）",
        f"- **向量集版本**: {report['vector_set_version']}"
        f"（从向量文件读取）",
        f"- **汇总**: 总计 {summary['total']} = PASS {summary['pass']} / "
        f"FAIL {summary['fail']} / BLOCKED {summary['blocked']} / "
        f"NOT_RUN {summary['not_run']} / NOT_APPLICABLE "
        f"{summary['not_applicable']}",
        f"- **环境**: Python {report['environment']['python']}, "
        f"SQLite {report['environment']['sqlite3']}, "
        f"pyserial={report['environment']['pyserial']}, "
        f"paho-mqtt={report['environment']['paho_mqtt']}",
        "",
        "> 状态词汇仅使用 NOT_RUN/PASS/FAIL/BLOCKED/NOT_APPLICABLE"
        "（AGENTS.md）。全部结果为 **SIMULATED**（PC 参考实现），"
        "不代表硬件验收。",
        "",
    ]
    cur_domain = None
    for r in results:
        if r["domain"] != cur_domain:
            cur_domain = r["domain"]
            vf = all_vecs[cur_domain]
            basis = ", ".join(f"{k} {v}"
                              for k, v in vf["doc_basis"].items())
            lines += [f"## {cur_domain}（依据 {basis}）", "",
                      "| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |",
                      "|---|---|---|---|---|"]
        detail = json.dumps(r["detail"], ensure_ascii=False)
        if len(detail) > 120:
            detail = detail[:117] + "..."
        lines.append(f"| {r['id']} | {r['status']} | {r['mode']} | {detail} "
                     f"| {r['duration_ms']} |")
        if r["status"] == "FAIL":
            lines.append(f"  - **FAIL 详情**: {r['detail']}")
    if report["interpretations"]:
        lines += ["", "## 解释性约定（均已裁决回填，ADR-0003 J1–J7）", ""]
        for it in report["interpretations"]:
            lines.append(f"- `{it['vector']}`: {it['note']}")
    if report["pending_interpretations"]:
        lines += ["", "## ⚠ 存在未回填的'待确认'解释", ""]
        for it in report["pending_interpretations"]:
            lines.append(f"- `{it['vector']}`: {it['note']}")
    if report["deferred_tests"]:
        lines += ["", "## 已声明未执行（NOT_RUN）", "",
                  "| ID | 测试 | 模式 | 原因 |", "|---|---|---|---|"]
        for t in report["deferred_tests"]:
            lines.append(f"| {t['id']} | {t['title']} | {t['mode']} | "
                         f"{t['reason']} |")
    md = "\n".join(lines) + "\n"
    (outdir / "report.md").write_text(md, encoding="utf-8")

    print(md)
    print(f"\n报告输出: {outdir / 'report.json'} , {outdir / 'report.md'}")
    return 0 if summary["fail"] == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
