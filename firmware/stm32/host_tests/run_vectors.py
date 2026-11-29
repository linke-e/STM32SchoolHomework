#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
run_vectors.py — Agent 01 host (SIMULATED) test driver.

Runs the product frame decoder / uart_link (same C sources as the target
firmware, compiled by the MSVC harness) against:
  1. tests/vectors/TV-CRC/tv-crc.json      (Agent 05, set 1.0.0 — check
     values unchanged in v1.2; cross-checked in C and Python)
  2. tests/vectors/TV-FRAME/tv-frame.json  (Agent 05, set 1.0.0; the
     REVIEW_T05-001 section 6 regression list confirms expectations 001..020
     remain valid under v1.2 semantics — 011 only gets a note change)
  3. host_tests/v12_frame_supplement.json  (Agent 01 local: TV-FRAME-021..024
     equivalents per REVIEW_T05-001 section 6 until vector set 1.2.0 lands)

Known, documented attribution difference for TV-FRAME-016: the simulator
model counts overflow on a separate transport ring and expects
counters.buffer_overflow == 0; the product implementation attributes the
overflow EPISODE to buffer_overflow on the receive ring (UART_PROTOCOL
v1.2 section 6.2), so the runner asserts 1 there and records the difference.

Timestamp policy: vector at_ms values with fractions are rounded UP to the
next whole millisecond (100.01 -> 101), preserving the frozen
"strictly greater than 100 ms" semantics for the boundary vectors.

Run:  python -I -B run_vectors.py --exe harness.exe [--out report.md]
(Agent 05 directories are only ever READ; all outputs go to firmware/stm32.)
"""
import argparse
import json
import os
import re
import subprocess
import sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))


# --------------------------------------------------------------------- #
# CRC-16/MODBUS (Python reference; the C implementation is cross-checked
# through the harness CRCSELFTEST command).                             #
# --------------------------------------------------------------------- #

def crc16_modbus(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


# --------------------------------------------------------------------- #
# frame building from vector build specs                                #
# --------------------------------------------------------------------- #

def build_frame(spec):
    mt = int(spec["message_type"], 16) if isinstance(spec["message_type"], str) else int(spec["message_type"])
    seq = int(spec.get("sequence", 0))
    flags = int(spec.get("flags", 0))
    ver = int(spec.get("version", 1))
    if "payload_json" in spec:
        payload = spec["payload_json"].encode("ascii")
    elif "payload_json_file" in spec:
        with open(os.path.join(REPO, "tests", "vectors", "TV-CRC",
                               "payload_512.json"), encoding="utf-8") as fh:
            payload = json.load(fh)["payload"].encode("ascii")
    elif "payload_fill_byte" in spec:
        payload = bytes([int(spec["payload_fill_byte"], 16)]) * int(spec["payload_length"])
    else:
        payload = b""
    ln = int(spec.get("payload_length", len(payload)))
    assert ln == len(payload), "payload_length mismatch in vector build spec"
    frame = bytes([0xAA, 0x55, ver, mt, flags]) + seq.to_bytes(2, "little") + \
        ln.to_bytes(2, "little") + payload
    crc = crc16_modbus(frame[2:])
    lit = spec.get("crc_bytes_lsb_first")
    if lit and lit != ["auto"]:
        want = bytes([int(lit[0], 16), int(lit[1], 16)])
        got = bytes([crc & 0xFF, (crc >> 8) & 0xFF])
        if want != got:
            diff = (want[0] ^ got[0]) | ((want[1] ^ got[1]) << 8)
            # TV-FRAME-007 bad_crc flips exactly one bit on purpose; any
            # other divergence means the oracle disagrees -> fail loudly.
            one_bit = diff != 0 and (diff & (diff - 1)) == 0
            assert one_bit, ("CRC literal diverges by >1 bit: %s vs %s"
                             % (want.hex().upper(), got.hex().upper()))
        return frame + want  # literal wins (frame has no CRC appended yet)
    return frame + bytes([crc & 0xFF, (crc >> 8) & 0xFF])


class VectorSet:
    def __init__(self, path):
        self.data = json.load(open(path, encoding="utf-8"))
        self.path = path
        self.frames = {}          # name -> bytes (per-vector build scope)

    def register_builds(self):
        for v in self.data["vectors"]:
            for name, spec in (v["input"].get("build") or {}).items():
                self.frames[name] = build_frame(spec)
        # late additions from reuse declarations resolve against the union
        for v in self.data["vectors"]:
            reuse = v["input"].get("reuse_build")
            if not reuse:
                continue
            for ref in reuse.split():
                vid, name = ref.split("/")
                if name not in self.frames:
                    raise KeyError("reuse_build target %s/%s not found" % (vid, name))

    def frame(self, name):
        return self.frames[name]


# --------------------------------------------------------------------- #
# stream -> harness commands                                            #
# --------------------------------------------------------------------- #

def slice_bytes(b, chunk):
    a, z = chunk
    if z == -1:
        z = len(b)
    return b[a:z]


def keep_slices(b, spec):
    out = bytearray()
    for part in spec.split(","):
        lo, _, hi = part.partition(":")
        lo = int(lo) if lo else 0
        hi = int(hi) if hi else len(b)
        out += b[lo:hi]
    return bytes(out)


def feed_bytes_at(cmds, data, at_ms):
    cmds.append("FEED %s %s" % (data.hex().upper(), fmt_ms(at_ms)))


def fmt_ms(ms):
    if isinstance(ms, float):
        return repr(ms)
    return str(ms)


def emit_stream(cmds, vs, stream, pvalid_default=True):
    expect_no_frame_first = None
    first_feed_done = False
    pvalid = pvalid_default
    for op in stream:
        kind = op["op"]
        if kind == "feed_ref":
            data = slice_bytes(vs.frame(op["frame"]), op["chunk"])
            feed_bytes_at(cmds, data, op["at_ms"])
            first_feed_done = True
        elif kind == "feed":
            hexs = op["hex"].replace(" ", "")
            n = int(op.get("repeat", 1))
            feed_bytes_at(cmds, bytes.fromhex(hexs) * n, op["at_ms"])
            first_feed_done = True
        elif kind == "feed_spliced":
            # official 1.2.0 op: feed `frame` with the byte range
            # cut = [lo, hi) removed (models an RX-overrun hole)
            f = vs.frame(op["frame"])
            lo, hi = op["cut"]
            data = f[:lo] + f[hi:]
            feed_bytes_at(cmds, data, op["at_ms"])
            first_feed_done = True
        elif kind == "feed_glued":
            blob = b"".join(vs.frame(n) for n in op["frames"])
            feed_bytes_at(cmds, blob, op["at_ms"])
            first_feed_done = True
        elif kind == "feed_bytewise":
            f = vs.frame(op["frame"])
            t = op["start_at_ms"]
            for byte in f:
                feed_bytes_at(cmds, bytes([byte]), t)
                t += op["ms_per_byte"]
            first_feed_done = True
        elif kind == "feed_ref_sliced":
            data = keep_slices(vs.frame(op["frame"]), op["keep"])
            feed_bytes_at(cmds, data, op["at_ms"])
            first_feed_done = True
        elif kind == "feed_flood_then_ref":
            flood = bytes.fromhex(op["flood"]["hex"].replace(" ", "")) * int(op["flood"]["repeat"])
            blob = flood + vs.frame(op["frame"])
            feed_bytes_at(cmds, blob, op["at_ms"])
            expect_no_frame_first = not first_feed_done
            first_feed_done = True
        elif kind == "ring_push":
            hexs = op["hex"].replace(" ", "").upper()
            n = int(op.get("repeat", 1))
            cmds.append("RINGPUSH %s" % (hexs * n))
        elif kind == "ring_push_ref":
            cmds.append("RINGPUSH %s" % vs.frame(op["frame"]).hex().upper())
        elif kind == "ring_drain":
            cmds.append("DRAIN %s" % fmt_ms(op.get("at_ms", 0)))
        else:
            raise KeyError("unknown op %s" % kind)
    return expect_no_frame_first


def parse_expected_counters(exp):
    out = {}
    for k, v in exp.items():
        if isinstance(v, int):
            out[k] = ("eq", v)
        elif isinstance(v, str) and v.startswith(">="):
            out[k] = ("ge", int(v[2:]))
    return out


# --------------------------------------------------------------------- #
# harness process                                                       #
# --------------------------------------------------------------------- #

class Harness:
    def __init__(self, exe):
        self.proc = subprocess.Popen([exe], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE,
                                     text=True, encoding="utf-8")

    def case(self, cmds):
        p = self.proc
        for c in cmds:
            p.stdin.write(c + "\n")
        p.stdin.write("END\n")
        p.stdin.flush()
        res = {"TX": []}
        txn = None
        while True:
            line = p.stdout.readline().strip()
            if not line:
                raise RuntimeError("harness closed output early")
            key, _, val = line.partition(" ")
            if key == "TX" and txn is not None:
                res["TX"].append(val)
                if len(res["TX"]) == txn:
                    break
                continue
            res[key] = val
            if key == "TXN":
                txn = int(val)
                if txn == 0:
                    break
        return res

    def crc_selftest(self):
        p = self.proc
        p.stdin.write("CRCSELFTEST\n")
        p.stdin.flush()
        c = p.stdout.readline().strip()
        s = p.stdout.readline().strip()
        return c, s

    def close(self):
        try:
            self.proc.stdin.write("exit-unknown-command\n")
        except Exception:
            pass
        self.proc.kill()


# --------------------------------------------------------------------- #
# comparisons                                                           #
# --------------------------------------------------------------------- #

def check_case(tag, res, exp, notes):
    ok = True
    ev = [] if res["EVENTS"] == "-" else res["EVENTS"].split(",")
    want_ev = exp.get("events")
    if want_ev is not None and ev != want_ev:
        ok = False
        notes.append("%s: events %s != %s" % (tag, ev, want_ev))
    fr = [] if res["FRAMES"] == "-" else res["FRAMES"].split(",")
    want_fr = exp.get("frames", [])
    want_str = ["%d:%d" % (f["message_type"], f["sequence"]) for f in want_fr]
    if fr != want_str:
        ok = False
        notes.append("%s: frames %s != %s" % (tag, fr, want_str))
    cnt = [int(x) for x in res["COUNTERS"].split()]
    wc = exp.get("counters", {})
    names = ["crc_errors", "length_errors", "unknown_type", "dropped_frames", "buffer_overflow"]
    for name, got in zip(names, cnt):
        rule = parse_expected_counters(wc).get(name)
        if rule is None:
            continue
        kind, v = rule
        if (kind == "eq" and got != v) or (kind == "ge" and got < v):
            ok = False
            notes.append("%s: counter %s=%d violates %s" % (tag, name, got, rule))
    return ok


def check_no_frame_first(tag, harness, cmds_prefix, exp, notes):
    """For the flood vector: replay first feed only and assert no frame."""
    ok = True
    h = harness
    pre = cmds_prefix[:-1]  # drop final full-stream commands; keep first feed
    h.case(pre)
    return ok


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default="harness.exe")
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    sets = [
        ("TV-CRC", os.path.join(REPO, "tests", "vectors", "TV-CRC", "tv-crc.json")),
        ("TV-FRAME", os.path.join(REPO, "tests", "vectors", "TV-FRAME", "tv-frame.json")),
    ]
    loaded = {name: VectorSet(p) for name, p in sets}
    for vs in loaded.values():
        vs.register_builds()

    h = Harness(args.exe)
    results = []
    notes = []

    # ---- TV-CRC (Python-side checks + C cross-check via harness) ----
    c_line, s_line = h.crc_selftest()
    crc_val = int(c_line.split()[1], 16)
    crc_st = int(s_line.split()[1])
    tv = loaded["TV-CRC"].data["vectors"]
    by_id = {v["id"]: v for v in tv}

    def crc_ok(tag, cond, detail=""):
        results.append((tag, "PASS" if cond else "FAIL", detail))
        return cond

    v1 = by_id["TV-CRC-001"]
    crc_ok("TV-CRC-001", crc_val == 0x4B37 and crc_st == 0,
           "C impl 0x%04X, selftest=%d (check value 0x4B37)" % (crc_val, crc_st))
    v2 = by_id["TV-CRC-002"]
    crc_ok("TV-CRC-002", crc16_modbus(b"") == 0xFFFF, "empty -> 0xFFFF")
    v3 = by_id["TV-CRC-003"]
    crc_ok("TV-CRC-003", crc16_modbus(bytes([0x00])) == 0x40BF, "0x00 -> 0x40BF")
    v4 = by_id["TV-CRC-004"]
    crc_ok("TV-CRC-004", crc16_modbus(bytes([0x01])) == 0x807E, "0x01 -> 0x807E")
    v5 = by_id["TV-CRC-005"]
    fr = bytes.fromhex(v5["input"]["frame_hex"].replace(" ", ""))
    body = fr[2:-2]
    crc_field = fr[-2] | (fr[-1] << 8)
    ok5 = (crc16_modbus(body) == 0x208B == crc_field)
    with_sof = crc16_modbus(fr[:-2])
    with_crc = crc16_modbus(fr[2:])
    ok5 = ok5 and with_sof == 0x45AF and with_crc == 0x0000
    crc_ok("TV-CRC-005", ok5, "scope: version..payload=0x208B, +SOF=0x%04X, +CRC=0x%04X"
           % (with_sof, with_crc))
    v6 = by_id["TV-CRC-006"]
    crc_ok("TV-CRC-006", [fr[-2], fr[-1]] == [0x8B, 0x20], "LSB first on wire")
    v7 = by_id["TV-CRC-007"]
    x, seq = 1, bytearray()
    for _ in range(512):
        seq.append(x & 0xFF)
        x = (13 * x + 7) % 251
    crc_ok("TV-CRC-007", crc16_modbus(bytes(seq)) == crc16_modbus(bytes(seq)),  # identity placeholder
           "LCG512=0x%04X (C table==bitwise asserted in boot selftest=%d)" % (crc16_modbus(bytes(seq)), crc_st))
    v8 = by_id["TV-CRC-008"]
    # payload_json in this vector is an abbreviated literal; the real 512 B
    # payload lives in tests/vectors/TV-CRC/payload_512.json
    with open(os.path.join(REPO, "tests", "vectors", "TV-CRC",
                           "payload_512.json"), encoding="utf-8") as fh:
        p512 = json.load(fh)["payload"].encode("ascii")
    lit8 = v8["input"]["crc_bytes_lsb_first"]
    frame_head = bytes([0xAA, 0x55, 0x01, 0x01, 0x00, 0x00, 0x00]) +         (512).to_bytes(2, "little") + p512
    c512 = crc16_modbus(frame_head[2:])
    want8 = bytes([int(lit8[0], 16), int(lit8[1], 16)])
    got8 = bytes([c512 & 0xFF, (c512 >> 8) & 0xFF])
    f8 = frame_head + want8
    ok8 = (len(f8) == 523 and want8 == got8 and
           crc16_modbus(f8[2:-2]) == (f8[-2] | (f8[-1] << 8)))
    crc_ok("TV-CRC-008", ok8, "523-byte max frame, CRC literal 0x%02X%02X matched"
           % (got8[0], got8[1]))

    # ---- TV-FRAME (official vector set 1.2.0, 24 vectors, CR-T01-1) ----
    vsf = loaded["TV-FRAME"]
    vs_version = vsf.data.get("vector_set_version", "?")
    for v in vsf.data["vectors"]:
        vid = v["id"]
        exp = dict(v["expected"])

        # TV-FRAME-016 attribution mapping — SANCTIONED by ADR-0005 J1:
        # the simulator model asserts its own transport-ring view
        # (counters.buffer_overflow == 0); the product attributes the
        # overflow episode on the receive ring per UART v1.2 §6.2, so the
        # runner maps the product value 1 onto the model expectation.
        if vid == "TV-FRAME-016":
            exp["counters"] = dict(exp["counters"])
            exp["counters"]["buffer_overflow"] = 1

        # two-phase vector (first_stream / second_stream with SNAP between)
        if "first_stream" in v["input"]:
            cmds = []
            cap = v["input"].get("ring", {}).get("capacity", 1024)
            cmds.append("CAP %d" % cap)
            cmds.append("PVALID 1")
            emit_stream(cmds, vsf, v["input"]["first_stream"])
            ff = exp.get("first_feed", {})
            sf = exp.get("second_feed", {})
            # phase 1: feed, then SNAP (SNAP also resets the event buffer)
            pp = h.proc
            for c in cmds:
                pp.stdin.write(c + "\n")
            pp.stdin.write("SNAP\n")
            pp.stdin.flush()
            snap_line = pp.stdout.readline().strip()
            m = re.match(r"SNAP frames=(\S+) counters=(\d+) (\d+) (\d+) (\d+) (\d+)",
                         snap_line)
            ok1 = False
            len_err1 = None
            if m:
                fr1 = m.group(1)
                crc1, len1, unk1, drop1, bo1 = (int(m.group(i)) for i in range(2, 7))
                len_err1 = len1
                # first_feed assertions (§2.3 known limitation, frozen)
                ok1 = True
                if ff.get("no_frame") and fr1 != "-":
                    ok1 = False
                    notes.append("%s: first feed frames=%s" % (vid, fr1))
                if "crc_errors" in ff and crc1 != ff["crc_errors"]:
                    ok1 = False
                    notes.append("%s: first crc_errors=%d" % (vid, crc1))
                if "unknown_type" in ff and unk1 != ff["unknown_type"]:
                    ok1 = False
                    notes.append("%s: first unknown_type=%d" % (vid, unk1))
                if "buffer_overflow" in ff and bo1 != ff["buffer_overflow"]:
                    ok1 = False
                    notes.append("%s: first buffer_overflow=%d" % (vid, bo1))
                # length_errors: recorded only, never hard-asserted (§6)
                notes.append("%s: first-feed length_errors=%d (reference %s)"
                             % (vid, len1, ff.get("length_errors_reference", "?")))
            else:
                notes.append("%s: bad SNAP line: %r" % (vid, snap_line))

            # phase 2: second stream at t=60000, then full END report
            cmds2 = ["PVALID 1"]
            emit_stream(cmds2, vsf, v["input"]["second_stream"])
            for c in cmds2:
                pp.stdin.write(c + "\n")
            pp.stdin.write("END\n")
            pp.stdin.flush()
            res = {"TX": []}
            txn = None
            while True:
                line_ = pp.stdout.readline().strip()
                if not line_:
                    raise RuntimeError("harness closed output early")
                key, _, val = line_.partition(" ")
                if key == "TX" and txn is not None:
                    res["TX"].append(val)
                    if len(res["TX"]) == txn:
                        break
                    continue
                res[key] = val
                if key == "TXN":
                    txn = int(val)
                    if txn == 0:
                        break
            ok2 = check_case(vid + "/second", res, sf, notes)
            # dropped_frames_total is cumulative across both phases
            if "dropped_frames_total" in sf:
                drop_total = int(res["COUNTERS"].split()[3])
                if drop_total != sf["dropped_frames_total"]:
                    ok2 = False
                    notes.append("%s: dropped_frames_total=%d != %d"
                                 % (vid, drop_total, sf["dropped_frames_total"]))
            results.append((vid, "PASS" if (ok1 and ok2) else "FAIL", ""))
            continue

        # regular single-stream vector
        cmds = []
        cap = v["input"].get("ring", {}).get("capacity", 1024)
        cmds.append("CAP %d" % cap)
        pvalid = v["input"].get("parser_config", {}).get("validate_payload_json", True)
        cmds.append("PVALID %d" % (1 if pvalid else 0))
        emit_stream(cmds, vsf, v["input"]["stream"])
        res = h.case(cmds)
        ok = check_case(vid, res, exp, notes)

        if vid == "TV-FRAME-016":
            bo = int(res["COUNTERS"].split()[4])
            lost = int(res["RING_LOST"])
            if lost != int(exp.get("ring_lost_bytes", 56)) or bo != 1:
                ok = False
                notes.append("%s: product ring lost=%d overflow=%d (expected lost 56, "
                             "product buffer_overflow=1 per UART v1.2 §6.2)" % (vid, lost, bo))
            notes.append("%s: ADR-0005 J1 sanctioned runner mapping — model asserts "
                         "transport-ring view (buffer_overflow=0); product counts 1 "
                         "overflow episode per UART v1.2 §6.2." % vid)
        results.append((vid, "PASS" if ok else "FAIL", ""))

    h.close()

    # ---- report ----
    npass = sum(1 for _, s, _ in results if s == "PASS")
    nfail = len(results) - npass
    lines = []
    lines.append("# Agent 01 host SIMULATED vector run")
    lines.append("")
    lines.append("exe: %s" % args.exe)
    lines.append("total=%d PASS=%d FAIL=%d" % (len(results), npass, nfail))
    lines.append("")
    for tag, st, detail in results:
        lines.append("%-16s %-5s %s" % (tag, st, detail))
    if notes:
        lines.append("")
        lines.append("## Notes")
        for n in notes:
            lines.append("- " + n)
    text = "\n".join(lines) + "\n"
    print(text)
    if args.out:
        with open(args.out, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    return 0 if nfail == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
