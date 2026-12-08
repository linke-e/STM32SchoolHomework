# -*- coding: utf-8 -*-
"""read_stack_a05.py — STM32 栈水位读取（Soak 起点/终点各一次）。

方法对齐 RPT-T01-008 ④（CR-T01-54 水位取证）：SWD halt + dump
0x20001848..0x20002248（2560 B 栈区，栈顶=0x20002248）扫 0xA5 残留。
派工约束：仅开始/结束各读一次，读毕立即 -run 恢复运行，中途不暂停。

用法: python -I -B read_stack_a05.py <out_prefix>
输出: <out_prefix>.bin + 判读（used 字节数 vs 判据线 1920 B）
"""
import subprocess
import sys
import time
from pathlib import Path

CLI = r"E:\STM32CubeProgrammer_win64\bin\STM32_Programmer_CLI.exe"
STACK_TOP = 0x20002248
STACK_SIZE = 2560
STACK_BASE = STACK_TOP - STACK_SIZE  # 0x20001848
LINE = 1920                          # 判据线
BASELINE = 696                       # 12-07 基线
SWD = "-c port=SWD mode=HotPlug freq=100"


def cli(args: str, log_name: str) -> int:
    cmd = '"%s" %s %s' % (CLI, SWD, args)
    proc = subprocess.run(cmd, shell=True, capture_output=True, text=True,
                          errors="replace", timeout=90)
    out = (proc.stdout or "") + (proc.stderr or "")
    Path(log_name).write_text(out, encoding="utf-8")
    ok = proc.returncode == 0
    print("[%s] exit=%d" % (log_name, proc.returncode))
    if not ok:
        print(out[-600:])
    return 0 if ok else 1


def main() -> int:
    prefix = sys.argv[1] if len(sys.argv) > 1 else "stack"
    bin_path = prefix + ".bin"
    # 1) halt
    if cli("-halt", prefix + "_halt.log"):
        return 2
    time.sleep(0.5)
    # 2) dump 2560 B
    if cli('-u 0x%08X %d "%s"' % (STACK_BASE, STACK_SIZE, bin_path),
           prefix + "_upload.log"):
        cli("-run", prefix + "_run.log")  # 失败也要恢复运行
        return 2
    # 3) 恢复运行（不复位）
    if cli("-run", prefix + "_run.log"):
        return 2
    # 4) 判读（修正算法，2026-12-02 Soak 发现：fill 只涂 [B, fill时SP)，其上
    # 还有 ~92B 启动残留区可能含巧合 0xA5 字节——max(a5) 会误判。正确算法：
    # 从栈底向上第一个非 0xA5 = 历史最深触及点 M，used = E - M + 1。）
    data = open(bin_path, "rb").read()
    assert len(data) == STACK_SIZE, "expect %d bytes, got %d" % (STACK_SIZE, len(data))
    a5 = [i for i, b in enumerate(data) if b == 0xA5]
    print("== stack scan (%s) ==" % prefix)
    if not a5:
        print("VERDICT: FAIL — no 0xA5 residue (fill never ran or overrun past bottom)")
        return 1
    print("preserved 0xA5: %d / %d" % (len(a5), STACK_SIZE))
    m = next((i for i, b in enumerate(data) if b != 0xA5), None)
    if m is None:
        print("VERDICT: PASS — entire region still 0xA5 (stack never touched, used=0)")
        return 0
    used = STACK_SIZE - m + 1
    print("first non-A5 from bottom at idx %d (0x%08X) = deepest touch point M"
          % (m, STACK_BASE + m))
    print("max stack used = %d B (baseline %d B, judgement line %d B)"
          % (used, BASELINE, LINE))
    print("VERDICT:", "PASS" if used <= LINE else "FAIL — exceeds judgement line")
    return 0 if used <= LINE else 1


if __name__ == "__main__":
    sys.exit(main())
