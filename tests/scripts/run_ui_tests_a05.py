# -*- coding: utf-8 -*-
"""Agent 05 UI 测试独立复跑运行器（首批 UI 测试，T-04 复核）。

配方：desktop/qt-app/src/infrastructure/docs/API_USAGE.md §1 配方 A
（审查/复现；仓库内全新构建），构建目录独立为 build-a05——不触碰
Agent 04 交付时使用的 build/（留给 Agent 00 检查其产物）。

用法（在任意目录）：
    python -I -B tests/scripts/run_ui_tests_a05.py configure|build|ctest|all

坑位对齐（API_USAGE §1 / 项目记忆）：
  - 先 cd 到 qt-app 再用相对路径（中文绝对路径作 -S/-B 会崩 0xC0000409）
  - 显式 -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl（工具集 14.52）
  - 输出全部写日志文件（GBK 控制台不可打印中文）
  - 全程不修改任何 CMakeLists → 不触发 ninja regen（坑位④）
"""

import os
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(r"E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统")
QTAPP = REPO / "desktop" / "qt-app"
BUILD = QTAPP / "build-a05"
LOGS = REPO / "tests" / "reports" / "latest" / "ui_verify_logs"
VCVARS = r"D:\Visual Studio 2026\VS\VC\Auxiliary\Build\vcvars64.bat"
CMAKE = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\cmake.exe"
CTEST = r"D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe"
QT_BIN = r"D:\BuildRequire\Qt\6.11.2\msvc2022_64\bin"


def run(cmd: str, cwd: Path, log_name: str) -> int:
    LOGS.mkdir(parents=True, exist_ok=True)
    log_path = LOGS / log_name
    print(f"[run] {log_name}: {cmd[:120]}...")
    t0 = time.perf_counter()
    with open(log_path, "wb") as lf:
        proc = subprocess.run(cmd, cwd=str(cwd), shell=True,
                              stdout=lf, stderr=subprocess.STDOUT,
                              stdin=subprocess.DEVNULL)
    dt = time.perf_counter() - t0
    print(f"[run] exit={proc.returncode} ({dt:.1f}s) -> {log_path}")
    return proc.returncode


def configure() -> int:
    cmd = (f'call "{VCVARS}" && cd /d "{QTAPP}" && "{CMAKE}" -G Ninja '
           f'-DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl '
           f'-DCMAKE_BUILD_TYPE=Release '
           f'-DCMAKE_PREFIX_PATH=D:/BuildRequire/Qt/6.11.2/msvc2022_64 '
           f'-S . -B build-a05')
    return run(cmd, QTAPP, "a05_configure.log")


def build() -> int:
    cmd = (f'call "{VCVARS}" && "{CMAKE}" --build "{BUILD}" --parallel 8')
    return run(cmd, QTAPP, "a05_build.log")


def ctest() -> int:
    env = os.environ.copy()
    env["PATH"] = QT_BIN + os.pathsep + env.get("PATH", "")
    LOGS.mkdir(parents=True, exist_ok=True)
    log_path = LOGS / "a05_ctest.log"
    print(f"[run] ctest (output-on-failure) -> {log_path}")
    t0 = time.perf_counter()
    with open(log_path, "wb") as lf:
        proc = subprocess.run([CTEST, "--output-on-failure"],
                              cwd=str(BUILD), env=env,
                              stdout=lf, stderr=subprocess.STDOUT,
                              stdin=subprocess.DEVNULL)
    dt = time.perf_counter() - t0
    print(f"[run] exit={proc.returncode} ({dt:.1f}s)")
    return proc.returncode


def main() -> int:
    mode = sys.argv[1] if len(sys.argv) > 1 else "all"
    if mode == "configure":
        return configure()
    if mode == "build":
        return build()
    if mode == "ctest":
        return ctest()
    rc = configure()
    if rc:
        return rc
    rc = build()
    if rc:
        return rc
    return ctest()


if __name__ == "__main__":
    sys.exit(main())
