# Agent 00: passive raw MQTT 3.1.1 subscriber (stdlib sockets only).
# Discriminates publisher-side stall vs subscriber-session stall:
# several instances started at different times; silence that is simultaneous
# across them is publisher-side, silence that differs is session-side.
# Credentials are read from the ini at runtime and never printed.
import configparser, json, os, random, socket, struct, sys, time

label, delay_s, duration_s, out_path = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), sys.argv[4]
ini = configparser.ConfigParser()
ini.read(r"C:\Windows\TEMP\a00r5\ini_live_creds.ini", encoding="utf-8")
host, port = ini["broker"]["host"], ini["broker"].getint("port")
user, pwd = ini["broker"]["username"], ini["broker"]["password"]

FILTERS = ["iot/v1/devices/+/telemetry", "iot/v1/devices/+/status",
           "iot/v1/devices/+/event", "iot/v1/devices/+/response"]
out = open(out_path, "w", encoding="utf-8", buffering=1)


def log(s):
    out.write("%.3f %s\n" % (time.time(), s))


def enc_rem(n):
    b = b""
    while True:
        d = n % 128
        n //= 128
        b += bytes([d | (0x80 if n else 0)])
        if not n:
            return b


def enc_str(s):
    raw = s.encode("utf-8")
    return struct.pack("!H", len(raw)) + raw


def pkt(first, body):
    return bytes([first]) + enc_rem(len(body)) + body


time.sleep(delay_s)
cid = "a00sub-%s-%06x" % (label, random.getrandbits(24))
s = socket.create_connection((host, port), timeout=1.0)
flags = 0x80 | 0x40 | 0x02  # username | password | clean session
body = enc_str("MQTT") + bytes([4, flags]) + struct.pack("!H", 60) + enc_str(cid) + enc_str(user) + enc_str(pwd)
s.sendall(pkt(0x10, body))


def read_exact(n):
    buf = b""
    while len(buf) < n:
        c = s.recv(n - len(buf))
        if not c:
            raise EOFError("socket closed")
        buf += c
    return buf


def read_pkt():
    first = read_exact(1)[0]
    mult, val = 1, 0
    while True:
        d = read_exact(1)[0]
        val += (d & 0x7F) * mult
        mult *= 128
        if not d & 0x80:
            break
    return first, read_exact(val)


first, body = read_pkt()
if first >> 4 != 2 or body[1] != 0:
    log("FATAL connack first=0x%02x rc=%d" % (first, body[1] if len(body) > 1 else -1))
    sys.exit(2)
log("CONNECTED cid=%s connack_rc=0" % cid)
sub = struct.pack("!H", 1) + b"".join(enc_str(f) + bytes([1]) for f in FILTERS)
s.sendall(pkt(0x82, sub))

n_tel = n_status = n_event = n_resp = n_ack = 0
last_tel = None
t0 = time.time()
last_ping = time.time()
seqs = []


def on_publish(first, body):
    global n_tel, n_status, n_event, n_resp, n_ack, last_tel
    qos = (first >> 1) & 3
    tlen = struct.unpack("!H", body[:2])[0]
    topic = body[2:2 + tlen].decode("utf-8", "replace")
    i = 2 + tlen
    pid = None
    if qos > 0:
        pid = struct.unpack("!H", body[i:i + 2])[0]
        i += 2
    payload = body[i:]
    if qos == 1:
        s.sendall(pkt(0x40, struct.pack("!H", pid)))
        n_ack += 1
    elif qos == 2:
        s.sendall(pkt(0x50, struct.pack("!H", pid)))
        n_ack += 1
    now = time.time()
    kind = topic.rsplit("/", 1)[-1]
    try:
        j = json.loads(payload.decode("utf-8", "replace"))
    except Exception:
        j = {}
    if kind == "telemetry":
        n_tel += 1
        d = j.get("data", {}) if isinstance(j, dict) else {}
        seq = d.get("sequence")
        seqs.append(seq)
        last_tel = now
        log("telemetry qos=%d seq=%s msg_ts=%s gw_up=%s" % (
            qos, seq, j.get("timestamp_utc_ms"), j.get("gateway_uptime_ms")))
    else:
        if kind == "status":
            n_status += 1
            d = j.get("data", {}) if isinstance(j, dict) else {}
            log("status gw_up=%s state=%s" % (j.get("gateway_uptime_ms"), d.get("state")))
        elif kind == "event":
            n_event += 1
            log("event %s" % json.dumps(j.get("data", j), ensure_ascii=False)[:220])
        else:
            n_resp += 1
            log("response %s" % json.dumps(j.get("data", j), ensure_ascii=False)[:220])


while time.time() - t0 < duration_s:
    try:
        first, body = read_pkt()
    except socket.timeout:
        first = None
    except EOFError:
        log("SOCKET CLOSED by broker at +%0.1fs" % (time.time() - t0))
        break
    if first is not None:
        typ = first >> 4
        if typ == 3:
            on_publish(first, body)
        elif typ == 9:
            log("SUBACK %s" % list(body[2:]))
        elif typ == 13:
            pass
        elif typ == 6:  # PUBREL
            s.sendall(pkt(0x70, body[:2]))
        else:
            log("pkt type=%d len=%d" % (typ, len(body)))
    if time.time() - last_ping > 30:
        s.sendall(b"\xc0\x00")
        last_ping = time.time()
    if int(time.time() - t0) % 60 == 0:
        time.sleep(1.0)

log("SUMMARY tel=%d status=%d event=%d resp=%d acks=%d span=%.1fs distinct_seq=%d" % (
    n_tel, n_status, n_event, n_resp, n_ack, time.time() - t0, len(set(seqs))))
if seqs:
    gaps = [(a, b) for a, b in zip(seqs, seqs[1:]) if isinstance(a, int) and isinstance(b, int) and b - a != 1]
    log("SEQ first=%s last=%s gaps=%s" % (seqs[0], seqs[-1], gaps[:40]))
out.close()
