# -*- coding: utf-8 -*-
"""launch_soak_a05.py — 以 DETACHED 独立进程启动 soak_v2（9h），脱离本会话存活。
用法: python -I -B tests/scripts/launch_soak_a05.py
"""
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(r"E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统")
INTEG = REPO / "deploy" / "integration"
EVD = REPO / "tests" / "reports" / "evidence" / "RPT-T05-006_soak9h"
OUT = EVD / "soak_v2_9h.txt"
LOG = EVD / "soak_v2_9h_stdout.log"
SECONDS = 32400  # 9 h

DETACHED = 0x00000008 | 0x00000200  # DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP
lg = open(LOG, "ab")
proc = subprocess.Popen(
    [sys.executable, "-I", "-B", "soak_v2.py", str(SECONDS), str(OUT)],
    cwd=str(INTEG), stdout=lg, stderr=lg, stdin=subprocess.DEVNULL,
    creationflags=DETACHED)
print("soak_v2 launched pid=%d, seconds=%d" % (proc.pid, SECONDS))
print("outfile:", OUT)
# 等输出文件出现（脚本 open(outfile,"w") 后即存在）
for _ in range(30):
    time.sleep(2)
    if OUT.exists():
        print("outfile created OK after ~%ds" % ((_ + 1) * 2))
        break
else:
    print("WARN: outfile not created in 60s — check", LOG)
sys.exit(0 if OUT.exists() else 1)
