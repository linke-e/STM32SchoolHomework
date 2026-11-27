# -*- coding: utf-8 -*-
# Evidence attachment of docs/reports/REVIEW_T05-001_o1.md (Agent 00 review of Agent 05 O1 delivery).
# Read-only against the repository: probes only import Agent 05's reference implementation / fixture.
# Run from any directory:  python -I <script>
"""Agent 00 prototype: candidate v1.2 resync rule (rule B) as a wrapper around Agent 05's parser.

Rule B (candidate):
  (a) integrity not established (CRC fail / payload_length > 512) -> rescan from the byte AFTER the failed frame's SOF
  (b) integrity established but rejected (bad version / unknown type / payload invalid) -> skip whole frame
  (c) interbyte timeout -> drop staged bytes, continue (no rescan)
Implemented by re-feeding buffered bytes through the existing byte state machine (reference approach only).
"""
import os
REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), *[".."] * 4))
import sys
sys.path.insert(0, os.path.join(REPO_ROOT, "tools", "simulators"))
from protocol.frame import UartFrameParser, build_frame, SOF, MAX_PAYLOAD, KNOWN_TYPES
from protocol import frame as F

ST_SCAN = F.ST_SCAN_SOF


class RescanParser(UartFrameParser):
    """Subclass: same byte-level state machine; overrides failure handling with rule B."""

    def __init__(self, **kw):
        super().__init__(**kw)
        self._pending = bytearray()
        self._depth = 0

    def feed(self, chunk, now_ms):
        events = []
        if (self.state != ST_SCAN and self.last_byte_ms is not None
                and (now_ms - self.last_byte_ms) > self.interbyte_timeout_ms):
            self.counters.dropped_frames += 1
            events.append(F.FrameEvent(F.EV_TIMEOUT_DROP, "timeout"))
            self._reset()                      # (c) no rescan
            self._pending.clear()
        self._pending.extend(chunk)
        while self._pending:
            b = self._pending.pop(0)
            before = len(self._pending)
            res, ev = self._feed_byte_b(b)
            events.extend(ev)
            if res:                            # rule (a): prepend frame bytes after SOF
                self._pending[:0] = self._pending[:0]  # no-op keep type
                self._pending = bytearray(res) + self._pending
        self.last_byte_ms = now_ms
        return events

    def _feed_byte_b(self, byte):
        """Run the base byte machine, but detect the two rule-(a) failure points and return bytes to rescan."""
        self._rescan = None
        state_before = self.state
        staged_before = len(self.buf)
        events = self._feed_byte_trapped(byte)
        if self._rescan is not None:
            return bytes(self._rescan), events
        return None, events

    def _feed_byte_trapped(self, byte):
        # Re-implement the two failure branches of the base class to capture the staged bytes before reset.
        # Easiest reliable way: snapshot buf before calling base, and compare counters after.
        buf_before = bytes(self.buf)
        crc_before = self.counters.crc_errors
        len_before = self.counters.length_errors
        events = self._feed_byte(byte)
        if self.counters.crc_errors != crc_before:
            self._rescan = buf_before[2:] + bytes([byte])   # include the byte that triggered the failure
        elif self.counters.length_errors != len_before:
            self._rescan = buf_before[2:] + bytes([byte])
        return events


HB = {"device_id": "stm32_001", "uptime_ms": 123}
REAL = build_frame(0x03, HB, sequence=7)


def run(label, data, feeds=None):
    p = RescanParser()
    ev = []
    if feeds is None:
        ev = p.feed(data, 0)
    else:
        for chunk, at in feeds:
            ev += p.feed(chunk, at)
    print(f"{label}: events={[e.kind for e in ev]} counters={p.counters_snapshot}")


run("noise AA55 + real", b"\xAA\x55" + REAL)
run("noise AA55 AA55 + real", b"\xAA\x55\xAA\x55" + REAL)
run("control: noise 00FF + real", b"\x00\xFF" + REAL)
A = bytearray(build_frame(0x01, {"device_id": "stm32_001", "sequence": 1001, "uptime_ms": 1, "sensors": [
    {"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok",
     "values": {"temperature_c": 25.6, "humidity_rh": 62.3}}]}, sequence=10))
B = build_frame(0x03, HB, sequence=11)
for k, cut in ((6, 40), (1, 20), (2, 12), (30, 30)):
    run(f"overrun sim (A loses {k} bytes at {cut}) + B", bytes(A[:cut] + A[cut + k:]) + B)
run("bad CRC + real", build_frame(0x03, HB, sequence=9, crc=b"\x00\x00") + REAL)
run("bad version + real", build_frame(0x03, HB, sequence=9, version=0x02) + REAL)
run("unknown type + real", build_frame(0x7F, HB, sequence=9) + REAL)
run("payload invalid + real", build_frame(0x03, {"foo": 1}, sequence=9) + REAL)
run("length>512 + real", b"\xAA\x55\x01\x03\x00\x00\x00\x13\x02" + REAL)
# regression: existing vector scenarios must be unchanged
run("single valid", REAL)
run("glued two valid", build_frame(0x03, HB, sequence=8) + REAL)
run("AA54 bad SOF + real", b"\xAA\x54\x01" + REAL)
run("bytewise valid (0.5ms/byte)", REAL, feeds=[(bytes([b]), i * 0.5) for i, b in enumerate(REAL)])
run("timeout half-frame then new", None, feeds=[(REAL[:10], 0), (build_frame(0x03, HB, sequence=8), 150)])
run("AA55 pattern flood x40 + real", b"\xAA\x55" * 40 + REAL)
run("nested false frame: AA55 <hdr len=40> AA55 <..> + real", b"\xAA\x55\x01\x03\x00\x00\x00\x28\x00" + b"\xAA\x55" * 10 + REAL)
