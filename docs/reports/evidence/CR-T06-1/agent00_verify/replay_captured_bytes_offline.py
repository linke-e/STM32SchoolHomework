# Agent 00: replay captured wire bytes through 06's real MiniMqtt parser (offline, no broker).
import re, sys, time
sys.path.insert(0, r"E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/deploy/emqx/scripts")
from mqtt_smoke_test import MiniMqtt, MqttError

lines = open(r"C:\Windows\TEMP\a00r5\soak06_instr3_trace.txt", encoding="utf-8", errors="replace").read().splitlines()
# first hex dump block after the first "at-odd-packet"
start = next(i for i, l in enumerate(lines) if "at-odd-packet" in l)
buf = bytearray()
for l in lines[start + 1:]:
    m = re.match(r"\s*[0-9a-f]{4}\s+((?:[0-9a-f]{2} ?)+)\s+\|", l)
    if not m:
        break
    buf += bytes.fromhex(m.group(1).replace(" ", ""))
print("dump bytes:", len(buf))
# the dump starts mid-packet; the first real packet header (30 8d 04) in this capture is at offset 0xe3
i = buf.find(bytes.fromhex("308d040022696f74"))
print("first packet header at", hex(i))
buf = buf[i:]


class FakeSock:
    def __init__(self, data, chunk=None):
        self.d = bytearray(data)
        self.chunk = chunk
    def settimeout(self, t):
        pass
    def recv(self, n):
        if not self.d:
            raise TimeoutError
        k = min(n, len(self.d), self.chunk or n)
        c = bytes(self.d[:k])
        del self.d[:k]
        return c
    def sendall(self, b):
        pass
    def close(self):
        pass


def fresh(data, chunk=None):
    m = MiniMqtt.__new__(MiniMqtt)
    m.sock = FakeSock(data, chunk)
    m._buf = b""
    m._pubs = []
    m._pending = {}
    m._pid = 0
    m.rc = None
    return m


def run(chunk, label):
    m = fresh(buf, chunk)
    out = []
    try:
        while True:
            t, f, body = m._recv_packet(time.time() + 5)
            topic = body[2:2 + int.from_bytes(body[:2], "big")].decode("utf-8", "replace") if t == 3 else ""
            out.append((t, f, len(body), topic.rsplit("/", 1)[-1]))
    except MqttError as e:
        out.append(("ERR", str(e)))
    print(label, "->", out)


run(None, "sequential (no recv splitting)")
for c in (1, 2, 3, 5, 7, 13, 64, 100, 127, 128, 200, 256, 300, 400, 500):
    run(c, "recv chunks of %-3d" % c)
