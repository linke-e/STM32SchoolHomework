# -*- coding: utf-8 -*-
"""build_host_tests.py — 宿主测试构建（MSVC cl.exe，编译与 ESP 相同的 core 源）。

用法（任一）：
    python -B build_host_tests.py            # 自动调用 vcvars64 设置 MSVC 环境
    （已在 VS 开发者命令行内）python -B build_host_tests.py --no-vcvars

说明：仓库路径含非 ASCII 字符，cmd.exe 直接解析会失败；本脚本通过
`cmd /c vcvars64 & set` 导出环境后在 Python 侧以 Unicode 参数直接调用 cl.exe。
前提：先运行 `pio run` 下载 lib_deps（ArduinoJson 头文件供宿主编译）。
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
CORE = os.path.join(ROOT, "src", "core")
AJ_SRC = os.path.join(ROOT, ".pio", "libdeps", "esp01_1m", "ArduinoJson", "src")
BUILD = os.path.join(HERE, "build")
VCVARS = r"D:\Visual Studio 2026\VS\VC\Auxiliary\Build\vcvars64.bat"

CORE_SOURCES = [
    "crc16.cpp", "json_strict.cpp", "frame_parser.cpp", "payload_codec.cpp",
    "envelope.cpp", "command_router.cpp", "event_bus.cpp", "heartbeat_monitor.cpp",
    "outbound_queue.cpp", "gateway_state.cpp", "mqtt_plan.cpp",
]


def load_msvc_env():
    """从 vcvars64.bat 导出 MSVC 环境变量（cmd 在 ASCII 目录下运行）。

    注意：命令必须以**字符串**（而非 list）传给 subprocess——list 形式会被
    list2cmdline 二次转义内嵌引号，导致 cmd 找不到带空格的 bat 路径。
    """
    cmd = 'cmd /c call "' + VCVARS + '" >nul 2>&1 && set'
    p = subprocess.run(cmd, capture_output=True, text=True,
                       cwd="C:\\", errors="replace")
    if p.returncode != 0 or "INCLUDE=" not in p.stdout:
        print("[ERROR] vcvars64 failed:", p.stderr[-500:])
        sys.exit(2)
    env = {}
    for line in p.stdout.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            env[k.upper()] = v
    return env


def build(cl, env, target, sources):
    objs = []
    core_names = set(CORE_SOURCES)
    for src in sources:
        full = os.path.join(CORE, src) if src in core_names else os.path.join(HERE, src)
        obj = os.path.join(BUILD, os.path.splitext(os.path.basename(src))[0] + ".obj")
        cmd = [cl, "/nologo", "/std:c++17", "/EHsc", "/W3", "/utf-8",
               "/D_CRT_SECURE_NO_WARNINGS", "/c",
               "/I" + CORE, "/I" + AJ_SRC, "/I" + os.path.join(ROOT, "include"),
               "/Fo" + obj, full]
        r = subprocess.run(cmd, capture_output=True, text=True, env=env,
                           errors="replace")
        combined = r.stdout + r.stderr
        if r.returncode != 0 or ": error" in combined.lower() \
                or "fatal error" in combined.lower():
            print(combined[-3000:])
            print("[ERROR] compile failed:", src)
            sys.exit(1)
        if combined.strip():
            print(combined.strip()[:2000])
        objs.append(obj)
    exe = os.path.join(BUILD, target)
    link = subprocess.run([cl, "/nologo", "/Fe" + exe] + objs,
                          capture_output=True, text=True, env=env, errors="replace")
    if link.returncode != 0:
        print(link.stdout[-3000:])
        print(link.stderr[-3000:])
        print("[ERROR] link failed:", target)
        sys.exit(1)
    print("[OK] built", exe)


def main():
    if not os.path.exists(os.path.join(AJ_SRC, "ArduinoJson.h")):
        print("[ERROR] ArduinoJson not found; run `pio run` first.")
        sys.exit(2)
    os.makedirs(BUILD, exist_ok=True)
    if "--no-vcvars" not in sys.argv:
        env = load_msvc_env()
    else:
        env = dict(os.environ)
    cl = None
    for cand in ("cl.exe", r"bin\Hostx64\x64\cl.exe"):
        p = None
        paths = env.get("PATH", os.environ.get("PATH", "")).split(";")
        for d in paths:
            c = os.path.join(d, cand)
            if os.path.exists(c):
                p = c
                break
        if p:
            cl = p
            break
    if not cl:
        print("[ERROR] cl.exe not on MSVC PATH")
        sys.exit(2)
    print("[info] cl:", cl)
    host_srcs = CORE_SOURCES + ["host_tests.cpp"]
    build(cl, env, "gw_host_tests.exe", host_srcs)
    build(cl, env, "parser_cli.exe", CORE_SOURCES[:4] + ["parser_cli.cpp"])
    build(cl, env, "payload_cli.exe", CORE_SOURCES[:4] + ["payload_cli.cpp"])
    build(cl, env, "cmd_cli.exe", CORE_SOURCES + ["cmd_cli.cpp"])
    if os.path.exists(os.path.join(HERE, 'debug_repro.cpp')):
        build(cl, env, 'debug_repro.exe', CORE_SOURCES + ['debug_repro.cpp'])
    if os.path.exists(os.path.join(HERE, 'debug_crash7.cpp')):
        build(cl, env, 'debug_crash7.exe', CORE_SOURCES + ['debug_crash7.cpp'])
    print("[OK] all host binaries built")


if __name__ == "__main__":
    main()
