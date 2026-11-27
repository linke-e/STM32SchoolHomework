# -*- coding: utf-8 -*-
"""CRC-16/MODBUS 参考实现（测试判据 / test oracle）。

依据：UART_PROTOCOL.md v1.1 §2.2（冻结参数）
  poly=0x8005(反射 0xA001), init=0xFFFF, refin=true, refout=true, xorout=0x0000
  计算范围：version 首字节至 payload 末字节（不含 SOF、不含 CRC 字段）
  验签值："123456789" -> 0x4B37（TV-CRC-001）

本模块属于 Agent 05 测试资产（tools/simulators/** 所有权），
不是产品代码；Agent 01/02/03 的实现须与本项目录实现的行为一致，
冲突时以协议文档为准并走缺陷/ADR 流程。
"""

from typing import Iterable, Tuple

# ---- 实现 1：逐位反射算法（教学式，独立于查表） ----

REFLECTED_POLY = 0xA001  # 0x8005 的位反转
INIT = 0xFFFF
XOROUT = 0x0000
CHECK_VALUE = 0x4B37     # "123456789" 的标准验签值（冻结）
CHECK_INPUT = b"123456789"


def crc16_modbus_bitwise(data: Iterable[int]) -> int:
    """逐位计算 CRC-16/MODBUS。"""
    crc = INIT
    for byte in data:
        crc ^= byte & 0xFF
        for _ in range(8):
            if crc & 0x0001:
                crc = (crc >> 1) ^ REFLECTED_POLY
            else:
                crc >>= 1
    return crc & 0xFFFF


# ---- 实现 2：256 项查表法（独立交叉验证用） ----

def _build_table() -> Tuple[int, ...]:
    table = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ REFLECTED_POLY if c & 1 else c >> 1
        table.append(c & 0xFFFF)
    return tuple(table)


_TABLE = _build_table()


def crc16_modbus_table(data: Iterable[int]) -> int:
    """查表计算 CRC-16/MODBUS（与逐位法互为交叉验证）。"""
    crc = INIT
    for byte in data:
        crc = ((crc >> 8) & 0x00FF) ^ _TABLE[(crc ^ (byte & 0xFF)) & 0x00FF]
    return crc & 0xFFFF


# 项目内默认入口：查表法（两实现对全输入等价，TV-CRC 向量交叉断言）
crc16_modbus = crc16_modbus_table


def crc16_modbus_bytes(data: Iterable[int]) -> bytes:
    """返回线上字节序：低字节（LSB）在前。UART_PROTOCOL v1.1 §2.2。"""
    v = crc16_modbus(data)
    return bytes((v & 0x00FF, (v >> 8) & 0x00FF))


def self_test() -> bool:
    """验签自测：任何使用方启动时应调用（对应 TV-CRC-001）。"""
    return (
        crc16_modbus_bitwise(CHECK_INPUT) == CHECK_VALUE
        and crc16_modbus_table(CHECK_INPUT) == CHECK_VALUE
        and crc16_modbus_bitwise(b"") == INIT  # 空输入保持初值
    )


if __name__ == "__main__":
    ok = self_test()
    print("TV-CRC-001 验签:", "PASS" if ok else "FAIL",
          "0x%04X" % crc16_modbus(CHECK_INPUT))
    raise SystemExit(0 if ok else 1)
