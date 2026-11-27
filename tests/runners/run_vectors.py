# -*- coding: utf-8 -*-
"""TV-* 测试向量执行器（Agent 05 / M0 Gate O1）。

用法：
    python tests/runners/run_vectors.py                  # 全部域
    python tests/runners/run_vectors.py --domain TV-CRC  # 单域
    python tests/runners/run_vectors.py --impl product   # TV-DB 用产品迁移（缺省 fixture）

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
import sqlite3
import sys
import tempfile
import time
import traceback
from datetime import datetime, timezone
from pathlib import Path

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


def _crc_value(pair) -> int:
    lo, hi = pair
    return int(lo, 16) | (int(hi, 16) << 8)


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
        # 解析 anatomy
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
        # LCG 确定性序列：x_{n+1} = (13x+7) mod 251, x0=1, byte=x mod 256, n=512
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

    parser_cfg = inp.get("parser_config", {})
    parser = Pframe.UartFrameParser(
        validate_payload_json=parser_cfg.get("validate_payload_json", True))
    events = []
    ring_info = {}
    ring = None
    if "ring" in inp:
        ring = Pframe.RxRing(capacity=int(inp["ring"]["capacity"]))

    for op in inp.get("stream", []):
        kind = op["op"]
        at = float(op.get("at_ms", 0))
        if kind == "feed":
            events += parser.feed(_hex(op["hex"]), at)
        elif kind == "feed_ref":
            data = reg.resolve(op["frame"])
            s, e = op.get("chunk", [0, -1])
            chunk = data[s:] if e == -1 else data[s:e]
            events += parser.feed(chunk, at)
        elif kind == "feed_glued":
            blob = b"".join(reg.resolve(f) for f in op["frames"])
            events += parser.feed(blob, at)
        elif kind == "feed_bytewise":
            data = reg.resolve(op["frame"])
            t = float(op.get("start_at_ms", 0))
            step = float(op.get("ms_per_byte", 0))
            for i, b in enumerate(data.tobytes() if isinstance(data, bytearray)
                                  else data):
                events += parser.feed(bytes([b]), t + i * step)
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


# ---------------------------------------------------------------- TV-PAYLOAD

def exec_payload(vec: dict, ctx: dict):
    inp, exp = vec["input"], vec["expected"]
    mtype = int(inp["message_type"], 16)
    if "payload_bytes_hex" in inp:
        payload = _hex(inp["payload_bytes_hex"])
    else:
        payload = inp["payload_json"].encode("utf-8")
    outcome = Ppayloads.validate_frame_payload(mtype, payload)
    if exp["valid"]:
        check(outcome["valid"],
              f"应合法却失败: {outcome['errors']}")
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

def exec_mqtt(vec: dict, ctx: dict):
    inp, exp, vid = vec["input"], vec["expected"], vec["id"]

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
        got = [dedup.first_time(d["device_id"], d["message_id"])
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

    if inp.get("policy") == "reference":  # 连接策略常量
        check(Pmqtt.KEEPALIVE_DEFAULT_S == exp["keepalive_s"]["default"], "keepalive 默认值")
        return {"policy": "constants-verified"}

    if "cases" in inp:  # 多用例向量
        results = []
        for case in inp["cases"]:
            msg = (inp["messages"][case] if "messages" in inp
                   else dict(inp["template"]))
            if "messages" not in inp and "message_id" in case:
                msg["message_id"] = case["message_id"]
            outcome = Pmqtt.validate_mqtt_message(msg, inp["topic"])
            check(not outcome["valid"],
                  f"用例 {case} 应失败却合法: {outcome}")
            for sub in exp.get("error_must_include", []):
                check(sub in " | ".join(outcome["errors"]),
                      f"用例 {case} 错误集合缺少 '{sub}': {outcome['errors']}")
            results.append({"case": str(case)[:40], "valid": False})
        return {"cases": results}

    msg = inp["message"]
    topic = inp["topic"]
    outcome = Pmqtt.validate_mqtt_message(msg, topic)
    if exp["valid"]:
        check(outcome["valid"], f"应合法却失败: {outcome['errors']}")
    else:
        check(not outcome["valid"], f"应失败却合法: {outcome}")
        for sub in exp.get("error_must_include", []):
            check(sub in " | ".join(outcome["errors"]),
                  f"错误集合缺少 '{sub}': {outcome['errors']}")
    if exp.get("schema_mismatch"):
        check("schema_mismatch" in " | ".join(outcome["errors"]),
              f"必须伴随 schema_mismatch 记录义务: {outcome['errors']}")
    return {"valid": outcome["valid"], "errors": outcome["errors"],
            "warnings": outcome["warnings"]}


# ---------------------------------------------------------------- TV-CMD

def exec_cmd(vec: dict, ctx: dict):
    inp, exp, vid = vec["input"], vec["expected"], vec["id"]

    if "command_envelope" in inp:  # ESP 侧裁决向量
        d = Pcommands.validate_command_request(
            inp["command_envelope"], self_device_id=inp["self_device_id"])
        got = d.as_dict()
        for key in ("accepted", "result", "error_code", "forward_to_uart"):
            check(got[key] == exp[key],
                  f"{vid}: {key}={got[key]} ≠ 预期 {exp[key]}（detail: {got}）")
        return got

    if "attempts" in inp:  # 重发策略
        cont = [Pcommands.retry_policy(a)[0] for a in inp["attempts"]]
        check(cont == exp["continue_retry"],
              f"重试继续判定 {cont} ≠ {exp['continue_retry']}")
        resp = Pcommands.esp_timeout_response("cmd-x", "stm32_001", "m-x")
        check(resp["result"] == exp["after_exhausted"]["result"]
              and resp["error_code"] == exp["after_exhausted"]["error_code"],
              f"超时响应 {resp['result']}/{resp['error_code']} 不符")
        return {"continue_retry": cont, "timeout_response": resp}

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
                    orphan = True  # 无法关联：仅记录（Q6）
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

    if "valid_combinations" in inp:  # 矩阵完备性
        for combo in inp["valid_combinations"]:
            o = Ppayloads.validate_payload_obj(
                "response", {"command_id": "c", "result": combo["result"],
                             "error_code": combo["error_code"]},
                mqtt_layer=True)
            check(o["valid"], f"合法组合被拒: {combo} {o['errors']}")
        for combo in inp["invalid_combinations"]:
            o = Ppayloads.validate_payload_obj(
                "response", {"command_id": "c", "result": combo["result"],
                             "error_code": combo["error_code"]},
                mqtt_layer=True)
            check(not o["valid"], f"非法组合被接受: {combo}")
        return {"valid": len(inp["valid_combinations"]),
                "invalid": len(inp["invalid_combinations"])}

    raise VectorFailure(f"未实现的 TV-CMD 向量 {vid}")


# ---------------------------------------------------------------- TV-DB

METRIC_UNIT = {k: v["unit"] for k, v in Ppayloads.METRIC_REGISTRY.items()}
METRIC_RANGE = {k: (v["min"], v["max"])
                for k, v in Ppayloads.METRIC_REGISTRY.items()}


class FixtureRepo:
    """DATABASE_SCHEMA §4 写入规则的 fixture 实现（非产品代码）。"""

    def __init__(self, conn: sqlite3.Connection):
        self.conn = conn
        self.idempotent_skips = 0

    def insert_telemetry(self, tel: dict, inject_failure_at_value: int = 0) -> bool:
        """→ True=写入，False=幂等跳过。失败抛异常（事务回滚由调用方保证）。"""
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
            # §4.1 设备自动注册 UPSERT
            self.conn.execute(
                "INSERT INTO devices (device_id, display_name, status, "
                "created_at_utc_ms, updated_at_utc_ms, last_seen_utc_ms) "
                "VALUES (?, ?, 'unknown', ?, ?, ?) "
                "ON CONFLICT(device_id) DO UPDATE SET "
                "last_seen_utc_ms=excluded.last_seen_utc_ms, "
                "updated_at_utc_ms=excluded.updated_at_utc_ms",
                (tel["device_id"], tel["device_id"], now, now, now))
            # §4.1 传感器自动注册 UPSERT
            for s in tel["sensors"]:
                self.conn.execute(
                    "INSERT INTO sensors (sensor_id, device_id, sensor_type, "
                    "display_name) VALUES (?, ?, ?, ?) "
                    "ON CONFLICT(sensor_id) DO UPDATE SET "
                    "sensor_type=excluded.sensor_type",
                    (s["sensor_id"], tel["device_id"], s["sensor_type"],
                     s["sensor_id"]))
            self.conn.execute(
                "INSERT INTO telemetry_messages (message_id, device_id, "
                "sequence, device_timestamp_utc_ms, received_at_utc_ms, "
                "raw_json) VALUES (?, ?, ?, ?, ?, ?)",
                (tel["message_id"], tel["device_id"], tel["sequence"],
                 tel.get("device_timestamp_utc_ms"), now, raw))
            idx = 0
            for s in tel["sensors"]:
                if s.get("status") != "ok":
                    continue  # §4.2 仅 ok 入库
                for k, v in (s.get("values") or {}).items():
                    idx += 1
                    if inject_failure_at_value and idx == inject_failure_at_value:
                        # 受控注入：status 列 CHECK(status='ok') 必然违反
                        self.conn.execute(
                            "INSERT INTO telemetry_values (message_id, "
                            "sensor_id, metric_key, value, unit, status) "
                            "VALUES (?, ?, ?, ?, ?, 'error')",
                            (tel["message_id"], s["sensor_id"], k, v,
                             METRIC_UNIT.get(k, "?")))
                        continue
                    rng = METRIC_RANGE.get(k)
                    if rng and not (rng[0] <= v <= rng[1]):
                        continue  # §4.2 + DATA_SCHEMA §2 越界不入库
                    self.conn.execute(
                        "INSERT INTO telemetry_values (message_id, sensor_id, "
                        "metric_key, value, unit, status) "
                        "VALUES (?, ?, ?, ?, ?, 'ok')",
                        (tel["message_id"], s["sensor_id"], k, v,
                         METRIC_UNIT.get(k, "?")))
            self.conn.execute("COMMIT")
            return True
        except Exception:
            # SQLITE_FULL 等错误会触发 SQLite 隐式回滚，事务可能已不存在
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
    path = os.path.join(tmpdir, f"tvdb_{int(time.time()*1e6)}.db")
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
        conn.close()
        return {"user_version": uv, "tables": len(tables), "indexes": len(idx)}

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
        conn = _new_db(tmpdir)
        before = conn.execute(
            "SELECT COUNT(*) FROM sqlite_master").fetchone()[0]
        # 迁移器闸门语义：user_version>=1 → 跳过
        uv = conn.execute("PRAGMA user_version").fetchone()[0]
        check(uv >= 1, "闸门失效")
        conn.close()
        return {"user_version_stays": uv, "objects_before": before}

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
            sv = conn.execute("SELECT COUNT(*) FROM sensors").fetchone()[0]
            check(sv == exp["sensors_rows_after_first"], "首条后传感器数")
            repo.insert_telemetry(inp["second_message"])
            dv2 = conn.execute("SELECT COUNT(*) FROM devices").fetchone()[0]
            sv2 = conn.execute("SELECT COUNT(*) FROM sensors").fetchone()[0]
            ls = conn.execute("SELECT last_seen_utc_ms FROM devices WHERE "
                              "device_id='stm32_042'").fetchone()[0]
            check(dv2 == exp["devices_rows_after_second"], "二次后设备数")
            check(sv2 == exp["sensors_rows_after_second"], "二次后传感器数")
            check(ls == exp["last_seen_updated_after_second"], "last_seen 未更新")
            out = {"devices": dv2, "sensors": sv2, "last_seen": ls}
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
            check(stat == exp["values_status_column_all_ok"]
                  if isinstance(exp["values_status_column_all_ok"], list)
                  else all(s == "ok" for s in stat), "status 列必须恒 ok")
            check("sensor_002" in raw and "2001" in raw,
                  "错误传感器信息未保留于 raw_json")
            out = {"value_sensor_ids": ids, "status_values": stat}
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
        else:
            raise VectorFailure(f"未知 action {act}")
        conn.close()
        return out

    if vid == "TV-DB-011":
        conn = _new_db(tmpdir)
        repo = FixtureRepo(conn)
        n = inp["insert_rows"]
        base = 1795750000000
        for i in range(n):
            repo.insert_telemetry({
                "message_id": f"bulk-{i}", "device_id": "stm32_001",
                "sequence": i, "device_timestamp_utc_ms": base + i * 1000,
                "received_at_utc_ms": base + i * 1000,
                "sensors": [{"sensor_id": "sensor_001", "sensor_type": "DHT22",
                             "status": "ok", "values": {"temperature_c": 25.0}}]})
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
        path = os.path.join(tmpdir, f"tvdb_diskfull_{int(time.time()*1e6)}.db")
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
        conn.execute("PRAGMA max_page_count=1073741823")  # 恢复默认上限（SQLite 不接受 0 作"无限制"）
        tel2 = dict(tel)
        tel2["message_id"] = "after-recovery"
        ok = repo.insert_telemetry(tel2)
        check(ok, "解除限制后仍不可写")
        rows_before_full = repo.count("telemetry_messages")
        conn.close()
        return {"write_failed_then_recovered": True,
                "rows_before_full": rows_before_full}

    if vid == "TV-DB-013":
        conn = _new_db(tmpdir)
        # FK：命令历史的 device 必须已注册（§4.1——真实流程中设备先经
        # telemetry/status 自动注册，fixture 显式建立该前置）
        now = 1795750000000
        conn.execute("INSERT INTO devices (device_id, display_name, status,"
                     " created_at_utc_ms, updated_at_utc_ms) "
                     "VALUES ('stm32_001','stm32_001','online',?,?)", (now, now))
        repo = FixtureRepo(conn)
        t0 = 1795750000000
        for c in inp["commands"]:
            repo.insert_command(c["command_id"], t0)
            if c["terminal"]:
                repo.transition_command(c["command_id"], c["terminal"],
                                        t0 + 1500)
        states = dict(conn.execute(
            "SELECT command_id, status FROM command_history").fetchall())
        check(states == exp["final_states"], f"终态 {states} ≠ {exp['final_states']}")
        bad = conn.execute("SELECT COUNT(*) FROM command_history WHERE "
                           "status='pending' AND completed_at_utc_ms IS NOT NULL"
                           ).fetchone()[0]
        bad += conn.execute("SELECT COUNT(*) FROM command_history WHERE "
                            "status!='pending' AND completed_at_utc_ms IS NULL"
                            ).fetchone()[0]
        check(bad == 0, "completed_at 与 pending 语义矛盾")
        try:
            conn.execute("INSERT INTO command_history (command_id, device_id,"
                         " command, request_json, status, created_at_utc_ms) "
                         "VALUES ('x-bad','stm32_001','set_sampling_interval',"
                         "'{}','won't-work',?)", (t0,))
            check(False, "非法 status 竟被接受")
        except sqlite3.Error:
            pass
        conn.close()
        return {"states": states, "enum_closed": True}

    if vid == "TV-DB-014":
        conn = _new_db(tmpdir)
        t0 = 1795750000000
        # FK：事件流水同样要求设备已注册（§4.1 前置）
        conn.execute("INSERT INTO devices (device_id, display_name, status,"
                     " created_at_utc_ms, updated_at_utc_ms) "
                     "VALUES ('stm32_001','stm32_001','online',?,?)", (t0, t0))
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

    raise VectorFailure(f"未实现的 TV-DB 向量 {vid}")


# ---------------------------------------------------------------- 主流程

EXECUTORS = {"TV-CRC": exec_crc, "TV-FRAME": exec_frame,
             "TV-PAYLOAD": exec_payload, "TV-MQTT": exec_mqtt,
             "TV-CMD": exec_cmd, "TV-DB": exec_db}


def environment_info() -> dict:
    try:
        import serial  # noqa: F401
        pyserial = serial.__version__
    except ImportError:
        pyserial = None
    try:
        import paho.mqtt  # type: ignore # noqa: F401
        paho = getattr(paho_mqtt, "__version__", "installed")
    except Exception:
        try:
            import paho.mqtt as paho_mqtt  # noqa: F401
            paho = "installed"
        except Exception:
            paho = None
    return {
        "python": sys.version.split()[0],
        "platform": platform.platform(),
        "sqlite3": sqlite3.sqlite_version,
        "pyserial": pyserial,
        "paho_mqtt": paho,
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

    report = {
        "report_id": f"RPT-T05-RUN-{datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ')}",
        "generated_at_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "runner": "tests/runners/run_vectors.py",
        "vector_set_version": "1.0.0",
        "impl": args.impl,
        "label": "SIMULATED",
        "environment": environment_info(),
        "doc_basis_versions": {d: vf["doc_basis"] for d, vf in all_vecs.items()},
        "summary": summary,
        "interpretations": collect_interpretations(all_vecs),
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
        f"- **向量集版本**: {report['vector_set_version']}",
        f"- **汇总**: 总计 {summary['total']} = PASS {summary['pass']} / "
        f"FAIL {summary['fail']} / BLOCKED {summary['blocked']} / "
        f"NOT_RUN {summary['not_run']} / NOT_APPLICABLE {summary['not_applicable']}",
        f"- **环境**: Python {report['environment']['python']}, "
        f"SQLite {report['environment']['sqlite3']}, "
        f"pyserial={report['environment']['pyserial']}, "
        f"paho-mqtt={report['environment']['paho_mqtt']}",
        "",
        "> 状态词汇仅使用 NOT_RUN/PASS/FAIL/BLOCKED/NOT_APPLICABLE（AGENTS.md）。"
        "全部结果为 **SIMULATED**（PC 参考实现），不代表硬件验收。",
        "",
    ]
    cur_domain = None
    for r in results:
        if r["domain"] != cur_domain:
            cur_domain = r["domain"]
            vf = all_vecs[cur_domain]
            lines += [f"## {cur_domain}（依据 {', '.join(k + ' ' + v for k, v in vf['doc_basis'].items())}）",
                      "", "| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |", "|---|---|---|---|---|"]
        detail = json.dumps(r["detail"], ensure_ascii=False)
        if len(detail) > 120:
            detail = detail[:117] + "..."
        lines.append(f"| {r['id']} | {r['status']} | {r['mode']} | {detail} | {r['duration_ms']} |")
        if r["status"] == "FAIL":
            lines.append(f"  - **FAIL 详情**: {r['detail']}")
    if report["interpretations"]:
        lines += ["", "## 解释性约定（已提交 Agent 00 确认，见报告正文 Q 清单）", ""]
        for it in report["interpretations"]:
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
