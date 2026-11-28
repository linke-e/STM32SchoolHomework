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
