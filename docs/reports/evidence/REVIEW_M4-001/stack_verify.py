# Agent 00: recompute the STM32 stack watermark from the raw dumps.
import glob, os
out = open(r"C:\Windows\TEMP\a00r6\stack_verify.txt", "w", encoding="utf-8")
REPO = os.path.join("E:\Cache\RemoteStore", [n for n in os.listdir("E:\Cache\RemoteStore") if n.startswith("\u57fa\u4e8e")][0])
BASE, SIZE = 0x20001848, 2560
files = sorted(glob.glob(os.path.join(REPO, "tests", "reports", "evidence", "RPT-T05-006_soak9h", "stack", "*.bin"))) + \
        sorted(glob.glob(os.path.join(REPO, "firmware", "stm32", "reports", "evidence", "RPT-T01-008", "*.bin")))
for p in files:
    d = open(p, "rb").read()
    # A: lowest address that is no longer 0xA5 (deepest point ever touched)
    low = next((i for i, b in enumerate(d) if b != 0xA5), None)
    # B: highest address that still holds 0xA5 (the legacy "max 0xA5" reading)
    hi = max((i for i, b in enumerate(d) if b == 0xA5), default=None)
    a5 = d.count(0xA5)
    out.write("%s size=%d\n  A deepest non-A5 at 0x%08X -> bytes used above it = %d (inclusive %d)\n  B highest remaining A5 at 0x%08X -> legacy reading = %d B\n  A5 bytes remaining=%d of %d\n" % (
        os.path.relpath(p, REPO), len(d), BASE + low, SIZE - low, SIZE - low + 1 if low is not None else 0,
        BASE + hi, SIZE - 1 - hi, a5, SIZE))
    if low is not None:
        out.write("  bytes around the deepest point: %s\n" % d[max(0, low - 8):low + 12].hex(" "))
out.close()
