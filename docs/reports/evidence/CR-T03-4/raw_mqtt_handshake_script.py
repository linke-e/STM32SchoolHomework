# Agent 00: raw MQTT 3.1.1 handshake against live broker (bypass Qt client)
import socket, struct, sys

def mqtt_connect(host, port, user=None, pw=None, timeout=6):
    s = socket.create_connection((host, port), timeout=timeout)
    s.settimeout(timeout)
    # CONNECT, MQTT 3.1.1, clean session, keepalive 30
    flags = 0x02
    payload = b""
    if user is not None:
        flags |= 0x80
        payload += struct.pack("!H", len(user)) + user
        if pw is not None:
            flags |= 0x40
            payload += struct.pack("!H", len(pw)) + pw
    vht = b"MQTT" + bytes([0x04, flags]) + struct.pack("!H", 30)
    body = struct.pack("!H", 4) + vht + struct.pack("!H", 8) + b"rawprobe" + payload
    s.sendall(bytes([0x10, len(body)]) + body)
    try:
        resp = s.recv(4)
    except socket.timeout:
        return "TIMEOUT-no-connack-in-%ss" % timeout
    s.close()
    if len(resp) >= 4 and resp[0] == 0x20:
        return "CONNACK rc=%d (%s)" % (resp[3], {
            0: "accepted", 1: "bad proto", 2: "bad id",
            4: "bad user/pass", 5: "not authorized"}.get(resp[3], "?"))
    return "unexpected: " + resp.hex()

print("anon   :", mqtt_connect("127.0.0.1", 1883))
print("creds  :", mqtt_connect("127.0.0.1", 1883,
                              b"desktop_app", b"1VdH7t63QyPiJZhrmp89"))
print("badpwd :", mqtt_connect("127.0.0.1", 1883,
                              b"desktop_app", b"wrong"))
