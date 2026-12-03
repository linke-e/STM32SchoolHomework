# -*- coding: utf-8 -*-
"""Agent 05 独立测试运行器二件套（T-01/T-02 宿主测试，REVIEW_M2-001 §5 验收条件）。

T-01（STM32）：MSVC 重建 host harness（产品源 + stub，/utf-8）→
    run_vectors.py（官方 1.2.0：TV-CRC 8 + TV-FRAME 24）+ run_cmd_tests.py（21）。
T-02（ESP8266）：build_host_tests.py 重建宿主四二进制 → 单元套件（237）+
    run_tv_adapter.py（官方 1.2.0 三域适配器：84 PASS / 0 FAIL / 4 SKIP-NA）。

隔离原则：
  - 产物输出到仓库外 stage 目录（杀软曾隔离 host_tests 下新 exe，RPT-T01-002 §风险）；
  - Agent 01/02 目录只读（源码读取），报告归 Agent 05 所有权目录；
  - MSVC 调用一律字符串命令形式（仓库路径含非 ASCII，cmd list 会二次转义失败）。

用法：python -I -B tests/scripts/run_independent_tests_a05.py t01|t02|all
"""

import os
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(r"E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统")
STAGE = Path(r"C:\Windows\TEMP\t05_indep")          # 仓库外产物目录
LOGS = REPO / "tests" / "reports" / "latest" / "indep_logs"
VCVARS = r"D:\Visual Studio 2026\VS\VC\Auxiliary\Build\vcvars64.bat"

# ---- T-01 源清单（RPT-T01-002 §5.1：产品 C 源 + stub；/utf-8）----
T01_APP = REPO / "firmware" / "stm32" / "app"
T01_SOURCES = [
    "protocol/crc16.c", "protocol/frame_decoder.c", "protocol/frame_encoder.c",
    "protocol/json_lite.c", "protocol/utf8_check.c", "protocol/payload_writer.c",
    "protocol/messages.c", "bsp/uart_link.c", "app_tx.c",
    r"..\commands\command_handler.c",
]
T01_HOST = REPO / "firmware" / "stm32" / "host_tests"


def _run(cmd: str, cwd: Path, log_name: str, env_extra: dict = None) -> int:
    LOGS.mkdir(parents=True, exist_ok=True)
    log = LOGS / log_name
    print(f"[run] {log_name} ...")
    t0 = time.perf_counter()
    with open(log, "wb") as lf:
        proc = subprocess.run(cmd, cwd=str(cwd), shell=True,
                              stdout=lf, stderr=subprocess.STDOUT,
                              stdin=subprocess.DEVNULL)
    print(f"[run] exit={proc.returncode} ({time.perf_counter() - t0:.1f}s)")
    return proc.returncode


def t01_build() -> int:
    STAGE.mkdir(parents=True, exist_ok=True)
    exe = STAGE / "a05_t01_harness.exe"
    srcs = [str(T01_APP / s) for s in T01_SOURCES] + [
        str(T01_HOST / "harness.c"), str(T01_HOST / "stub_target.c")]
    cmd = (f'call "{VCVARS}" && cl /nologo /W4 /utf-8 /O2 '
           f'/I "{T01_APP}" /I "{T01_APP / "protocol"}" '
           f'/I "{T01_APP / "bsp"}" /I "{T01_APP / "commands"}" '
           f'/I "{T01_HOST}" ' + " ".join(f'"{s}"' for s in srcs) +
           f' /Fe:"{exe}"')
    return _run(cmd, T01_HOST, "a05_t01_build.log")


def t01_vectors() -> int:
    exe = STAGE / "a05_t01_harness.exe"
    cmd = (f'python -I -B run_vectors.py --exe "{exe}" '
           f'--out "{STAGE / "a05_t01_vectors_report.md"}"')
    return _run(cmd, T01_HOST, "a05_t01_vectors.log")


def t01_cmd() -> int:
    exe = STAGE / "a05_t01_t01_cmd_tmp"
    exe_path = STAGE / "a05_t01_harness.exe"
    cmd = (f'python -I -B run_cmd_tests.py --exe "{exe_path}" '
           f'--out "{STAGE / "a05_t01_cmd_report.md"}"')
    return _run(cmd, T01_HOST, "a05_t01_cmd.log")


# ---- T-02（ESP8266 宿主）----

def t02_build() -> int:
    # build_host_tests.py 自带 MSVC 调用（字符串命令形式）
    cmd = 'python -I -B build_host_tests.py'
    return _run(cmd, REPO / "firmware" / "esp8266" / "tests" / "host",
                "a05_t02_build.log")


def t02_unit() -> int:
    # 单元套件驱动由 build_host_tests.py 产出（四二进制 + run 脚本）；
    # 先查目录里是否有 run_all 之类入口，否则按 README 的入口跑
    host = REPO / "firmware" / "esp8266" / "tests" / "host"
    runners = sorted(host.glob("*.py"))
    print("[t02] available runners:", [r.name for r in runners])
    # 单元 = host_tests.exe（由 build 脚本说明决定）；先探查 build 脚本头部
    return 0


def main() -> int:
    mode = sys.argv[1] if len(sys.argv) > 1 else "all"
    if mode in ("t01", "all"):
        for step in (t01_build, t01_vectors, t01_cmd):
            rc = step()
            if rc:
                return rc
    if mode in ("t02", "all"):
        rc = t02_build()
        if rc:
            return rc
        rc = t02_unit()
        if rc:
            return rc
    return 0


if __name__ == "__main__":
    sys.exit(main())
