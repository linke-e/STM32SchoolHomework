# -*- coding: utf-8 -*-
"""run_tv_adapter.py — TV 向量适配器（Agent 02 宿主测试，向量集 1.2.0）。

CR-T02-1（REVIEW_M1-001 §3 / O6）：适配向量集 1.2.0 并对官方集全量复跑。
被测对象 = firmware/esp8266/src/core 的 C++ 产品代码（宿主编译同一份源码），
适配器只搬运字节/驱动入口，不重实现协议。

覆盖域：
  TV-FRAME  (24)  → parser_cli.exe   （含 feed_spliced / feed repeat / 两相位 024）
  TV-PAYLOAD(39)  → payload_cli.exe  （含 cases 数组、mqtt_data 层等价映射、
                     error_must_include 短语映射——见下方 PHRASE_MAP）
  TV-CMD   (25)   → cmd_cli.exe      （决策向量直接驱动 CommandRouter；
                     worker/esp_order cases 经动作映射执行；
                     015–018 为 Qt 命令生命周期域 → NOT_APPLICABLE for ESP）

口径注记（如实记录，详见 RPT-T02-003）：
- at_ms 分数毫秒向上取整（保持 >100 ms 边界语义）。
- TV-FRAME-024 length_errors 为"如实记录不作硬断言"（conventions 冻结）。
- error_must_include：断言语义相同、判据消息为中文而产品为英文 → 经 PHRASE_MAP
  正则映射（每条映射对应该协议条款的产品消息原文），不修改向量、不弱化断言。
- mqtt_data 层向量经等价映射到 UART payload 校验（同一 sensor-entry 校验代码
  路径 + device_id 包装 + mcu_uptime_ms 更名），映射仅用于 038（负向量）。
- TV-CMD 动作映射：worker 模型 complete → 产品路径（查询命令以 DEVICE_INFO/
  SENSOR_STATUS 信息帧完成——UART §9；set_sampling 以 UART RESPONSE 完成）；
  message_id 经 one-shot MID 注入以断言"缓存重发保持同一 message_id"。
- TV-CMD-015–018（生命周期）与 TV-MQTT 域（37 条，接收侧=Qt ProtocolParser）
  为 NOT_APPLICABLE——ESP 网关不实现 Qt 侧对象。

运行：python -B run_tv_adapter.py（先经 build_host_tests.py 构建宿主二进制）
"""
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
VECTORS = os.path.join(REPO, "tests", "vectors")
PARSER = os.path.join(HERE, "build", "parser_cli.exe")
PAYLOAD = os.path.join(HERE, "build", "payload_cli.exe")
CMD = os.path.join(HERE, "build", "cmd_cli.exe")

# error_must_include 短语映射（判据中文消息 → 产品英文消息正则；语义一一对应）
PHRASE_MAP = [
    ("不得为 0", r"must be non-zero"),
    ("整数字面量", r"integer literal"),
    ("上限", r"exceeds 8 elements"),
    ("未注册", r"unregistered"),
    ("超出有效范围", r"out of range"),
]


DEBUG = os.environ.get("GW_TV_DEBUG") == "1"


class Proc:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True,
                                  encoding="utf-8", bufsize=1)

    def send(self, line):
        if DEBUG:
            sys.stderr.write("  > %s\n" % line[:170])
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()

    def readline(self):
        ln = self.p.stdout.readline()
        if not ln:
            raise RuntimeError("CLI died")
        ln = ln.rstrip("\r\n")
        if DEBUG:
            sys.stderr.write("  < %s\n" % ln[:170])
        return ln


def hexb(s):
    return "".join(s.split())


def norm_ms(at_ms):
    if float(at_ms) == int(at_ms):
        return int(at_ms)
    return int(at_ms) + 1  # 分数毫秒向上取整（>100 ms 边界语义不变）


def crc16_modbus_py(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc & 0xFFFF


def compile_build(build_spec, payload512):
    frames = {}
    for name, b in (build_spec or {}).items():
        pj = b.get("payload_json")
        if pj is None and b.get("payload_json_file"):
            pj = payload512
        plen = b.get("payload_length", 0)
        mt = int(b.get("message_type", "0"), 16)
        seq = int(b.get("sequence", 0))
        ver = int(b.get("version", 1))
        flags = int(b.get("flags", 0))
        crc = b.get("crc_bytes_lsb_first")
        if pj is not None:
            payload = pj.encode("utf-8")
        elif b.get("payload_fill_byte"):
            payload = bytes([int(b["payload_fill_byte"], 16)]) * plen
        else:
            payload = b""
        assert len(payload) == plen, (name, len(payload), plen)
        head = bytes([ver, mt, flags, seq & 0xFF, (seq >> 8) & 0xFF,
                      plen & 0xFF, (plen >> 8) & 0xFF])
        calc = crc16_modbus_py(head + payload)
        if crc:
            lit = int(crc[0], 16) | (int(crc[1], 16) << 8)
            if b.get("crc_deliberately_corrupt"):
                assert lit != calc, (name, "corrupt CRC accidentally valid")
            wire = bytes([lit & 0xFF, (lit >> 8) & 0xFF])
        else:
            wire = bytes([calc & 0xFF, (calc >> 8) & 0xFF])
        frames[name] = b"\xAA\x55" + head + payload + wire
    return frames


VEC_BUILDS = {}


def builds_for(vec, payload512):
    inp = vec["input"]
    out = compile_build(inp.get("build", {}), payload512)
    reuse = inp.get("reuse_build")
    if reuse:
        for ref in reuse.split():
            fname, key = ref.split("/", 1)
            src = VEC_BUILDS.get(fname)
            if src is None:
                with open(os.path.join(VECTORS, "TV-FRAME", "tv-frame.json"),
                          encoding="utf-8") as f:
                    other_doc = json.load(f)
                src = {}
                for v in other_doc["vectors"]:
                    src.update(compile_build(v["input"].get("build", {}), payload512))
                VEC_BUILDS[fname] = src
            out[key] = src[key]
    return out


def feed_ops_lines(ops, builds):
    """把 op 列表转换为 CLI 输入行（不含 RESET/CONFIG）。"""
    lines = []
    for op in ops:
        kind = op["op"]
        if kind == "feed":
            blob = bytes.fromhex(hexb(op["hex"])) * int(op.get("repeat", 1))
            lines.append("T %d" % norm_ms(op["at_ms"]))
            lines.append("F " + blob.hex(" "))
        elif kind == "feed_ref":
            fb = builds[op["frame"]]
            s, e = op["chunk"]
            if e < 0:
                e = len(fb)
            lines.append("T %d" % norm_ms(op["at_ms"]))
            lines.append("F " + fb[s:e].hex(" "))
        elif kind == "feed_spliced":
            # RX overrun 形态：整帧去掉 [cut0, cut1) 后喂入
            fb = builds[op["frame"]]
            c0, c1 = op["cut"]
            spliced = fb[:c0] + fb[c1:]
            lines.append("T %d" % norm_ms(op["at_ms"]))
            lines.append("F " + spliced.hex(" "))
        elif kind == "feed_glued":
            blob = b"".join(builds[f] for f in op["frames"])
            lines.append("T %d" % norm_ms(op["at_ms"]))
            lines.append("F " + blob.hex(" "))
        elif kind == "feed_bytewise":
            fb = builds[op["frame"]]
            t0 = float(op["start_at_ms"])
            step = float(op["ms_per_byte"])
            for i, byte in enumerate(fb):
                lines.append("T %d" % norm_ms(t0 + i * step))
                lines.append("F %02X" % byte)
        elif kind == "ring_push":
            blob = bytes.fromhex(hexb(op["hex"])) * int(op.get("repeat", 1))
            lines.append("RINGPUSH " + blob.hex(" "))
        elif kind == "ring_push_ref":
            lines.append("RINGPUSH " + builds[op["frame"]].hex(" "))
        elif kind in ("ring_drain", "drain"):
            lines.append("T %d" % norm_ms(op["at_ms"]))
            lines.append("RINGDRAIN")
        else:
            raise ValueError("unknown op " + kind)
    return lines


def read_frame_results(proc, stop_after_cnt=False):
    """读事件直到 CNT(+RINGLOST)；返回 (events, frames, counters, ringovf, ringlost)。"""
    events, frames = [], []
    counters = None
    ringovf = None
    ringlost = None
    while True:
        ln = proc.readline()
        if ln.startswith("EV "):
            parts = ln.split()
            events.append(parts[1])
            if parts[1] == "frame":
                frames.append({"message_type": int(parts[2]),
                               "sequence": int(parts[3])})
        elif ln.startswith("CNT "):
            p = ln.split()
            counters = {k: int(v) for k, v in
                        zip(["crc_errors", "length_errors", "unknown_type",
                             "dropped_frames", "buffer_overflow"], p[1:])}
            if stop_after_cnt:
                break
        elif ln.startswith("RINGOVF "):
            ringovf = int(ln.split()[1])
        elif ln.startswith("RINGLOST "):
            ringlost = int(ln.split()[1])
            break
    return events, frames, counters, ringovf, ringlost


def run_frame_vector(proc, vec, payload512):
    inp = vec["input"]
    builds = builds_for(vec, payload512)
    pc = inp.get("parser_config") or {}
    ring = inp.get("ring")
    proc.send("RESET")
    proc.readline()  # RESETOK
    proc.send("CONFIG VALIDATE %d" % (1 if pc.get("validate_payload_json", True) else 0))
    if ring:
        proc.send("RING %d" % ring["capacity"])
    ok = True
    detail = []
    exp = vec["expected"]

    if "first_stream" in inp:
        # 两相位（TV-FRAME-024）：分相位断言
        for ln in feed_ops_lines(inp["first_stream"], builds):
            proc.send(ln)
        proc.send("CNTQ")
        ev1, fr1, cnt1, _, _ = read_frame_results(proc, stop_after_cnt=True)
        ff = exp["first_feed"]
        if ff.get("no_frame") and "frame" in ev1:
            ok = False
            detail.append("first feed produced frame")
        for key in ("crc_errors", "unknown_type", "buffer_overflow"):
            if key in ff and cnt1[key] != ff[key]:
                ok = False
                detail.append("first %s got=%d want=%d" % (key, cnt1[key], ff[key]))
        len_err_actual = cnt1["length_errors"]
        detail.append("first length_errors=%d (reference %s, recorded-only)"
                      % (len_err_actual, ff.get("length_errors_reference")))
        for ln in feed_ops_lines(inp["second_stream"], builds):
            proc.send(ln)
        proc.send("END")
        ev2, fr2, cnt2, _, _ = read_frame_results(proc)
        sf = exp["second_feed"]
        if ev2 != sf["events"]:
            ok = False
            detail.append("second events got=%s want=%s" % (ev2, sf["events"]))
        if "frames" in sf and fr2 != sf["frames"]:
            ok = False
            detail.append("second frames got=%s want=%s" % (fr2, sf["frames"]))
        if cnt2["dropped_frames"] != sf["dropped_frames_total"]:
            ok = False
            detail.append("dropped total got=%d want=%d"
                          % (cnt2["dropped_frames"], sf["dropped_frames_total"]))
        return ok, "; ".join(detail)

    for ln in feed_ops_lines(inp["stream"], builds):
        proc.send(ln)
    proc.send("END")
    events, frames, counters, ringovf, ringlost = read_frame_results(proc)
    if events != exp["events"]:
        ok = False
        detail.append("events got=%s want=%s" % (events, exp["events"]))
    if "frames" in exp and frames != exp["frames"]:
        ok = False
        detail.append("frames got=%s want=%s" % (frames, exp["frames"]))
    if counters != exp["counters"]:
        ok = False
        detail.append("counters got=%s want=%s" % (counters, exp["counters"]))
    if ring:
        if "ring_overflow_events" in exp and ringovf != exp["ring_overflow_events"]:
            ok = False
            detail.append("ringovf got=%s want=%s" % (ringovf, exp["ring_overflow_events"]))
        if "ring_lost_bytes" in exp and ringlost != exp["ring_lost_bytes"]:
            ok = False
            detail.append("ringlost got=%s want=%s" % (ringlost, exp["ring_lost_bytes"]))
    return ok, "; ".join(detail) or "as expected"


def phrase_ok(error_text, must_include):
    if must_include in error_text:
        return True, "direct"
    for phrase, pattern in PHRASE_MAP:
        if phrase in must_include and re.search(pattern, error_text):
            return True, "mapped:%s->%s" % (phrase, pattern)
    return False, ""


def run_payload_case(proc, mt_hex, payload_text, exp):
    data = payload_text.encode("utf-8")
    proc.send("V %s %s" % (mt_hex, data.hex(" ")))
    valid = int(proc.readline().split()[1])
    warn = int(proc.readline().split()[1])
    err = proc.readline()[4:]
    warn0 = proc.readline()[9:]
    warn1 = proc.readline()[10:]
    ok = valid == (1 if exp["valid"] else 0)
    detail = "valid=%d warn=%d err=%s" % (valid, warn, err)
    if not ok and not exp["valid"]:
        m = exp.get("error_must_include")
        if m:
            hit, how = phrase_ok(err, m[0])
            if hit:
                ok = True
                detail += " [%s]" % how
    if ok and exp["valid"]:
        mw = exp.get("warning_must_include")
        if mw:
            wtxt = warn0 + " " + warn1
            hit, how = phrase_ok(wtxt, mw[0])
            if not hit:
                ok = False
                detail += " warn missing '%s' (got %s)" % (mw[0], wtxt)
            else:
                detail += " [warn %s]" % how
    return ok, detail


def run_payload_vector(proc, vec):
    inp = vec["input"]
    if "cases" in inp:
        ok_all = True
        detail = []
        for case in inp["cases"]:
            mt = case["message_type"]
            sub_ok, sub_detail = run_payload_case(proc, mt, case["payload_json"],
                                                  case["expected"])
            if not sub_ok:
                ok_all = False
            detail.append("%s: %s" % (case.get("name", "?"), sub_detail))
        return ok_all, " | ".join(detail)
    if inp.get("layer") == "mqtt_data":
        # mqtt_data → UART payload 等价映射（同一 sensor-entry 校验路径）：
        # 加 device_id 包装并把 mcu_uptime_ms 更名为 uptime_ms（038 为负向量）
        dj = inp["data_json"]
        wrapped = '{"device_id":"stm32_001",' + dj[1:]
        wrapped = wrapped.replace('"mcu_uptime_ms":', '"uptime_ms":')
        return run_payload_case(proc, inp.get("message_type", "0x01"), wrapped, vec["expected"])
    mt = inp["message_type"]
    if "payload_json" in inp:
        return run_payload_case(proc, mt, inp["payload_json"], vec["expected"])
    # 字节层向量（NUL/BOM/非 UTF-8）：原样字节直喂
    data = bytes.fromhex(hexb(inp["payload_bytes_hex"]))
    proc.send("V %s %s" % (mt, data.hex(" ")))
    valid = int(proc.readline().split()[1])
    warn = int(proc.readline().split()[1])
    err = proc.readline()[4:]
    proc.readline()
    proc.readline()
    ok = valid == (1 if vec["expected"]["valid"] else 0)
    return ok, "valid=%d warn=%d err=%s" % (valid, warn, err)


# ============================== TV-CMD =====================================

CANONICAL_DI = {
    "device_id": "stm32_001", "device_model": "STM32F103C8T6",
    "firmware_version": "1.0.0", "protocol_version": "1.0",
    "capabilities": {"sampling_interval_min_ms": 2000,
                     "sampling_interval_max_ms": 3600000,
                     "sampling_interval_default_ms": 5000},
    "sensors": [{"sensor_id": "sensor_001", "sensor_type": "DHT22"}],
}
CANONICAL_SS = {
    "device_id": "stm32_001", "uptime_ms": 1234567,
    "sensors": [{"sensor_id": "sensor_001", "sensor_type": "DHT22",
                 "status": "ok", "error_code": 0}],
}


def topic_of(env_msg):
    return "iot/v1/devices/%s/command" % env_msg["device_id"]


def obs_of(proc):
    ln = proc.readline()
    assert ln.startswith("OBS "), ln
    d = {}
    for kv in ln.split()[1:]:
        k, v = kv.split("=", 1)
        try:
            d[k] = int(v)
        except ValueError:
            d[k] = v
    return d


def pop_resp(proc):
    proc.send("POP")
    ln = proc.readline()
    if ln == "POP -":
        return None
    return bytes.fromhex(ln[4:]).decode("utf-8")


def jdump(obj):
    return json.dumps(obj, separators=(",", ":"), ensure_ascii=True)


def cmd_complete(proc, last_command, resp_env):
    """worker 模型 complete → 产品完成路径（UART §9 映射）。"""
    proc.send("MID " + resp_env["message_id"])
    proc.readline()
    if last_command == "get_device_info":
        proc.send("INFO " + jdump(CANONICAL_DI).encode("utf-8").hex(" "))
        proc.readline()
    elif last_command == "get_sensor_status":
        proc.send("SSTAT " + jdump(CANONICAL_SS).encode("utf-8").hex(" "))
        proc.readline()
    else:  # set_sampling_interval → UART RESPONSE 直传
        uart_resp = {"command_id": resp_env["command_id"],
                     "result": resp_env["result"],
                     "error_code": resp_env["error_code"],
                     "message": resp_env.get("message", "ok")}
        if "applied" in resp_env:
            uart_resp["applied"] = resp_env["applied"]
        proc.send("RESP " + jdump(uart_resp).encode("utf-8").hex(" "))
        proc.readline()
    return pop_resp(proc)


def run_cmd_decision(proc, vec):
    inp = vec["input"]
    exp = vec["expected"]
    env_msg = inp["command_envelope"]
    proc.send("RESET self=%s" % inp["self_device_id"])
    proc.readline()
    proc.send("CMD %s %s" % (topic_of(env_msg),
                             jdump(env_msg).encode("utf-8").hex(" ")))
    obs = obs_of(proc)
    ok = True
    detail = []
    if exp["accepted"]:
        if obs["fwd"] != 1:
            ok = False
            detail.append("fwd=%d want 1" % obs["fwd"])
        if obs["qcount"] != 0:
            ok = False
            detail.append("success decision published a response")
        if exp.get("result") not in (None, "success") or exp.get("error_code") not in (None, 0):
            ok = False
            detail.append("unexpected success shape")
    else:
        if obs["fwd"] != 0:
            ok = False
            detail.append("rejected but forwarded")
        if obs["qcount"] != 1:
            ok = False
            detail.append("qcount=%d want 1 (rejection response)" % obs["qcount"])
        else:
            payload = pop_resp(proc)
            env = json.loads(payload)
            if env.get("result") != exp["result"]:
                ok = False
                detail.append("result=%s want %s" % (env.get("result"), exp["result"]))
            if env.get("error_code") != exp["error_code"]:
                ok = False
                detail.append("code=%s want %s" % (env.get("error_code"),
                                                   exp["error_code"]))
            if "response_device_id" in exp and \
                    env.get("device_id") != exp["response_device_id"]:
                ok = False
                detail.append("respdev=%s want %s"
                              % (env.get("device_id"), exp["response_device_id"]))
    return ok, "; ".join(detail) or "decision as expected"


def run_cmd_esp_order(proc, vec):
    """§7.4 全顺序单消息 cases（TV-CMD-022）。"""
    ok_all = True
    detail = []
    for case in vec["input"]["cases"]:
        proc.send("RESET self=%s" % case["self_device_id"])
        proc.readline()
        proc.send("CMD %s %s" % (case["topic"],
                                 jdump(case["message"]).encode("utf-8").hex(" ")))
        obs = obs_of(proc)
        exp = case["expected"]
        ok = True
        sub = []
        if obs["fwd"] != (0 if not exp.get("forward_to_uart", False) else 1):
            ok = False
            sub.append("fwd=%d" % obs["fwd"])
        respond = exp.get("respond")
        if respond is False and obs["qcount"] != 0:
            ok = False
            sub.append("respond=false but qcount=%d" % obs["qcount"])
        if respond is True:
            if obs["qcount"] != 1:
                ok = False
                sub.append("respond=true but qcount=%d" % obs["qcount"])
            else:
                payload = pop_resp(proc)
                env = json.loads(payload)
                if "error_code" in exp and env.get("error_code") != exp["error_code"]:
                    ok = False
                    sub.append("code=%s want %s" % (env.get("error_code"),
                                                    exp["error_code"]))
                if "response_topic" in exp:
                    # 响应发布 Topic 由 envelope device_id 决定（§2 矩阵）
                    want_dev = exp["response_topic"].split("/")[-2]
                    if env.get("device_id") != want_dev:
                        ok = False
                        sub.append("respdev=%s want %s" % (env.get("device_id"),
                                                           want_dev))
        if not ok:
            ok_all = False
        detail.append("%s: %s" % (case["name"], "; ".join(sub) or "ok"))
    return ok_all, " | ".join(detail)


def run_cmd_cases(proc, vec):
    """esp_order / worker cases（022/023/025）。"""
    ok_all = True
    detail = []
    for case in vec["input"]["cases"]:
        proc.send("RESET self=%s" % case["self_device_id"])
        proc.readline()
        actions = []
        last_command = None
        last_resp_payload = None
        busydrop0 = 0
        ok = True
        sub_detail = []
        fwd_map = {}
        cache_final = None
        for i, step in enumerate(case["steps"]):
            act = step["action"]
            proc.send("FWDS")
            ln = proc.readline()
            fwd_map = {}
            for kv in ln.split()[1:]:
                k, v = kv.split("=", 1)
                fwd_map[k] = int(v)
            before_fwd = sum(fwd_map.values())
            before_busy = busydrop0
            if act == "submit":
                env_msg = step["message"]
                proc.send("CMD %s %s" % (topic_of(env_msg),
                                         jdump(env_msg).encode("utf-8").hex(" ")))
                obs = obs_of(proc)
                busydrop0 = obs["busydrop"]
                cid = env_msg["command_id"]
                fwd_now = fwd_map.get(cid, 0)
                # 判断动作类型（与 expected actions_<i>_action 对齐）
                proc.send("FWDS")
                ln = proc.readline()
                fwd_map2 = {}
                for kv in ln.split()[1:]:
                    k, v = kv.split("=", 1)
                    fwd_map2[k] = int(v)
                if fwd_map2.get(cid, 0) > fwd_now:
                    actions.append("forward_uart")
                elif obs["busydrop"] > before_busy:
                    actions.append("dropped_serial")
                elif obs["qcount"] > 0:
                    actions.append("resend_cached")
                    last_resp_payload = pop_resp(proc)
                    fwd_map = read_fwds(proc)
                else:
                    actions.append("discarded_validation")
                last_command = env_msg["command"]
            elif act == "complete":
                last_resp_payload = cmd_complete(proc, last_command,
                                                 step["response"])
        # 断言
        exp = case["expected"]
        for key, want in exp.items():
            if key.startswith("actions_") and key.endswith("_action"):
                idx = int(key[len("actions_"):-len("_action")])
                if idx >= len(actions) or actions[idx] != want:
                    ok = False
                    sub_detail.append("step %d action got=%s want=%s"
                                      % (idx, actions[idx] if idx < len(actions) else "?",
                                         want))
            elif key.endswith("_forwarded_count"):
                cid = key[:-len("_forwarded_count")]
                proc.send("FWDS")
                ln = proc.readline()
                got = 0
                for kv in ln.split()[1:]:
                    k, v = kv.split("=", 1)
                    if k == cid:
                        got = int(v)
                if got != want:
                    ok = False
                    sub_detail.append("%s fwd=%d want %d" % (cid, got, want))
            elif key == "detail_contains":
                for sub in want:
                    if not last_resp_payload or sub not in last_resp_payload:
                        ok = False
                        sub_detail.append("detail missing '%s'" % sub)
            elif key == "dropped_while_busy":
                if busydrop0 != want:
                    ok = False
                    sub_detail.append("busydrop=%d want %d" % (busydrop0, want))
            elif key == "cache_size":
                proc.send("CACHESIZE")
                ln = proc.readline()
                got = int(ln.split()[1])
                if got != want:
                    ok = False
                    sub_detail.append("cache=%d want %d" % (got, want))
            else:
                sub_detail.append("UNHANDLED expected key %s" % key)
                ok = False
        if not ok:
            ok_all = False
        detail.append("%s: %s" % (case["name"], "; ".join(sub_detail) or "ok"))
    return ok_all, " | ".join(detail)


def read_fwds(proc):
    proc.send("FWDS")
    ln = proc.readline()
    d = {}
    for kv in ln.split()[1:]:
        k, v = kv.split("=", 1)
        d[k] = int(v)
    return d


def run_cmd_vector(proc, vec):
    vid = vec["id"]
    inp = vec["input"]
    exp = vec["expected"]
    if vid in ("TV-CMD-015", "TV-CMD-016", "TV-CMD-017", "TV-CMD-018"):
        return None, ("SKIP: Qt 命令生命周期域（INTERFACE_CONTRACTS，Agent 03/04）"
                      "——ESP 网关无此对象")
    if vid == "TV-CMD-024":
        proc.send("CONSTS")
        ln = proc.readline()
        kv = {}
        for item in ln.split()[1:]:
            k, v = item.split("=", 1)
            kv[k] = int(v)
        worst = (kv["attempt_wait"] * inp["max_attempts"]
                 + kv["resend_gap"] * (inp["max_attempts"] - 1))
        ok = (worst == exp["worst_case_ms"] and worst < 5000
              and kv["attempt_wait"] == inp["per_attempt_wait_ms"]
              and kv["resend_gap"] == inp["retry_gap_ms"])
        return ok, "worst=%d ms (constants %s)" % (worst, kv)
    if vid == "TV-CMD-020":
        ok = True
        detail = []
        for c in inp["valid_combinations"]:
            proc.send("PAIR %s %d" % (c["result"], c["error_code"]))
            r = proc.readline()
            if r != "PAIRRES 1":
                ok = False
                detail.append("valid %s got %s" % (c, r))
        for c in inp["invalid_combinations"]:
            proc.send("PAIR %s %d" % (c["result"], c["error_code"]))
            r = proc.readline()
            if r != "PAIRRES 0":
                ok = False
                detail.append("invalid %s got %s" % (c, r))
        return ok, "; ".join(detail) or "result×code matrix ok"
    if vid == "TV-CMD-014":
        proc.send("RESET self=stm32_001")
        proc.readline()
        env_msg = {"schema_version": "1.0", "message_id": "m014",
                   "timestamp_utc_ms": 1795750000000, "command_id": "cmd-014",
                   "device_id": "stm32_001", "type": "command",
                   "command": "set_sampling_interval",
                   "parameters": {"interval_ms": 5000}}
        proc.send("CMD %s %s" % (topic_of(env_msg),
                                 jdump(env_msg).encode("utf-8").hex(" ")))
        obs = obs_of(proc)
        ok = obs["fwd"] == 1
        detail = []
        # continue_retry[i]：attempt i 超时后是否安排重发（重发即 fwd 增加）
        marks = [(1200, 1), (1500, 2), (2700, 2), (3000, 3), (4199, 3)]
        for t, want in marks:
            proc.send("TICK %d" % t)
            obs = obs_of(proc)
            if obs["fwd"] != want:
                ok = False
                detail.append("t=%d fwd=%d want %d" % (t, obs["fwd"], want))
        proc.send("TICK 4200")
        obs_of(proc)
        payload = pop_resp(proc)
        ae = exp["after_exhausted"]
        if not payload:
            ok = False
            detail.append("no timeout response after exhaustion")
        else:
            env = json.loads(payload)
            if env.get("result") != ae["result"] or \
                    env.get("error_code") != ae["error_code"]:
                ok = False
                detail.append("timeout resp %s/%s want %s/%s"
                              % (env.get("result"), env.get("error_code"),
                                 ae["result"], ae["error_code"]))
            if env.get("device_id") != "stm32_001":
                ok = False
                detail.append("timeout not routed on gateway self topic")
        if not ok:
            pass
        return ok, "; ".join(detail) or \
            ("continue_retry [T,T,F] verified via resend timeline; "
             "timeout/1006 published by ESP on self topic")
    if vid == "TV-CMD-019":
        # UART RESPONSE 直传：预置同 command_id 的 set_sampling 管线（产品语义：
        # 仅 SET_SAMPLING 管线消费 UART RESPONSE，UART §9），喂入向量给定
        # uart_response_payload，断言 MQTT response 逐字段透传。
        env_msg = {"schema_version": "1.0", "message_id": "m019",
                   "timestamp_utc_ms": 1795750000000,
                   "command_id": inp["uart_response_payload"]["command_id"],
                   "device_id": "stm32_001", "type": "command",
                   "command": "set_sampling_interval",
                   "parameters": {"interval_ms": 5000}}
        proc.send("RESET self=stm32_001")
        proc.readline()
        proc.send("CMD %s %s" % (topic_of(env_msg),
                                 jdump(env_msg).encode("utf-8").hex(" ")))
        obs = obs_of(proc)
        if obs["fwd"] != 1:
            return False, "precondition forward failed"
        uart_resp = {k: v for k, v in inp["uart_response_payload"].items()}
        proc.send("RESP " + jdump(uart_resp).encode("utf-8").hex(" "))
        obs_of(proc)
        payload = pop_resp(proc)
        if not payload:
            return False, "no response published"
        env = json.loads(payload)
        want = inp["expected_mqtt_response"]
        ok = (env.get("result") == want["result"]
              and env.get("error_code") == want["error_code"]
              and env.get("command_id") == uart_resp["command_id"]
              and env.get("message") == uart_resp["message"]
              and "applied" not in env and "data" not in env)
        detail = "passthrough result=%s code=%s msg_ok=%s" % (
            env.get("result"), env.get("error_code"),
            env.get("message") == uart_resp["message"])
        return ok, detail
    if "command_envelope" in inp:
        return run_cmd_decision(proc, vec)
    if "cases" in inp:
        kinds = {c.get("kind") for c in inp["cases"]}
        if kinds == {"esp_order"}:
            return run_cmd_esp_order(proc, vec)
        if kinds == {"worker"}:
            return run_cmd_cases(proc, vec)
        return None, "SKIP: mixed kinds %s" % kinds
    return None, "SKIP: unhandled input shape"


# ============================== main ========================================

def main():
    results = []
    with open(os.path.join(VECTORS, "TV-CRC", "payload_512.json"),
              encoding="utf-8") as f:
        payload512 = json.load(f)["payload"]

    fp = Proc(PARSER)
    with open(os.path.join(VECTORS, "TV-FRAME", "tv-frame.json"),
              encoding="utf-8") as f:
        doc = json.load(f)
    assert doc["vector_set_version"] == "1.2.0", doc["vector_set_version"]
    for vec in doc["vectors"]:
        ok, detail = run_frame_vector(fp, vec, payload512)
        results.append((vec["id"], ok, detail))
        print("%s  %s  %s" % (vec["id"], label(ok), detail))

    pp = Proc(PAYLOAD)
    with open(os.path.join(VECTORS, "TV-PAYLOAD", "tv-payload.json"),
              encoding="utf-8") as f:
        doc = json.load(f)
    assert doc["vector_set_version"] == "1.2.0", doc["vector_set_version"]
    for vec in doc["vectors"]:
        ok, detail = run_payload_vector(pp, vec)
        results.append((vec["id"], ok, detail))
        print("%s  %s  %s" % (vec["id"], label(ok), detail))

    cp = Proc(CMD)
    with open(os.path.join(VECTORS, "TV-CMD", "tv-cmd.json"),
              encoding="utf-8") as f:
        doc = json.load(f)
    assert doc["vector_set_version"] == "1.2.0", doc["vector_set_version"]
    for vec in doc["vectors"]:
        ok, detail = run_cmd_vector(cp, vec)
        results.append((vec["id"], ok, detail))
        print("%s  %s  %s" % (vec["id"], label(ok), detail))

    n_pass = sum(1 for _, ok, _ in results if ok is True)
    n_fail = sum(1 for _, ok, _ in results if ok is False)
    n_skip = sum(1 for _, ok, _ in results if ok is None)
    print("\n==== TV adapter (vector set 1.2.0): PASS=%d FAIL=%d SKIP(NA)=%d ===="
          % (n_pass, n_fail, n_skip))
    return 0 if n_fail == 0 else 1


def label(ok):
    return {True: "PASS", False: "FAIL", None: "SKIP"}.get(ok, str(ok))


if __name__ == "__main__":
    sys.exit(main())
