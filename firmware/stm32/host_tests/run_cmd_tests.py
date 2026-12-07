#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
run_cmd_tests.py — Agent 01 host SIMULATED command/message suite.

Drives the REAL product command handler (command_handler.c) through the
real UART link (uart_link.c) and real TX path (app_tx.c -> frame_encoder),
capturing RESPONSE/DEVICE_INFO/SENSOR_STATUS frames from the stub TX queue
reported by the harness (TXN/TX lines).

Covers: UART_PROTOCOL v1.2 §4.4/§4.5 (command dispatch, applied, drop
rules), MQTT_PROTOCOL §8 (whitelist + exact key sets), DATA_SCHEMA §1/§5
(ID format, integer literals, error codes 0/1001/1002/1003), payload
round-trips for TELEMETRY/HEARTBEAT/DEVICE_INFO/SENSOR_STATUS (§4.1-§4.6).

Run: python -I -B run_cmd_tests.py --exe harness.exe [--out report.md]
"""
import argparse
import binascii
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


class H:
    def __init__(self, exe):
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True,
                                  encoding="utf-8")

    def case(self, cmds):
        p = self.p
        for c in cmds:
            p.stdin.write(c + "\n")
        p.stdin.write("END\n")
        p.stdin.flush()
        res = {"TX": []}
        seen_bo = False
        txn = None
        while True:
            line = p.stdout.readline().strip()
            if not line:
                raise RuntimeError("harness closed early")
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
                continue
            if key == "RING_OVERFLOW":
                seen_bo = True
                if txn is None:
                    # no product TX frames were produced; keep reading until
                    # the TXN line arrives (it always does, value 0)
                    continue
        return res

    def close(self):
        self.p.kill()


def parse_payload(hexs):
    return binascii.unhexlify(hexs).decode("utf-8", "replace")


def jget(payload, key):
    """Extract a top-level value from a payload JSON string (light reader
    using json module on the *validated* product output)."""
    try:
        obj = json.loads(payload)
    except Exception:
        return None
    return obj.get(key)


FAILS = []


def check(name, cond, detail=""):
    if cond:
        print("PASS %s" % name)
        return True
    print("FAIL %s %s" % (name, detail))
    FAILS.append(name)
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default="harness.exe")
    ap.add_argument("--out", default=None)
    args = ap.parse_args()
    h = H(args.exe)

    # ---------- TX round-trip: telemetry payload via product builder ------
    # (app_tx_telemetry is exercised inside APP only; here we verify the
    # COMMAND->RESPONSE side through the full stack, plus payload schema
    # round-trip of RESPONSE/DEVICE_INFO/SENSOR_STATUS.)

    # 1. set_sampling_interval happy path
    r = h.case(["CAP 1024", "CMDDISPATCH 1",
                'CMDJSON {"command_id":"c1","command":"set_sampling_interval",'
                '"parameters":{"interval_ms":8000}} 0'])
    ok = (r.get("TXN") == "1")
    if ok:
        p = parse_payload(r["TX"][0].split("payload=")[1])
        ok = (jget(p, "command_id") == "c1"
              and jget(p, "result") == "success"
              and jget(p, "error_code") == 0
              and isinstance(jget(p, "message"), str) and len(jget(p, "message")) >= 1
              and jget(p, "applied") == {"interval_ms": 8000})
    check("cmd_set_interval_ok", ok, str(r)[:200])

    # 2. bounds: 2000 ok, 1999 -> 1003 + not applied, 3600000 ok, 3600001 -> 1003
    for val, want_code in ((2000, 0), (1999, 1003), (3600000, 0), (3600001, 1003)):
        r = h.case(["CAP 1024", "CMDDISPATCH 1",
                    'CMDJSON {"command_id":"b%d","command":"set_sampling_interval",'
                    '"parameters":{"interval_ms":%d}} 0' % (val, val)])
        p = parse_payload(r["TX"][0].split("payload=")[1]) if r.get("TXN") == "1" else ""
        ok = (jget(p, "error_code") == want_code
              and ((want_code == 0) == (jget(p, "result") == "success"))
              and (jget(p, "applied") == {"interval_ms": val} if want_code == 0
                   else "applied" not in p))
        check("cmd_bounds_%d" % val, ok, p[:120])

    # 3. integer literal enforcement: "5000" / 5000.0 / 5e3 / true -> 1002
    lits = ['"5000"', "5000.0", "5.0e3", "true"]
    for i, lit in enumerate(lits):
        r = h.case(["CAP 1024", "CMDDISPATCH 1",
                    'CMDJSON {"command_id":"l%d","command":"set_sampling_interval",'
                    '"parameters":{"interval_ms":%s}} 0' % (i, lit)])
        p = parse_payload(r["TX"][0].split("payload=")[1]) if r.get("TXN") == "1" else ""
        ok = (jget(p, "error_code") == 1002 and jget(p, "result") == "rejected"
              and "applied" not in p)
        check("cmd_intliteral_%d" % i, ok, p[:120])

    # 4. whitelist + key sets
    cases = [
        ("unknown", '{"command_id":"w1","command":"reboot","parameters":{}}', 1001),
        ("extra_key", '{"command_id":"w2","command":"set_sampling_interval",'
                      '"parameters":{"interval_ms":5000,"x":1}}', 1002),
        ("missing_key", '{"command_id":"w3","command":"set_sampling_interval",'
                        '"parameters":{}}', 1002),
        ("query_with_params", '{"command_id":"w4","command":"get_device_info",'
                              '"parameters":{"x":1}}', 1002),
        ("params_missing", '{"command_id":"w5","command":"get_device_info"}', 1002),
    ]
    for tag, payload, code in cases:
        r = h.case(["CAP 1024", "CMDDISPATCH 1", "CMDJSON %s 0" % payload])
        p = parse_payload(r["TX"][0].split("payload=")[1]) if r.get("TXN") == "1" else ""
        ok = (jget(p, "error_code") == code and jget(p, "result") == "rejected"
              and isinstance(jget(p, "message"), str))
        check("cmd_%s" % tag, ok, p[:120])

    # 5. unusable command_id -> drop: no TX, dropped_frames == 1 per frame
    bad_ids = [
        '{"command":"set_sampling_interval","parameters":{"interval_ms":5000}}',
        '{"command_id":"CMD-1","command":"set_sampling_interval","parameters":{"interval_ms":5000}}',
        '{"command_id":"cmd-1\\n","command":"set_sampling_interval","parameters":{"interval_ms":5000}}',
        '{"command_id":"' + "a" * 33 + '","command":"set_sampling_interval","parameters":{"interval_ms":5000}}',
        '{"command_id":42,"command":"set_sampling_interval","parameters":{"interval_ms":5000}}',
    ]
    r = h.case(["CAP 1024", "CMDDISPATCH 1"] +
               ["CMDJSON %s %d" % (p, i) for i, p in enumerate(bad_ids)])
    ok = (r.get("TXN") == "0"
          and r.get("FRAMES") == "-"
          and r.get("COUNTERS", "").split()[3] == "5")
    check("cmd_bad_id_drops", ok, str(r)[:200])

    # 6. malformed payload -> drop
    r = h.case(["CAP 1024", "CMDDISPATCH 1",
                'CMDJSON {"command_id":"x", broken 0'])
    ok = (r.get("TXN") == "0" and r.get("COUNTERS", "").split()[3] == "1")
    check("cmd_malformed_drop", ok, str(r)[:160])

    # 7. get_device_info -> DEVICE_INFO frame with flattened §4.2 fields
    r = h.case(["CAP 1024", "CMDDISPATCH 1",
                'CMDJSON {"command_id":"q1","command":"get_device_info","parameters":{}} 0'])
    ok = (r.get("TXN") == "1")
    if ok:
        head, pl = r["TX"][0].split("payload=")
        tx_type = int(head.split("type=")[1].split()[0])
        p = parse_payload(pl)
        ok = (tx_type == 0x02
              and jget(p, "device_model") == "STM32F103C8T6"
              and jget(p, "firmware_version") == "1.0.0"
              and jget(p, "protocol_version") == "1.0"
              and jget(p, "device_id") == "stm32_001"
              and jget(p, "capabilities") == {
                  "sampling_interval_min_ms": 2000,
                  "sampling_interval_max_ms": 3600000,
                  "sampling_interval_default_ms": 5000}
              and isinstance(jget(p, "sensors"), list)
              and len(jget(p, "sensors")) == 2)
    check("cmd_get_device_info", ok, str(r)[:300])

    # 8. get_sensor_status -> SENSOR_STATUS frame, no values, codes present
    r = h.case(["CAP 1024", "CMDDISPATCH 1",
                'CMDJSON {"command_id":"q2","command":"get_sensor_status","parameters":{}} 0'])
    ok = (r.get("TXN") == "1")
    if ok:
        head, pl = r["TX"][0].split("payload=")
        tx_type = int(head.split("type=")[1].split()[0])
        p = parse_payload(pl)
        sensors = jget(p, "sensors")
        ok = (tx_type == 0x12
              and "uptime_ms" in p
              and isinstance(sensors, list) and len(sensors) == 2
              and all("error_code" in s for s in sensors)
              and all("values" not in s for s in sensors)
              and sensors[0]["status"] == "ok" and sensors[0]["error_code"] == 0
              and sensors[1]["status"] == "error" and sensors[1]["error_code"] == 2001
              and sensors[1].get("error_message") == "i2c nack")
    check("cmd_get_sensor_status", ok, str(r)[:300])

    # 9. duplicate command_id re-executed (idempotent whitelist, §4.5)
    dup = ('{"command_id":"dup","command":"set_sampling_interval",'
           '"parameters":{"interval_ms":3000}}')
    r = h.case(["CAP 1024", "CMDDISPATCH 1",
                "CMDJSON %s 0" % dup, "CMDJSON %s 1" % dup])
    ok = (r.get("TXN") == "2")
    if ok:
        p0 = parse_payload(r["TX"][0].split("payload=")[1])
        p1 = parse_payload(r["TX"][1].split("payload=")[1])
        ok = (jget(p0, "error_code") == 0 and jget(p1, "error_code") == 0
              and jget(p0, "applied") == {"interval_ms": 3000}
              and jget(p1, "applied") == {"interval_ms": 3000})
        # header sequence increments per frame even for the same command_id
        s0 = int(r["TX"][0].split("seq=")[1].split()[0])
        s1 = int(r["TX"][1].split("seq=")[1].split()[0])
        ok = ok and ((s1 - s0) & 0xFFFF) == 1
    check("cmd_duplicate_id_reexecuted", ok, str(r)[:200])

    # 10. RESPONSE message required + ASCII; applied absent on rejection
    r = h.case(["CAP 1024", "CMDDISPATCH 1",
                'CMDJSON {"command_id":"m1","command":"nope","parameters":{}} 0'])
    p = parse_payload(r["TX"][0].split("payload=")[1]) if r.get("TXN") == "1" else ""
    msg = jget(p, "message")
    ok = (isinstance(msg, str) and 1 <= len(msg) <= 128
          and all(0x20 <= ord(c) <= 0x7E for c in msg)
          and "applied" not in p)
    check("cmd_response_message_required", ok, p[:160])

    # 11. telemetry payload schema round-trip via a sent TELEMETRY frame
    #     (build one the way STM32 would send: verify our decoder accepts
    #     the §4.1 structure produced by the same payload writer used in TX)
    tel = ('{"device_id":"stm32_001","sequence":4294967295,"uptime_ms":1234567,'
           '"sensors":[{"sensor_id":"sensor_001","sensor_type":"DHT22",'
           '"status":"ok","values":{"temperature_c":25.6,"humidity_rh":62.3}},'
           '{"sensor_id":"sensor_002","sensor_type":"BH1750","status":"error",'
           '"error_code":2001,"error_message":"i2c nack","values":{}}]}')
    r = h.case(["CAP 1024", "CMDDISPATCH 0", "PVALID 1", "CMDJSON %s 0" % tel])
    ok = (r.get("EVENTS") == "frame" and r.get("PAYLOAD_OK") == "1"
          and r.get("COUNTERS", "").split()[0] == "0")
    check("payload_telemetry_uint32_wrap_roundtrip", ok, str(r)[:200])

    # 12. CR-T01-4 judge: >255 B frames through the PRODUCT uart_txq
    #     (uint8 counter wrap used to deadlock inside the critical section)
    def txbig(plen):
        pp = h.p
        pp.stdin.write("TXBIG %d\n" % plen)
        pp.stdin.flush()
        line = pp.stdout.readline().strip()
        m = re.match(r"TXCAP pushed=(\d) cap_len=(\d+) frame_len=(\d+) "
                     r"crc_calc=0x([0-9A-Fa-f]+) crc_rx=0x([0-9A-Fa-f]+) "
                     r"first=(.) last=(.)", line)
        if not m:
            return None
        return {
            "pushed": int(m.group(1)), "cap_len": int(m.group(2)),
            "frame_len": int(m.group(3)),
            "crc_ok": m.group(4).upper() == m.group(5).upper(),
            "first": m.group(6), "last": m.group(7),
        }

    ok = True
    for plen, want_cap in ((342, 353), (523 - 11, 523), (255, 266), (256, 267)):
        r = txbig(plen)
        good = (r is not None and r["pushed"] == 1
                and r["cap_len"] == want_cap and r["frame_len"] == want_cap
                and r["crc_ok"] and r["first"] == "A" and r["last"] == "A")
        if not good:
            ok = False
            print("  TXBIG %d -> %r (want cap_len=%d)" % (plen, r, want_cap))
    # over-payload guard: 513 payload is refused (no capture)
    pp = h.p
    pp.stdin.write("TXBIG 513\n")
    pp.stdin.flush()
    line = pp.stdout.readline().strip()
    if line != "TXCAP error bad_len":
        ok = False
        print("  TXBIG 513 -> %r (want TXCAP error bad_len)" % line)
    check("cmd_txq_bigframes_crt01_4", ok)

    # 13. M3 absent/corrupt sensor judge (egress gate): a polluted sample
    #     MUST come out as a §4.1-legal entry (downgraded), so the ESP
    #     accepts the whole TELEMETRY frame instead of dropping it.
    pp = h.p
    pp.stdin.write("TELDIRTY\n")
    pp.stdin.flush()
    line = pp.stdout.readline().strip()
    ok = False
    m = re.match(r"TELDIRTY len=(\d+) payload=([0-9a-fA-F]+) frame=([0-9a-fA-F]+)", line)
    if m:
        try:
            payload = binascii.unhexlify(m.group(2)).decode("utf-8", "replace")
        except binascii.Error as e:
            print("  hex err: %r len=%d (line=%r)" % (m.group(2)[-24:], len(m.group(2)), line))
            raise
        obj = json.loads(payload)
        sen = obj["sensors"][0]
        print("  TELDIRTY decoded sensors[0]:", sen, "| device:", obj.get("device_id"))
        ok = (sen["sensor_id"] == "sensor_corrupt"
              and sen["sensor_type"] == "corrupt"
              and sen["status"] == "error"
              and sen["error_code"] == 2001
              and sen["error_message"] == "corrupt entry"
              and sen["values"] == {}
              and obj["device_id"] == "stm32_001")
        # and the frame must pass the PRODUCT decoder untouched
        r2 = h.case(["CAP 1024", "PVALID 1",
                     "FEED " + m.group(3) + " 0"])
        if r2.get("EVENTS") != "frame" or r2.get("PAYLOAD_OK") != "1":
            print("  r2:", {k: v for k, v in r2.items() if k != "TX"})
        ok = ok and r2.get("EVENTS") == "frame" and r2.get("PAYLOAD_OK") == "1"
    else:
        print("  TELDIRTY bad line: %r" % line)
        ok = False  # no assertion possible without the line
    check("cmd_corrupt_entry_downgraded_m3", ok)

    # 14. CR-T01-51 canonical attribution (primary path): polluted entry
    #     is rewritten to the slot's flash-constant identity + 2001
    pp.stdin.write("INTEG\n")
    pp.stdin.flush()
    line = pp.stdout.readline().strip()
    ok = False
    m = re.match(r"INTEG rewritten=(\d) log=(\S.*) payload=([0-9a-fA-F]+)", line)
    if m:
        payload = binascii.unhexlify(m.group(3)).decode("utf-8", "replace")
        obj = json.loads(payload)
        sen = obj["sensors"][0]
        ok = (m.group(1) == "1"
              and "ent[1]" in m.group(2) and "sensor_002" in m.group(2)
              and sen["sensor_id"] == "sensor_002"          # canonical slot identity
              and sen["sensor_type"] == "BH1750"
              and sen["status"] == "error"
              and sen["error_code"] == 2001
              and sen["error_message"] == "corrupt entry"
              and sen["values"] == {})
    else:
        print("  INTEG bad line: %r" % line)
    check("cmd_integrity_canonical_m3", ok)

    # 15. CR-T01-51-2 STATUS egress gate: polluted smgr entry read by
    #     GET_SENSOR_STATUS must be downgraded by the last-line gate
    pp.stdin.write("STUBMODE 1\n")
    r = h.case(["CAP 1024", "CMDDISPATCH 1",
                'CMDJSON {"command_id":"pol-1","command":"get_sensor_status",'
                '"parameters":{}} 0'])
    pp.stdin.write("STUBMODE 0\n")
    ok = (r.get("TXN") == "1")
    if ok:
        head, pl = r["TX"][0].split("payload=")
        tx_type = int(head.split("type=")[1].split()[0])
        p_status = json.loads(binascii.unhexlify(pl).decode("utf-8", "replace"))
        print("  status frame sensors:", json.dumps(p_status.get("sensors")))
        sensors = p_status.get("sensors", [])
        bh = sensors[1] if len(sensors) > 1 else {}
        ok = (tx_type == 0x12
              and bh.get("sensor_id") == "sensor_corrupt"    # last-line gate
              and bh.get("sensor_type") == "corrupt"
              and bh.get("status") == "error"
              and bh.get("error_code") == 2001
              and "values" not in bh
              and sensors[0].get("sensor_id") == "sensor_001"  # sibling intact
              and sensors[0].get("status") == "ok")
    check("cmd_status_polluted_gate", ok)

    # 16. CR-T01-54-A egress identity guard: the stub stores samples in
    #     TARGET-like non-contiguous entries (driver pointer + state bytes
    #     between samples; entry stride != sizeof(sensor_sample_t)). Both
    #     egress legs must present the REAL slot-1 identity
    #     (sensor_002/BH1750) and no sensor_corrupt anywhere:
    #       - STATUS leg = real product call site (CMDDISPATCH ->
    #         command_handler -> smgr_snapshot -> msg_build_sensor_status)
    #       - TELEMETRY leg = product call-site contract replica
    #         (SMGRTX -> smgr_snapshot -> app_tx_telemetry)
    #     Reverting any egress caller to "smgr_sample(0) as array base"
    #     makes slot 1 read out-of-entry bytes -> gate -> corrupt -> FAIL.
    r = h.case(["CAP 1024", "CMDDISPATCH 1", "SMGRTX",
                'CMDJSON {"command_id":"eg1","command":"get_sensor_status","parameters":{}} 0'])
    ok = (r.get("TXN") == "2" and r.get("SMGRTX") == "n=2")
    if ok:
        ttypes = []
        for tx in r["TX"]:
            head, pl = tx.split("payload=")
            ttypes.append(int(head.split("type=")[1].split()[0], 0))
            p = parse_payload(pl)
            sensors = jget(p, "sensors")
            if not (isinstance(sensors, list) and len(sensors) == 2):
                ok = False
                break
            s1 = sensors[1]
            ok = ok and s1["sensor_id"] == "sensor_002" \
                 and s1["sensor_type"] == "BH1750" \
                 and s1["status"] == "error" \
                 and s1["error_code"] == 2001 \
                 and "sensor_corrupt" not in p
        ok = ok and sorted(ttypes) == [0x01, 0x12]
    check("cmd_egress_identity_crt0154a", ok, str(r)[:300])

    # 17. CR-T01-54-A-2 (REVIEW_T01-009 §3): app_main.c is compiled into
    #     the harness TU; EGTEL/EGSTA drive its static egress callbacks
    #     exactly as the target would (cycle done / status transition).
    #     With the target-like non-contiguous stub storage, reverting
    #     either call site to "smgr_sample(0) as array base" makes slot 1
    #     read out-of-entry bytes -> sensor_corrupt -> FAIL.
    r = h.case(["CAP 1024", "STUBMODE 0", "EGTEL", "EGSTA"])
    ok = (r.get("TXN") == "2" and r.get("EGTEL") == "ok"
          and r.get("EGSTA") == "ok")
    if ok:
        ttypes = []
        for tx in r["TX"]:
            head, pl = tx.split("payload=")
            ttypes.append(int(head.split("type=")[1].split()[0], 0))
            p = parse_payload(pl)
            sensors = jget(p, "sensors")
            if not (isinstance(sensors, list) and len(sensors) == 2):
                ok = False
                break
            s1 = sensors[1]
            ok = ok and s1["sensor_id"] == "sensor_002" \
                 and s1["sensor_type"] == "BH1750" \
                 and "sensor_corrupt" not in p
        ok = ok and sorted(ttypes) == [0x01, 0x12]
    check("cmd_appmain_egress_guard_crt0154a", ok, str(r)[:300])

    # 18. CR-T01-54-A-2 structural guard: source-level invariant over the
    #     egress call sites. Covers app_main.c's APP_Init startup site,
    #     which cannot execute on the host (it dereferences the flash
    #     vector table at 0x08000000). Invariant: in app/ — except
    #     sensor_manager.* which owns the storage — every smgr_sample(
    #     occurrence must be the sanctioned single-element form
    #     "const sensor_sample_t *x = smgr_sample(...);". Feeding an
    #     egress builder from smgr_sample(0) (the CR-T01-54 bug) is an
    #     argument-position use and is flagged. Residual limitation,
    #     documented in RPT-T01-010: a pointer variable assigned from
    #     smgr_sample(...) and THEN passed as an array base passes this
    #     form rule; the two behaviorally-compiled call sites are covered
    #     against that shape by case 17 regardless.
    import os
    scan_ok = True
    scan_det = []
    app_dir = os.path.normpath(os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "app"))
    for root, _dirs, files in os.walk(app_dir):
        for fn in files:
            if not fn.endswith((".c", ".h")):
                continue
            if fn in ("sensor_manager.c", "sensor_manager.h"):
                continue
            fpath = os.path.join(root, fn)
            with open(fpath, "r", encoding="utf-8", errors="replace") as f:
                src = f.read()
            src = re.sub(r"/\*.*?\*/", " ", src, flags=re.S)   # block comments
            src = re.sub(r"//[^\n]*", " ", src)                # line comments
            for m in re.finditer(r"smgr_sample\s*\(\s*[^)]", src):
                before = src[:m.start()]
                if not re.search(r"const\s+sensor_sample_t\s*\*\s*\w+\s*=\s*$",
                                 before):
                    line_no = src.count("\n", 0, m.start()) + 1
                    scan_ok = False
                    scan_det.append("%s:%d" % (
                        os.path.relpath(fpath, app_dir), line_no))
    check("src_egress_basescan_crt0154a", scan_ok, "; ".join(scan_det))

    # 16. CR-T01-52 stack guard semantics (fill/scan watermark)
    pp.stdin.write("STACKGUARD\n")
    pp.stdin.flush()
    l1 = pp.stdout.readline().strip()
    l2 = pp.stdout.readline().strip()
    print("  SG l1=%r l2=%r" % (l1, l2))
    ok = (l1 == "SG used=100 (expect 100)" and
          l2 == "SG untouched_used=0 (expect 0)")
    check("cmd_stackguard_semantics", ok)

    h.close()

    n = 0
    lines = ["# Agent 01 host SIMULATED command/message suite", ""]
    for name in [
        "cmd_set_interval_ok",
        "cmd_bounds_2000", "cmd_bounds_1999", "cmd_bounds_3600000", "cmd_bounds_3600001",
        "cmd_intliteral_0", "cmd_intliteral_1", "cmd_intliteral_2", "cmd_intliteral_3",
        "cmd_unknown", "cmd_extra_key", "cmd_missing_key",
        "cmd_query_with_params", "cmd_params_missing",
        "cmd_bad_id_drops", "cmd_malformed_drop",
        "cmd_get_device_info", "cmd_get_sensor_status",
        "cmd_duplicate_id_reexecuted", "cmd_response_message_required",
        "payload_telemetry_uint32_wrap_roundtrip",
        "cmd_txq_bigframes_crt01_4",
        "cmd_corrupt_entry_downgraded_m3",
        "cmd_integrity_canonical_m3",
        "cmd_status_polluted_gate",
        "cmd_egress_identity_crt0154a",
        "cmd_appmain_egress_guard_crt0154a",
        "src_egress_basescan_crt0154a",
        "cmd_stackguard_semantics",
    ]:
        n += 1
    npass = n - len(FAILS)
    lines.append("total=%d PASS=%d FAIL=%d" % (n, npass, len(FAILS)))
    lines.append("")
    if FAILS:
        lines.append("Failed: " + ", ".join(FAILS))
    text = "\n".join(lines) + "\n"
    print(text)
    if args.out:
        with open(args.out, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    return 0 if not FAILS else 1


if __name__ == "__main__":
    sys.exit(main())
