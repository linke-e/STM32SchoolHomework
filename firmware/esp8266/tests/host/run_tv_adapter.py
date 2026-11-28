# -*- coding: utf-8 -*-
"""run_tv_adapter.py — TV 向量适配器（Agent 02 宿主测试）。

把 Agent 05 的机器可读向量（tests/vectors/TV-FRAME、TV-PAYLOAD、TV-CRC）
经 stdin/stdout 协议喂入本固件的宿主编译产物（parser_cli.exe / payload_cli.exe），
按向量字面期望断言。本适配器只搬运字节，**不重实现协议**——被测对象是
firmware/esp8266/src/core 的 C++ 实现。

约定与偏差（如实记录）：
- 向量集 1.0.0 基于 v1.1；本固件按 v1.2 实现。已判定的行为差异按
  EXPECTED_DIFF(v1.2) 记录（如 TV-PAYLOAD-033 RESPONSE.message 必填翻转），
  其余差异 = FAIL（实现缺陷或对 v1.2 误读）。
- at_ms 为分数毫秒时向上取整为整毫秒（保持 >100 ms 边界语义：100.01→101
  仍触发；0.5 ms 间隔仍远小于阈值）。判据原型为浮点毫秒，语义等价。

运行：python -B run_tv_adapter.py（宿主二进制需先经 build_host_tests.bat 构建）
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
VECTORS = os.path.join(REPO, "tests", "vectors")
PARSER = os.path.join(HERE, "build", "parser_cli.exe")
PAYLOAD = os.path.join(HERE, "build", "payload_cli.exe")

# v1.2 已裁决翻转的 v1.0.0 向量（依据：ADR-0003 / REVIEW_T05-001 §5 CR-05）
EXPECTED_DIFF = {
    # v1.1 判 RESPONSE.message 可选；v1.2 改为必填（J3/Q3）→ 期望翻转
    "TV-PAYLOAD-033": "v1.2: RESPONSE.message 必填 → invalid 才是正确行为",
}


class Proc:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True,
                                  encoding="utf-8", bufsize=1)

    def send(self, line):
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()

    def readline(self):
        return self.p.stdout.readline().strip()


def hexb(s):
    return "".join(s.split())


def build_frames(spec, builds, payload512):
    """根据向量 input.build/input.reuse_build 生成 {name: frame_bytes}。"""
    out = dict(builds)
    reuse = spec.get("reuse_build")
    if reuse:
        for ref in reuse.split():
            fname, key = ref.split("/", 1)
            src = VEC_BUILDS.get(fname)
            if src is None:
                other_path = os.path.join(VECTORS, "TV-FRAME", "tv-frame.json")
                with open(other_path, encoding="utf-8") as f:
                    other_doc = json.load(f)
                src = {}
                for v in other_doc["vectors"]:
                    src.update(compile_build(v["input"].get("build", {}), payload512))
                VEC_BUILDS[fname] = src
            out[key] = src[key]
    return out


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
        # 构造 CRC 与向量字面值交叉核对（判据同款自检）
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


# ---- Python 侧 CRC（仅用于构造帧字节与交叉核对，非被测对象）----------------
def crc16_modbus_py(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc & 0xFFFF


def norm_ms(at_ms):
    """分数毫秒向上取整（保持 >100ms 边界语义）。"""
    if float(at_ms) == int(at_ms):
        return int(at_ms)
    return int(at_ms) + 1


def run_frame_vector(proc, vec, payload512):
    global VEC_BUILDS
    inp = vec["input"]
    builds = compile_build(inp.get("build", {}), payload512)
    builds = build_frames(inp, builds, payload512)
    pc = inp.get("parser_config") or {}
    ring = inp.get("ring")
    lines = []
    lines.append("RESET")
    lines.append("CONFIG VALIDATE %d" % (1 if pc.get("validate_payload_json", True) else 0))
    if ring:
        lines.append("RING %d" % ring["capacity"])
    events = []
    ring_ovf = 0
    ring_lost = 0
    counters = None
    for op in inp["stream"]:
        kind = op["op"]
        if kind in ("feed",):
            lines.append("T %d" % norm_ms(op["at_ms"]))
            lines.append("F " + hexb(op["hex"]))
        elif kind == "feed_ref":
            fb = builds[op["frame"]]
            s, e = op["chunk"]
            if e < 0:
                e = len(fb)
            lines.append("T %d" % norm_ms(op["at_ms"]))
            lines.append("F " + fb[s:e].hex(" "))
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
    lines.append("END")
    for ln in lines:
        proc.send(ln)
    got_events = []
    got_frames = []
    got_counters = None
    got_ring_ovf = None
    got_ring_lost = None
    while True:
        ln = proc.readline()
        if not ln:
            break
        if ln.startswith("EV "):
            parts = ln.split()
            got_events.append(parts[1])
            if parts[1] == "frame":
                got_frames.append({"message_type": int(parts[2]),
                                   "sequence": int(parts[3])})
        elif ln.startswith("CNT "):
            p = ln.split()
            got_counters = {k: int(v) for k, v in
                            zip(["crc_errors", "length_errors", "unknown_type",
                                 "dropped_frames", "buffer_overflow"], p[1:])}
        elif ln.startswith("RINGOVF "):
            got_ring_ovf = int(ln.split()[1])
        elif ln.startswith("RINGLOST "):
            got_ring_lost = int(ln.split()[1])
            break
    exp = vec["expected"]
    ok = True
    detail = []
    want_events = exp["events"]
    if got_events != want_events:
        ok = False
        detail.append("events got=%s want=%s" % (got_events, want_events))
    if "frames" in exp and got_frames != exp["frames"]:
        ok = False
        detail.append("frames got=%s want=%s" % (got_frames, exp["frames"]))
    if got_counters != exp["counters"]:
        ok = False
        detail.append("counters got=%s want=%s" % (got_counters, exp["counters"]))
    if ring:
        if "ring_overflow_events" in exp and got_ring_ovf != exp["ring_overflow_events"]:
            ok = False
            detail.append("ringovf got=%s want=%s" % (got_ring_ovf,
                                                      exp["ring_overflow_events"]))
        if "ring_lost_bytes" in exp and got_ring_lost != exp["ring_lost_bytes"]:
            ok = False
            detail.append("ringlost got=%s want=%s" % (got_ring_lost,
                                                       exp["ring_lost_bytes"]))
    return ok, "; ".join(detail) or "as expected"


def run_payload_vector(proc, vec):
    inp = vec["input"]
    mt = int(inp.get("message_type", "0"), 16)
    pj = inp.get("payload_json")
    if pj is not None:
        data = pj.encode("utf-8")
    else:
        data = bytes.fromhex(hexb(inp["payload_bytes_hex"]))
    proc.send("V %02X %s" % (mt, data.hex(" ")))
    valid = int(proc.readline().split()[1])
    warn = int(proc.readline().split()[1])
    err = proc.readline()[4:]
    want_valid = 1 if vec["expected"]["valid"] else 0
    ok = valid == want_valid
    detail = "valid got=%d want=%d warn=%d err=%s" % (valid, want_valid, warn, err)
    return ok, detail


def main():
    results = []
    with open(os.path.join(VECTORS, "TV-CRC", "payload_512.json"), encoding="utf-8") as f:
        payload512 = json.load(f)["payload"]

    fp = Proc(PARSER)
    with open(os.path.join(VECTORS, "TV-FRAME", "tv-frame.json"), encoding="utf-8") as f:
        doc = json.load(f)
    for vec in doc["vectors"]:
        ok, detail = run_frame_vector(fp, vec, payload512)
        results.append((vec["id"], ok, detail))
        print("%s  %s  %s" % (vec["id"], "PASS" if ok else "FAIL", detail))

    pp = Proc(PAYLOAD)
    with open(os.path.join(VECTORS, "TV-PAYLOAD", "tv-payload.json"), encoding="utf-8") as f:
        doc = json.load(f)
    for vec in doc["vectors"]:
        if "payload_json" not in vec["input"] and "payload_bytes_hex" not in vec["input"]:
            results.append((vec["id"], None, "SKIP: no payload input (structure differs)"))
            continue
        ok, detail = run_payload_vector(pp, vec)
        if not ok and vec["id"] in EXPECTED_DIFF:
            results.append((vec["id"], "EXPECTED_DIFF", EXPECTED_DIFF[vec["id"]] + " | " + detail))
            print("%s  EXPECTED_DIFF  %s" % (vec["id"], detail))
        else:
            results.append((vec["id"], ok, detail))
            print("%s  %s  %s" % (vec["id"], "PASS" if ok else "FAIL", detail))

    n_pass = sum(1 for _, ok, _ in results if ok is True)
    n_fail = sum(1 for _, ok, _ in results if ok is False)
    n_diff = sum(1 for _, ok, _ in results if ok == "EXPECTED_DIFF")
    n_skip = sum(1 for _, ok, _ in results if ok is None)
    print("\n==== TV adapter: PASS=%d FAIL=%d EXPECTED_DIFF=%d SKIP=%d ===="
          % (n_pass, n_fail, n_diff, n_skip))
    return 0 if n_fail == 0 else 1


if __name__ == "__main__":
    VEC_BUILDS = {}
    sys.exit(main())
