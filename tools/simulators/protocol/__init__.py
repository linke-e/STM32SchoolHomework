# -*- coding: utf-8 -*-
"""tools/simulators/protocol — 协议参考实现（测试判据 / test oracle）。

Agent 05 测试资产。所有协议测试向量（tests/vectors/TV-*/）以本包为
可执行判据在 PC 侧运行（SIMULATED）；Agent 01/02/03 的产品实现须通过
同一向量集。冲突时以 docs/protocol/*.md v1.1 为唯一权威。

模块：
  crc       — CRC-16/MODBUS（双实现交叉验证 + 0x4B37 验签）
  frame     — UART 帧编解码 + 增量解析状态机 + 五诊断计数器
  payloads  — 六类 UART payload 校验器
  mqtt      — MQTT envelope/Topic/schema_version/event 限频/幂等判据
  commands  — 命令白名单 × result×error_code 矩阵 + 命令生命周期
"""

from . import crc, frame, payloads, mqtt, commands

__all__ = ["crc", "frame", "payloads", "mqtt", "commands"]
__version__ = "1.0.0"
