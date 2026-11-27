# -*- coding: utf-8 -*-
# Evidence attachment of docs/reports/REVIEW_T05-001_o1.md (Agent 00 review of Agent 05 O1 delivery).
# Read-only against the repository: probes only import Agent 05's reference implementation / fixture.
# Run from any directory:  python -I <script>
"""Agent 00: compare rule A (skip whole failed frame) vs rule B (rescan after SOF) with realistic timing.

Uses Agent 05's parser (rule A) and the RescanParser prototype (rule B) from probe_resync.py.
Each scenario is fed as one chunk at t=0, then a fresh frame at t=60000 ms (next heartbeat) to show recovery.
"""
import os
REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), *[".."] * 4))
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO_ROOT, "tools", "simulators"))
from protocol.frame import UartFrameParser, build_frame
import ev_resync_prototype as probe_resync  # noqa: F401  (defines RescanParser)

HB = {"device_id": "stm32_001", "uptime_ms": 123}
REAL = build_frame(0x03, HB, sequence=7)
NEXT = build_frame(0x03, HB, sequence=8)
A_frame = bytearray(build_frame(0x01, {"device_id": "stm32_001", "sequence": 1001, "uptime_ms": 1, "sensors": [
    {"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok",
     "values": {"temperature_c": 25.6, "humidity_rh": 62.3}}]}, sequence=10))


def scenario(name, first_chunk):
    for label, cls in (("A", UartFrameParser), ("B", probe_resync.RescanParser)):
        p = cls()
        ev1 = [e.kind for e in p.feed(first_chunk, 0)]
        ev2 = [e.kind for e in p.feed(NEXT, 60000)]
        recovered_now = "frame" in ev1
        print(f"[{label}] {name}: first={[e for e in ev1 if e != 'length_error'][:6]}"
              f"{' +%d length_error' % ev1.count('length_error') if ev1.count('length_error') else ''}"
              f" | real frame recovered in-stream={recovered_now} | next frame events={ev2} | counters={p.counters_snapshot}")


import io, contextlib
buf = io.StringIO()
with contextlib.redirect_stdout(buf):
    scenario("1 false SOF x1 + real", b"\xAA\x55" + REAL)
    scenario("2 false SOF x2 + real", b"\xAA\x55\xAA\x55" + REAL)
    scenario("3 overrun: A-frame loses 6 bytes mid-frame + real", bytes(A_frame[:40] + A_frame[46:]) + REAL)
    scenario("4 AA55 flood x40 + real", b"\xAA\x55" * 40 + REAL)
    scenario("5 AA55 flood x41 (odd pair count) + real", b"\xAA\x55" * 41 + REAL)
    scenario("6 AA55 flood x40 + 3 noise bytes + real", b"\xAA\x55" * 40 + b"\x00\x01\x02" + REAL)
    scenario("7 bad-CRC frame + real", build_frame(0x03, HB, sequence=9, crc=b"\x00\x00") + REAL)
    scenario("8 random noise 200B (LCG, no AA55) + real",
             bytes((i * 37 + 11) % 251 for i in range(200)) + REAL)
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "resync_compare_out.txt"), "w", encoding="utf-8").write(buf.getvalue())
print("done")
