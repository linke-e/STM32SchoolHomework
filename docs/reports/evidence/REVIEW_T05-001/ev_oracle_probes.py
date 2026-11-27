# -*- coding: utf-8 -*-
# Evidence attachment of docs/reports/REVIEW_T05-001_o1.md (Agent 00 review of Agent 05 O1 delivery).
# Read-only against the repository: probes only import Agent 05's reference implementation / fixture.
# Run from any directory:  python -I <script>
"""Agent 00 independent review probe (read-only against Agent 05's reference implementation)."""
import os
REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), *[".."] * 4))
import sys, json, copy
sys.path.insert(0, os.path.join(REPO_ROOT, "tools", "simulators"))
from protocol import frame, payloads, mqtt, commands
from protocol.frame import build_frame, UartFrameParser
from protocol.payloads import validate_frame_payload, validate_telemetry, ID_RE
from protocol.mqtt import validate_mqtt_message, MessageIdDedup, build_lwt_offline, EventRateLimiter


def hr(t):
    print("\n" + "=" * 8, t, "=" * 8)


hr("P1 regex $ anchor: ID with trailing newline accepted?")
for s in ["stm32_001", "stm32_001\n", "stm32_001\r", "stm32_001\x00"]:
    print(repr(s), "ID_RE.match ->", bool(ID_RE.match(s)))
print("topic with trailing newline ->", mqtt.parse_topic("iot/v1/devices/stm32_001/telemetry\n"))
cmd = {"command_id": "c1\n", "command": "get_device_info", "parameters": {}}
print("command_id with trailing newline validate_command ->", payloads.validate_command(cmd)["valid"])

hr("P2 telemetry: status=error with error_code=0")
t = {"device_id": "stm32_001", "sequence": 1, "uptime_ms": 1,
     "sensors": [{"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "error",
                  "error_code": 0, "values": {}}]}
o = validate_telemetry(t)
print("telemetry error/0 -> valid =", o["valid"], o["errors"], o["warnings"])
t2 = copy.deepcopy(t)
t2["sensors"][0]["status"] = "unavailable"
t2["sensors"][0]["error_code"] = 9999
o = validate_telemetry(t2)
print("telemetry unavailable w/ 9999 -> valid =", o["valid"], "warnings:", o["warnings"])
o = payloads.validate_sensor_status({"device_id": "stm32_001", "uptime_ms": 1, "sensors": t2["sensors"]})
print("sensor_status unavailable w/ 9999 -> valid =", o["valid"], "warnings:", o["warnings"])
t3 = copy.deepcopy(t)
t3["sensors"][0]["error_code"] = 9999
o = validate_telemetry(t3)
print("telemetry error w/ UNREGISTERED 9999 -> valid =", o["valid"], o["warnings"])
o = payloads.validate_sensor_status({"device_id": "stm32_001", "uptime_ms": 1, "sensors": t3["sensors"]})
print("sensor_status error w/ UNREGISTERED 9999 -> valid =", o["valid"], o["warnings"])

hr("P3 integer widths / precision")
t4 = {"device_id": "stm32_001", "sequence": 2 ** 40, "uptime_ms": 2 ** 40, "sensors": []}
print("sequence=2^40 uptime=2^40 -> valid =", validate_telemetry(t4)["valid"])
t5 = {"device_id": "stm32_001", "sequence": 1, "uptime_ms": 1, "sensors": [
    {"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok", "values": {"temperature_c": 25.123456}}]}
o = validate_telemetry(t5)
print("precision>1 decimal -> valid =", o["valid"], "warn:", o["warnings"])
t6 = copy.deepcopy(t5)
t6["sensors"][0]["values"] = {"temperature_c": 25, "humidity_rh": 62.0, "bogus_key": 1}
o = validate_telemetry(t6)
print("integer-valued metric (25) + unknown key -> valid =", o["valid"], o["errors"], o["warnings"])

hr("P4 resync semantics: false SOF adjacent to real frame / overrun byte loss")
HB = {"device_id": "stm32_001", "uptime_ms": 123}


def run(label, data):
    p = UartFrameParser()
    ev = p.feed(data, 0)
    print(f"{label}: events={[e.kind for e in ev]} counters={p.counters_snapshot}")


real = build_frame(0x03, HB, sequence=7)
run("noise AA55 + real", b"\xAA\x55" + real)
run("noise AA55 AA55 + real", b"\xAA\x55\xAA\x55" + real)
run("control: noise 00FF + real", b"\x00\xFF" + real)
A = bytearray(build_frame(0x01, {"device_id": "stm32_001", "sequence": 1001, "uptime_ms": 1, "sensors": [
    {"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok",
     "values": {"temperature_c": 25.6, "humidity_rh": 62.3}}]}, sequence=10))
B = build_frame(0x03, HB, sequence=11)
k, cut = 6, 40
run(f"overrun sim (A loses {k} bytes mid-frame) + B", bytes(A[:cut] + A[cut + k:]) + B)
run("bad CRC + real", build_frame(0x03, HB, sequence=9, crc=b"\x00\x00") + real)
run("bad version + real", build_frame(0x03, HB, sequence=9, version=0x02) + real)
run("unknown type + real", build_frame(0x7F, HB, sequence=9) + real)
run("payload invalid + real", build_frame(0x03, {"foo": 1}, sequence=9) + real)
run("length>512 + real", b"\xAA\x55\x01\x03\x00\x00\x00\x13\x02" + real)

hr("P5 JSON details: dup keys / non-ASCII / NaN / inf")
dup = b'{"device_id":"evil","device_id":"stm32_001","uptime_ms":5}'
print("dup key last-wins:", validate_frame_payload(0x03, dup)["valid"], validate_frame_payload(0x03, dup)["warnings"])
nan = b'{"device_id":"stm32_001","sequence":1,"uptime_ms":1,"sensors":[{"sensor_id":"sensor_001","sensor_type":"DHT22","status":"ok","values":{"temperature_c":NaN}}]}'
print("NaN:", validate_frame_payload(0x01, nan)["valid"])
inf = json.dumps({"device_id": "stm32_001", "sequence": 1, "uptime_ms": 1, "sensors": [
    {"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok", "values": {"temperature_c": 1e999}}]}).encode()
print("1e999:", validate_frame_payload(0x01, inf)["valid"])
nonascii = '{"command_id":"c1","result":"success","error_code":0,"message":"\u6e29\u5ea6U"}'.encode("utf-8")
print("non-ASCII message (RESPONSE) ->", validate_frame_payload(0x11, nonascii)["valid"])
print("non-ASCII raw frame bytes:", build_frame(0x11, json.loads(nonascii.decode())))
print("bool as sequence:", validate_telemetry({"device_id": "stm32_001", "sequence": True, "uptime_ms": 1, "sensors": []})["valid"])
print("float uptime 1.0:", validate_telemetry({"device_id": "stm32_001", "sequence": 1, "uptime_ms": 1.0, "sensors": []})["valid"])
print("top-level array:", validate_frame_payload(0x03, b'[1,2]')["valid"], "| empty payload:", validate_frame_payload(0x03, b'')["valid"])
print("empty payload HEARTBEAT via parser:", [e.kind for e in UartFrameParser().feed(build_frame(0x03, "", sequence=1), 0)])

hr("P6 MQTT envelope shapes: response/command without time fields; response.data validation")
resp_min = {"schema_version": "1.0", "message_id": "m1", "command_id": "c1", "device_id": "stm32_001",
            "type": "response", "result": "success", "error_code": 0}
print("response w/o timestamp/gateway_uptime/data ->", dict(validate_mqtt_message(resp_min, "iot/v1/devices/stm32_001/response")))
resp_q = dict(resp_min)
resp_q["data"] = {"garbage": True}
print("query success response data=garbage -> valid =", validate_mqtt_message(resp_q, "iot/v1/devices/stm32_001/response")["valid"])
cmdm = {"schema_version": "1.0", "message_id": "m2", "command_id": "c1", "device_id": "stm32_001",
        "type": "command", "command": "get_device_info", "parameters": {}}
print("command w/o timestamp_utc_ms ->", validate_mqtt_message(cmdm, "iot/v1/devices/stm32_001/command")["valid"])
cmdm2 = dict(cmdm)
cmdm2["timestamp_utc_ms"] = None
print("command timestamp_utc_ms=null ->", validate_mqtt_message(cmdm2, "iot/v1/devices/stm32_001/command")["valid"])
cmdm3 = dict(cmdm)
cmdm3["gateway_uptime_ms"] = 5
print("command with gateway_uptime_ms ->", validate_mqtt_message(cmdm3, "iot/v1/devices/stm32_001/command")["valid"])
for sv in ["abc", "1", "1.0.5", "01.0", "1.x", " 1.0"]:
    print(f"schema_version={sv!r} ->", mqtt.schema_version_ok(sv)[:2])
print("schema_version='1' accepted as message:", validate_mqtt_message(dict(cmdm, schema_version="1"), "iot/v1/devices/stm32_001/command")["valid"])
mid = dict(cmdm, message_id="m" * 65)
print("message_id len 65 ->", validate_mqtt_message(mid, "iot/v1/devices/stm32_001/command")["valid"])
mid2 = dict(cmdm, message_id="a b/c#")
print("message_id 'a b/c#' ->", validate_mqtt_message(mid2, "iot/v1/devices/stm32_001/command")["valid"])
mid3 = dict(cmdm, message_id="m\n")
print("message_id with trailing newline ->", validate_mqtt_message(mid3, "iot/v1/devices/stm32_001/command")["valid"])

hr("P7 LWT fixed message_id vs message_id idempotency")
topic, lwt = build_lwt_offline("stm32_001", 1000)
d = MessageIdDedup()
seq = [("online#1", "u-1"), ("LWT offline#1", lwt["message_id"]), ("online#2", "u-2"),
       ("LWT offline#2 (after reconnect)", lwt["message_id"])]
for label, mid in seq:
    print(f"  {label}: message_id={mid!r} first_time={d.first_time('stm32_001', mid)}")
print("  LWT gateway_uptime_ms fixed at connect:", lwt["gateway_uptime_ms"])

hr("P8 command parameter strictness / precedence")
print("set_sampling_interval extra key:", commands.validate_command_content("set_sampling_interval", {"interval_ms": 5000, "foo": 1}).as_dict())
print("interval_ms=5000.0:", commands.validate_command_content("set_sampling_interval", {"interval_ms": 5000.0}).error_code)
print("interval_ms=True:", commands.validate_command_content("set_sampling_interval", {"interval_ms": True}).error_code)
print("interval_ms='5000':", commands.validate_command_content("set_sampling_interval", {"interval_ms": "5000"}).error_code)
print("device mismatch + unknown cmd:", commands.validate_command_request({"device_id": "other", "command": "nope", "parameters": {}}, self_device_id="stm32_001").as_dict())
print("device ok + cmd None + params None:", commands.validate_command_request({"device_id": "stm32_001", "command": None, "parameters": None}, self_device_id="stm32_001").as_dict())
print("device missing:", commands.validate_command_request({"command": "get_device_info", "parameters": {}}, self_device_id="stm32_001").error_code)

hr("P9 rate limiting pairs")
rl = EventRateLimiter()
print("hb lost t=0:", rl.allow("stm32_heartbeat_lost", 0)[0], " t=30s:", rl.allow("stm32_heartbeat_lost", 30000)[0],
      " recovered t=40s:", rl.allow("stm32_heartbeat_recovered", 40000)[0], " lost t=41s:", rl.allow("stm32_heartbeat_lost", 41000)[0])
rl2 = EventRateLimiter()
print("uart_error_rate_high t=0:", rl2.allow("uart_error_rate_high", 0)[0], " t=61s:", rl2.allow("uart_error_rate_high", 61000)[0])
ev = {"schema_version": "1.0", "message_id": "m", "device_id": "stm32_001", "timestamp_utc_ms": None,
      "gateway_uptime_ms": 1, "type": "event", "data": {"event_type": "wifi_disconnected", "severity": "info", "message": "x"}}
print("wifi_disconnected with severity=info:", dict(validate_mqtt_message(ev, "iot/v1/devices/stm32_001/event")))
st = {"schema_version": "1.0", "message_id": "m", "device_id": "stm32_001", "timestamp_utc_ms": None,
      "gateway_uptime_ms": 1, "type": "status", "data": {"state": "online", "firmware_version": "1.0.0", "wifi_rssi_dbm": 500, "broker_connected": True}}
print("status wifi_rssi_dbm=500:", validate_mqtt_message(st, "iot/v1/devices/stm32_001/status")["valid"])
st2 = copy.deepcopy(st)
del st2["data"]["firmware_version"]
print("status missing firmware_version key:", validate_mqtt_message(st2, "iot/v1/devices/stm32_001/status")["valid"])
st3 = copy.deepcopy(st)
st3["data"]["extra"] = 1
print("status with extra key:", validate_mqtt_message(st3, "iot/v1/devices/stm32_001/status")["valid"])

hr("P10 timeout budget (v1.1 text values)")
print("STM32 exec deadline 1000ms x3 attempts + 2x500ms gaps =", 3 * 1000 + 2 * 500, "ms vs Qt timeout 5000ms")
