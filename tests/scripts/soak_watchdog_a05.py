# -*- coding: utf-8 -*-
"""soak_watchdog_a05.py — M4 Soak 分段托管看门狗（Agent 05，v2 分段版）。

教训（2026-12-07 首跑）：
  - soak_v2 设计为窗口结束才写 outfile/打印 SUMMARY——运行中 stdout 管道缓冲
    未刷、无输出文件是**正常态**，不能据此判死（首跑误判导致误杀）。
  - 单进程 450s rc=1 零输出事件原因未明（part1_stdout.log 0 字节证据在案）；
    改为 1h 分段 + python -u 无缓冲 + 段 stdout 即时归档，单段异常只损失 1h
    且留有现场。

职责：顺序跑 9 段 × 3600 s 覆盖 9 h；段间自动续跑；每段 stdout 归档；
记录每段前后的 EMQX connected_at（网关复位旁证）。全程不触碰硬件。

用法（后台运行）：python -I -B tests/scripts/soak_watchdog_a05.py
"""
import json
import subprocess
import sys
import time
import urllib.request
from datetime import datetime
from pathlib import Path

REPO = Path(r"E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统")
INTEG = REPO / "deploy" / "integration"
EVD = REPO / "tests" / "reports" / "evidence" / "RPT-T05-006_soak9h"
SEG_S = 3600
SEGS = 9
LOG = EVD / "watchdog.log"

def log(msg):
    line = "%s %s" % (datetime.now().isoformat(timespec="seconds"), msg)
    print(line, flush=True)
    with open(LOG, "a", encoding="utf-8") as f:
        f.write(line + "\n")

def gw_connected_at():
    """网关（username=stm32_001）当前 connected_at——复位旁证。"""
    try:
        env = {}
        for line in (REPO / "deploy" / "emqx" / ".env").read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                k, v = line.split("=", 1)
                env[k.strip()] = v.strip()
        H = "http://127.0.0.1:%s/api/v5" % env.get("EMQX_HTTP_PORT", "18083")
        body = json.dumps({"username": env["EMQX_DASHBOARD_USER"],
                           "password": env["EMQX_DASHBOARD_PASS"]}).encode()
        rq = urllib.request.Request(H + "/login", data=body,
                                    headers={"Content-Type": "application/json"})
        tok = json.loads(urllib.request.urlopen(rq, timeout=6).read().decode())["token"]
        rq2 = urllib.request.Request(H + "/clients?username=stm32_001",
                                     headers={"Authorization": "Bearer " + tok})
        d = json.loads(urllib.request.urlopen(rq2, timeout=6).read().decode())
        if isinstance(d, dict) and d.get("data"):
            return d["data"][0].get("connected_at"), True
        return None, False
    except Exception as e:
        return "api_error:%s" % e, None

def main():
    log("watchdog v2 start: %d segments x %ds (total 9h)" % (SEGS, SEG_S))
    ca, conn = gw_connected_at()
    log("gateway at start: connected_at=%s connected=%s" % (ca, conn))
    results = []
    for seg in range(1, SEGS + 1):
        outfile = EVD / ("soak_v2_seg%d_of_3600s.txt" % seg)
        ca_before, conn_before = gw_connected_at()
        log("seg%d launch outfile=%s gw_connected_at=%s" % (seg, outfile.name, ca_before))
        t0 = time.time()
        proc = subprocess.Popen(
            [sys.executable, "-u", "-I", "-B", "soak_v2.py", str(SEG_S), str(outfile)],
            cwd=str(INTEG), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            stdin=subprocess.DEVNULL)
        try:
            out, _ = proc.communicate(timeout=SEG_S + 300)
        except subprocess.TimeoutExpired:
            proc.kill()
            out, _ = proc.communicate()
            log("seg%d exceeded seg+300s, killed" % seg)
        ran = time.time() - t0
        (EVD / ("soak_v2_seg%d_stdout.log" % seg)).write_bytes(out or b"")
        ca_after, conn_after = gw_connected_at()
        ok = (proc.returncode == 0)
        log("seg%d done rc=%d ran=%.1fs gw: %s -> %s (connected %s->%s)"
            % (seg, proc.returncode, ran, ca_before, ca_after,
               conn_before, conn_after))
        results.append({"seg": seg, "rc": proc.returncode, "ran_s": round(ran, 1),
                        "gw_ca_before": str(ca_before), "gw_ca_after": str(ca_after)})
        # 网关复位旁证：段前后 connected_at 变化
        if ca_before != ca_after:
            log("!! gateway connected_at CHANGED across seg%d — possible gateway reset" % seg)
        # 段意外退出：记录但继续下一段（时间预算内）
        if not ok:
            log("seg%d abnormal exit — continuing to next segment (evidence preserved)" % seg)
    log("all %d segments done; per-segment results: %s" % (SEGS, json.dumps(results)))
    return 0

if __name__ == "__main__":
    sys.exit(main())
