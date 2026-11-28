# -*- coding: utf-8 -*-
"""UART 帧编解码与增量解析状态机（测试判据 / test oracle）。

依据：UART_PROTOCOL.md v1.2 §2/§6（v1.1 → v1.2 依据 ADR-0003）
  - SOF=AA 55; version=0x01; flags 接收方忽略; 帧头 seq 为传输层计数器（仅观察）
  - payload_length: 0 ≤ N ≤ 512；>512 拒绝（length_errors）；最大帧 523 B
  - CRC-16/MODBUS 覆盖 version..payload，LSB 在前
  - §2.3 错帧重同步（冻结）：完整性未建立（CRC 失败/长度超限）→ 从错帧 SOF
    之后回扫（有界迭代）；完整性已建立但被拒（version/未知类型/payload 失败）
    → 跳整帧；字节间超时 → 不回扫
  - §6.1 校验顺序（冻结）：长度 → CRC → version → type → payload；
    一帧只归因首个失败项
  - 字节间超时 100 ms（严格大于）：丢弃半帧、复位状态机、计 dropped_frames
  - 五诊断计数器：crc_errors/length_errors/unknown_type/dropped_frames/buffer_overflow
    （计数单位见 §6.2：前四者每帧/每半帧；buffer_overflow 每溢出事件，记在接收环上）

计数器归因（v1.2 §6.2 冻结，Q1/Q7 裁决 ADR-0003 J1/J7）：
  CRC 失败 -> crc_errors；长度超限 -> length_errors；未知类型 -> unknown_type；
  version 错误 / payload 校验失败（含无法关联的 COMMAND）/ 字节间超时半帧 -> dropped_frames；
  接收环形缓冲溢出 -> buffer_overflow（按溢出事件，在 RxRing 上计数）。
  除上述外不重复计数（例如坏 CRC 帧不再叠加 dropped_frames）。
"""

from dataclasses import dataclass
from typing import List, Optional, Union
import json

from .crc import crc16_modbus, crc16_modbus_bytes

SOF = b"\xAA\x55"
PROTOCOL_VERSION = 0x01
MAX_PAYLOAD = 512
MAX_FRAME = 2 + 1 + 1 + 1 + 2 + 2 + MAX_PAYLOAD + 2  # 523
DEFAULT_RING_CAPACITY = 1024          # §2 建议 ≥1024 字节有界环形缓冲
DEFAULT_INTERBYTE_TIMEOUT_MS = 100.0  # §6 帧内字节间隔超时

MSG_TELEMETRY = 0x01
MSG_DEVICE_INFO = 0x02
MSG_HEARTBEAT = 0x03
MSG_COMMAND = 0x10
MSG_RESPONSE = 0x11
MSG_SENSOR_STATUS = 0x12

KNOWN_TYPES = {MSG_TELEMETRY, MSG_DEVICE_INFO, MSG_HEARTBEAT,
               MSG_COMMAND, MSG_RESPONSE, MSG_SENSOR_STATUS}

HEADER_LEN = 7  # version(1)+type(1)+flags(1)+seq(2)+payload_len(2)
SOF_LEN = 2

ST_SCAN_SOF = 0
ST_HEADER = 1
ST_PAYLOAD = 2
ST_CRC = 3

# 事件类别（解析器对外产生的事件流）
EV_FRAME = "frame"              # 帧层接受（payload 合法）
EV_PAYLOAD_BAD = "payload_bad"  # 帧层接受但 payload JSON/schema 失败
EV_CRC_ERROR = "crc_error"
EV_LENGTH_ERROR = "length_error"
EV_UNKNOWN_TYPE = "unknown_type"
EV_VERSION_ERROR = "version_error"
EV_TIMEOUT_DROP = "timeout_drop"
EV_BUFFER_OVERFLOW = "buffer_overflow"


@dataclass
class Counters:
    """§4.3 冻结的五个诊断计数器（HEARTBEAT stats 同名）。"""
    crc_errors: int = 0
    length_errors: int = 0
    unknown_type: int = 0
    dropped_frames: int = 0
    buffer_overflow: int = 0

    def as_dict(self) -> dict:
        return {
            "crc_errors": self.crc_errors,
            "length_errors": self.length_errors,
            "unknown_type": self.unknown_type,
            "dropped_frames": self.dropped_frames,
            "buffer_overflow": self.buffer_overflow,
        }


@dataclass
class ParsedFrame:
    version: int
    message_type: int
    flags: int
    sequence: int          # 帧头传输层 seq（uint16 回绕，仅观察）
    payload: bytes         # 原始字节（UTF-8 JSON，0..512）
    crc: int               # 帧内 CRC 字段值（已验证等于计算值）

    @property
    def payload_text(self) -> str:
        return self.payload.decode("utf-8")

    def summary(self) -> dict:
        return {
            "message_type": self.message_type,
            "sequence": self.sequence,
            "payload_length": len(self.payload),
        }


@dataclass
class FrameEvent:
    kind: str
    detail: str = ""
    frame: Optional[ParsedFrame] = None

    def as_dict(self) -> dict:
        d = {"kind": self.kind, "detail": self.detail}
        if self.frame is not None:
            d["frame"] = self.frame.summary()
        return d


class FrameBuilderError(ValueError):
    pass


def build_frame(message_type: int, payload: Union[bytes, str, dict],
                sequence: int = 0, flags: int = 0x00,
                version: int = PROTOCOL_VERSION,
                crc: Optional[bytes] = None) -> bytes:
    """编码一帧。payload 支持 dict（自动紧凑序列化）/str/bytes。
    发送方字符串约束（UART v1.2 §5）：非 ASCII 字符以 \\uXXXX 转义
    （ensure_ascii=True），合法帧 payload 字节 ∈ {09,0A,0D,20-7E}。
    crc 参数用于注入坏 CRC（测试用途）。"""
    if isinstance(payload, dict):
        payload = json.dumps(payload, separators=(",", ":"),
                             ensure_ascii=True)
    if isinstance(payload, str):
        payload = payload.encode("utf-8")
    payload = bytes(payload)
    if not 0 <= len(payload) <= MAX_PAYLOAD:
        raise FrameBuilderError(
            f"payload_length {len(payload)} 超出 0..{MAX_PAYLOAD}")
    head = bytes((version & 0xFF, message_type & 0xFF, flags & 0xFF)) + \
        bytes((sequence & 0xFF, (sequence >> 8) & 0xFF)) + \
        bytes((len(payload) & 0xFF, (len(payload) >> 8) & 0xFF))
    body = head + payload
    crc_bytes = crc16_modbus_bytes(body) if crc is None else bytes(crc)
    return SOF + body + crc_bytes


class UartFrameParser:
    """增量状态机。feed() 可在任意字节边界调用（模拟半帧/粘连/单次 read 任意长）。

    v1.2 §2.3 重同步：以待处理字节队列驱动字节状态机；
    完整性未建立的错帧（CRC 失败/长度超限）→ 把"错帧已缓冲字节（去掉 SOF）+
    触发字节"重新排回队列头部回扫；完整性已建立但被拒（version/未知类型/
    payload 失败）→ 跳整帧（队列自然从帧后继续）；超时 → 清空队列不回扫。
    回扫每轮恰好移除 2 字节（错帧 SOF），进程必有界；另设迭代上限兜底。

    now_ms 由调用方提供（单调毫秒），使字节间超时向量可确定性复现，不依赖真实时钟。
    """

    RESCAN_ITERATION_CAP = 65536  # 有界迭代兜底（正常输入远达不到）

    def __init__(self, *,
                 interbyte_timeout_ms: float = DEFAULT_INTERBYTE_TIMEOUT_MS,
                 stage_capacity: int = DEFAULT_RING_CAPACITY,
                 validate_payload_json: bool = True):
        self.state = ST_SCAN_SOF
        self.buf = bytearray()            # 当前帧累积缓冲（有界）
        self.stage_capacity = stage_capacity
        self.interbyte_timeout_ms = interbyte_timeout_ms
        self.validate_payload_json = validate_payload_json
        self.counters = Counters()
        self.last_byte_ms: Optional[float] = None
        self._pending = bytearray()       # 待处理字节队列（§2.3 回扫载体）
        self.rescan_budget_exceeded = False

    # ---- 对外主入口 ----
    def feed(self, chunk: bytes, now_ms: float) -> List[FrameEvent]:
        events: List[FrameEvent] = []
        # 字节间超时：帧内间隔超时 -> 丢弃半帧复位，不回扫（§2.3 第 3 类）
        if (self.state != ST_SCAN_SOF and self.last_byte_ms is not None
                and (now_ms - self.last_byte_ms) > self.interbyte_timeout_ms):
            self.counters.dropped_frames += 1
            events.append(FrameEvent(
                EV_TIMEOUT_DROP,
                f"interbyte gap {now_ms - self.last_byte_ms:.1f} ms > "
                f"{self.interbyte_timeout_ms:.0f} ms, dropped "
                f"{len(self.buf)} staged bytes"))
            self._reset()
            self._pending.clear()
        self._pending.extend(bytes(chunk))
        iterations = 0
        while self._pending:
            iterations += 1
            if iterations > self.RESCAN_ITERATION_CAP:
                # 兜底（不应达到：每轮回扫净移 2 字节，进程有界）
                self.rescan_budget_exceeded = True
                self._pending.clear()
                self._reset()
                events.append(FrameEvent(
                    EV_BUFFER_OVERFLOW,
                    "resync iteration budget exceeded; pending bytes dropped"))
                break
            b = self._pending.pop(0)
            staged_before = bytes(self.buf)
            crc0 = self.counters.crc_errors
            len0 = self.counters.length_errors
            events.extend(self._feed_byte(b))
            if (self.counters.crc_errors != crc0
                    or self.counters.length_errors != len0):
                # §2.3 第 1 类（完整性未建立）：从错帧 SOF 之后回扫。
                # staged_before[2:] 去掉错帧 SOF；必须补回触发字节 b，
                # 否则后继帧会少 1 字节而挂起（ADR-0003 原型勘误）。
                if len(staged_before) >= 2:
                    self._pending = bytearray(
                        staged_before[2:] + bytes([b])) + self._pending
        self.last_byte_ms = now_ms
        return events

    @property
    def counters_snapshot(self) -> dict:
        return self.counters.as_dict()

    # ---- 内部 ----
    def _reset(self) -> None:
        """错帧/超时后复位状态机并重新寻找 SOF。"""
        self.state = ST_SCAN_SOF
        self.buf.clear()

    def _feed_byte(self, byte: int) -> List[FrameEvent]:
        events: List[FrameEvent] = []

        if self.state == ST_SCAN_SOF:
            if not self.buf:
                if byte == 0xAA:
                    self.buf.append(byte)
                # 非 AA 噪声字节：直接跳过，不计数（五计数器未定义噪声计数）
                return events
            # buf==[AA]，等待 0x55
            if byte == 0x55:
                self.buf.append(byte)
                self.state = ST_HEADER
            elif byte == 0xAA:
                pass  # 连续 AA：保持 [AA] 继续等 55
            else:
                self.buf.clear()  # 假 SOF：回到扫描
            return events

        # 帧内状态：累积有界缓冲
        self.buf.append(byte)
        if len(self.buf) > self.stage_capacity:
            # 合法最大帧 523 B < 建议容量 1024 B；可达此分支说明线路/实现异常
            self.counters.buffer_overflow += 1
            events.append(FrameEvent(
                EV_BUFFER_OVERFLOW,
                f"staged {len(self.buf)} bytes > capacity "
                f"{self.stage_capacity}, frame discarded"))
            self._reset()
            return events

        if self.state == ST_HEADER:
            if len(self.buf) == SOF_LEN + HEADER_LEN:  # 9
                payload_len = self.buf[7] | (self.buf[8] << 8)
                if payload_len > MAX_PAYLOAD:
                    self.counters.length_errors += 1
                    events.append(FrameEvent(
                        EV_LENGTH_ERROR,
                        f"payload_length {payload_len} > {MAX_PAYLOAD}"))
                    self._reset()
                    return events
                self.state = ST_PAYLOAD if payload_len > 0 else ST_CRC
            return events

        if self.state == ST_PAYLOAD:
            if len(self.buf) == SOF_LEN + HEADER_LEN + self.buf_payload_len():
                self.state = ST_CRC
            return events

        if self.state == ST_CRC:
            need = SOF_LEN + HEADER_LEN + self.buf_payload_len() + 2
            if len(self.buf) < need:
                return events
            # 字节逐个到达，len(buf) 恰在末个 CRC 字节等于 need
            events.extend(self._finalize(bytes(self.buf[:need])))
            self._reset()  # 完成或错帧后均复位；后续字节按新帧扫描（支持粘连）
            return events

        return events

    def buf_payload_len(self) -> int:
        """从已缓冲帧头读取 payload 长度（仅 ST_PAYLOAD/ST_CRC 阶段调用）。"""
        return self.buf[7] | (self.buf[8] << 8)

    def _finalize(self, frame_bytes: bytes) -> List[FrameEvent]:
        """对一完整缓冲帧做 CRC -> version -> type -> payload 判定。"""
        events: List[FrameEvent] = []
        version = frame_bytes[2]
        message_type = frame_bytes[3]
        seq = frame_bytes[5] | (frame_bytes[6] << 8)
        payload_len = frame_bytes[7] | (frame_bytes[8] << 8)
        body = frame_bytes[SOF_LEN:SOF_LEN + HEADER_LEN + payload_len]
        crc_lo = frame_bytes[SOF_LEN + HEADER_LEN + payload_len]
        crc_hi = frame_bytes[SOF_LEN + HEADER_LEN + payload_len + 1]
        rx_crc = crc_lo | (crc_hi << 8)
        calc = crc16_modbus(body)
        if calc != rx_crc:
            self.counters.crc_errors += 1
            events.append(FrameEvent(
                EV_CRC_ERROR,
                f"crc rx=0x{rx_crc:04X} calc=0x{calc:04X}"))
            return events
        if version != PROTOCOL_VERSION:
            self.counters.dropped_frames += 1  # 归因解释见模块 docstring
            events.append(FrameEvent(
                EV_VERSION_ERROR, f"version=0x{version:02X}"))
            return events
        if message_type not in KNOWN_TYPES:
            self.counters.unknown_type += 1
            events.append(FrameEvent(
                EV_UNKNOWN_TYPE, f"message_type=0x{message_type:02X}"))
            return events
        payload = frame_bytes[SOF_LEN + HEADER_LEN:
                              SOF_LEN + HEADER_LEN + payload_len]
        frame = ParsedFrame(version=version, message_type=message_type,
                            flags=frame_bytes[4], sequence=seq,
                            payload=payload, crc=rx_crc)
        if self.validate_payload_json:
            from .payloads import validate_frame_payload
            result = validate_frame_payload(message_type, payload)
            if not result["valid"]:
                self.counters.dropped_frames += 1  # 归因解释见模块 docstring
                events.append(FrameEvent(
                    EV_PAYLOAD_BAD, "; ".join(result["errors"]), frame=frame))
                return events
        events.append(FrameEvent(EV_FRAME, "", frame=frame))
        return events


class RxRing:
    """有界接收环形缓冲模型（模拟 ISR→解析器之间的硬件缓冲，§2 建议 ≥1024 B）。

    push() 超容量即溢出：丢最旧字节并计 overflow 事件（每事件 +1 次）。
    该模型用于 TV-FRAME 缓冲满向量：验证溢出被计数且后续解析可重新同步。
    """

    def __init__(self, capacity: int = DEFAULT_RING_CAPACITY):
        self.capacity = capacity
        self.data = bytearray()
        self.lost_bytes = 0
        self.overflow_events = 0

    def push(self, chunk: bytes) -> bool:
        """返回 False 表示本次 push 发生溢出。"""
        overflowed = False
        for byte in bytes(chunk):
            self.data.append(byte)
            if len(self.data) > self.capacity:
                self.data.pop(0)
                self.lost_bytes += 1
                if not overflowed:
                    self.overflow_events += 1
                    overflowed = True
        return not overflowed

    def drain_to(self, parser: UartFrameParser, now_ms: float) -> List[FrameEvent]:
        events = parser.feed(bytes(self.data), now_ms)
        self.data.clear()
        return events
