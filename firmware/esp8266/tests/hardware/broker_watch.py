# -*- coding: utf-8 -*-
"""broker_watch.py — Broker 侧复测取证（CR-T02-5 §5.3）。

订阅 status（retained，立即回放）与 event Topic，写临时文件；结果判定：
  - retained online status（含 rssi/broker_connected=true）
  - 三个事件 wifi_connected / mqtt_connected / gateway_started（非 retained，
    需在网关连接前订阅——用 pre 模式先起订阅再烧录）

凭据：运行时从 include/gw_secrets.h 解析（该文件不入库；本脚本不内嵌任何凭据）。
陷阱规避（env-quirks）：mqttx 连接失败仍返回 0 → 用 socket 预检 + 输出判定；
  subprocess PIPE 超时挂死 → 临时文件重定向 + stdin=DEVNULL。
用法：
  python broker_watch.py pre    # 起后台订阅（约 100 s 窗口）
  python broker_watch.py read   # 读判定结果
"""
import os
import re
import socket
import subprocess
import sys
import tempfile

MQTTX = r"D:\BuildRequire\MQTT\MQTTX_CLI_BIN\mqttx.exe"
ENV_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                        "..", "..", "..", "..", "deploy", "emqx", ".env")
OUT = os.path.join(tempfile.gettempdir(), "broker_watch_pre.txt")


def load_creds():
    """桌面观察者凭据：deploy/emqx/.env 的 DESKTOP_USERNAME/DESKTOP_PASSWORD
    （ACL：desktop_app 可订阅四类下行聚合 Topic；网关账号订阅会被拒 128）。
    .env 为本地文件不入库；本脚本不内嵌任何凭据。"""
    txt = open(ENV_FILE, encoding="utf-8", errors="replace").read()

    def grab(name, default=""):
        m = re.search(r"^%s=(.*)$" % name, txt, re.M)
        return m.group(1).strip().strip('"') if m else default

    host = grab("MQTT_HOST", "192.168.0.102")
    port = int(grab("MQTT_PORT", "1883") or 1883)
    user = grab("DESKTOP_USERNAME", "desktop_app")
    pw = grab("DESKTOP_PASSWORD")
    return host, port, user, pw


def preflight(host, port):
    try:
        s = socket.create_connection((host, port), timeout=4)
        s.close()
        return True
    except OSError as e:
        print("PREFLIGHT-FAIL broker tcp:", e)
        return False


def start_watch():
    host, port, user, pw = load_creds()
    if not preflight(host, port):
        sys.exit(2)
    if os.path.exists(OUT):
        os.remove(OUT)
    fh = open(OUT, "w", encoding="utf-8")
    cmd = [MQTTX, "sub", "-h", host, "-p", str(port), "-t",
           "iot/v1/devices/+/status", "-t", "iot/v1/devices/+/event",
           "-v", "-V", "3.1.1"]
    if user:
        cmd += ["-u", user, "-P", pw]
    print("WATCHING mqttx pid -> %s (broker %s:%d, user=%s)" % (OUT, host, port, user))
    p = subprocess.Popen(cmd, stdout=fh, stderr=fh, stdin=subprocess.DEVNULL,
                         creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
    return p


def read_judge():
    if not os.path.exists(OUT):
        print("NO-FILE")
        return
    txt = open(OUT, encoding="utf-8", errors="replace").read()
    print("--- raw (%d bytes) ---" % len(txt))
    print(txt[:4000])
    print("--- judgement ---")
    checks = {
        "retained online": '"state":"online"' in txt,
        "wifi_connected": '"wifi_connected"' in txt,
        "mqtt_connected": '"mqtt_connected"' in txt,
        "gateway_started": '"gateway_started"' in txt,
        "rssi present": '"wifi_rssi_dbm"' in txt and '"wifi_rssi_dbm":null' not in txt,
        "no auth error": "Not authorized" not in txt,
    }
    for k, v in checks.items():
        print("%-18s %s" % (k, "PASS" if v else "MISS"))


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "pre":
        start_watch()
    elif len(sys.argv) > 1 and sys.argv[1] == "read":
        read_judge()
    else:
        print(__doc__)
