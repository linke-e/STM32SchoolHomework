# -*- coding: utf-8 -*-
"""MQTT envelope 校验与规则判据（测试判据 / test oracle）。

依据：MQTT_PROTOCOL.md v1.1 §1–§10、DATA_SCHEMA.md v1.1 §1/§6
  - envelope 七字段约束；type 五值枚举；type↔Topic 一致性；
    device_id 与 Topic 内 ID 一致性
  - schema_version 三步判定（DATA_SCHEMA §6）：缺失→拒绝；
    主版本相同→接受；主版本不同→拒绝（schema_mismatch, error）
  - message_id：ASCII、长度 1–64、device 内唯一
  - Topic：iot/v1/devices/{device_id}/(telemetry|status|event|command|response)
  - QoS/retain 矩阵（冻结）；LWT = status Topic retained offline envelope
  - event 限频：同一 event_type 未恢复状态下 60 s 最多 1 条；
    成对 *_recovered 不受限频约束
  - QoS 1 幂等：Qt 按 message_id 去重，telemetry 可辅助 device_id+data.sequence
"""

import re
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple

from .payloads import (ID_RE, validate_payload_obj, ERROR_CODE_REGISTRY,
                       RESULT_ENUM_MQTT)

SCHEMA_VERSION_CURRENT = "1.0"
TOPIC_ROOT = "iot/v1/devices"
ENVELOPE_TYPES = ("telemetry", "status", "event", "command", "response")

# §2 Topic/QoS/retain 矩阵（冻结）
TOPIC_QOS_RETAIN: Dict[str, Tuple[int, bool]] = {
    "telemetry": (1, False),
    "status": (1, True),
    "event": (1, False),
    "command": (1, False),
    "response": (1, False),
}

KEEPALIVE_DEFAULT_S = 30
KEEPALIVE_MIN_S = 15
KEEPALIVE_MAX_S = 120

SEVERITY_ENUM = ("info", "warning", "error")

# §6.1 event_type 注册表（V1.0 初始集，冻结）
EVENT_REGISTRY = {
    "gateway_started": "info",
    "wifi_connected": "info",
    "wifi_disconnected": "error",
    "mqtt_connected": "info",
    "mqtt_disconnected": "error",
    "stm32_heartbeat_lost": "error",
    "stm32_heartbeat_recovered": "info",
    "uart_error_rate_high": "warning",
    "publish_failed": "warning",
    "schema_mismatch": "error",
}

# 成对恢复事件：lost -> recovered（recovered 不受限频约束并复位限频状态）
EVENT_RECOVERY_PAIRS = {
    "stm32_heartbeat_lost": "stm32_heartbeat_recovered",
}

RATE_LIMIT_MS = 60_000  # 同一 event_type 未恢复状态下最多每 60 s 1 条

TOPIC_RE = re.compile(
    r"^iot/v1/devices/([a-z0-9_][a-z0-9_-]{0,31})/"
    r"(telemetry|status|event|command|response)$")


class ValidationOutcome(dict):
    @property
    def valid(self) -> bool:
        return bool(self["valid"])


def _outcome(errors: List[str], warnings: List[str]) -> ValidationOutcome:
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


def parse_topic(topic: str) -> Optional[Tuple[str, str]]:
    """解析 Topic → (device_id, leaf)；非法返回 None。"""
    m = TOPIC_RE.match(topic)
    if not m:
        return None
    return m.group(1), m.group(2)


def schema_version_ok(schema_version: object) -> Tuple[bool, str, bool]:
    """DATA_SCHEMA §6 三步判定 → (接受?, 理由, 是否 schema_mismatch 事件)。

    返回 (True, reason, False) 表示接受；
    (False, reason, True) 表示拒绝且需记录 schema_mismatch。
    """
    if schema_version is None or \
            (isinstance(schema_version, str) and schema_version == ""):
        return False, "缺失 schema_version", True
    if not isinstance(schema_version, str):
        return False, f"schema_version 类型非法: {type(schema_version).__name__}", True
    cur_major = SCHEMA_VERSION_CURRENT.split(".", 1)[0]
    got_major = schema_version.split(".", 1)[0]
    if got_major == cur_major:
        return True, "主版本相同，接受（未知可选字段忽略）", False
    return False, (f"主版本不同: got='{schema_version}' "
                   f"cur='{SCHEMA_VERSION_CURRENT}'"), True


def _check_envelope_common(msg: object, topic: str, errors: List[str],
                           warnings: List[str]) -> Optional[Tuple[str, str]]:
    """envelope 字段 + Topic 一致性校验。返回 (device_id, leaf) 或 None。

    envelope 有两种冻结形态（§3.1 vs §7.1/§7.2）：
      - telemetry/status/event：七字段全量（含 timestamp_utc_ms/gateway_uptime_ms/data）；
      - command/response：轻量形态（无 timestamp_utc_ms/gateway_uptime_ms/data，
        command 携带 command/parameters，response 携带 result/error_code/message/applied）。
    """
    if not isinstance(msg, dict):
        errors.append("消息必须是 JSON object")
        return None
    parsed = parse_topic(topic)
    if parsed is None:
        errors.append(f"Topic 非法: '{topic}'（应为 {TOPIC_ROOT}/{{device_id}}/"
                      f"{{telemetry|status|event|command|response}}）")
        return None
    device_id_topic, leaf = parsed

    # schema_version 三步判定
    ok, reason, mismatch = schema_version_ok(msg.get("schema_version"))
    if not ok:
        errors.append(f"schema_version 判定拒绝: {reason}"
                      + ("（记 schema_mismatch, error）" if mismatch else ""))
        # 不中断：继续收集其他错误以便一次性诊断

    # message_id：ASCII、1–64
    mid = msg.get("message_id")
    if not isinstance(mid, str) or not (1 <= len(mid) <= 64):
        errors.append(f"message_id 必填且长度必须为 1–64，got {mid!r}")
    elif not mid.isascii():
        errors.append("message_id 必须为 ASCII")

    # device_id：格式 + 与 Topic 一致
    dev = msg.get("device_id")
    if not isinstance(dev, str) or not ID_RE.match(dev):
        errors.append(f"device_id='{dev}' 缺失或不符合 ID 格式")
    elif dev != device_id_topic:
        errors.append(f"device_id('{dev}') 与 Topic 内('{device_id_topic}')"
                      f"不一致，必须丢弃并记录")

    mtype = msg.get("type")
    if mtype not in ENVELOPE_TYPES:
        errors.append(f"type='{mtype}' 不在冻结枚举 {'|'.join(ENVELOPE_TYPES)}")
        return None

    # type↔Topic 一致性（§3.1）
    if mtype != leaf:
        errors.append(f"type('{mtype}') 与 Topic('{leaf}') 不一致，"
                      f"必须丢弃并记录")

    if leaf in ("telemetry", "status", "event"):
        ts = msg.get("timestamp_utc_ms")
        if ts is not None and not isinstance(ts, int) or isinstance(ts, bool):
            errors.append("timestamp_utc_ms 必须为 int 或 null（未同步必须为 null）")

        up = msg.get("gateway_uptime_ms")
        if not isinstance(up, int) or isinstance(up, bool) or up < 0:
            errors.append("gateway_uptime_ms 必填且必须为非负 int（单调毫秒）")

        data = msg.get("data")
        if not isinstance(data, dict):
            errors.append("data 必填且必须为 object（结构由 type 决定）")
            return None
    return dev, leaf


def validate_mqtt_message(msg: object, topic: str, *,
                          mqtt_layer_response: bool = True) \
        -> ValidationOutcome:
    """整条 MQTT 消息校验（envelope + data）。

    §10：每条消息必须先完成字段校验与 device_id/Topic 一致性校验再进业务。
    envelope 失败时仍尽力校验 data 并汇总全部错误。
    """
    errors: List[str] = []
    warnings: List[str] = []
    parsed = _check_envelope_common(msg, topic, errors, warnings)
    if parsed is not None:
        _, leaf = parsed
        if leaf == "telemetry":
            out = validate_payload_obj("telemetry_data_mqtt", msg.get("data"))
            errors.extend(out["errors"])
            warnings.extend(out["warnings"])
        elif leaf == "status":
            data = msg["data"]  # 全量形态：common 校验已保证 data 为 object
            state = data.get("state")
            if state not in ("online", "offline"):
                errors.append(f"status.data.state='{state}' 不在冻结枚举 "
                              f"online|offline")
            fw = data.get("firmware_version")
            if fw is not None and not isinstance(fw, str):
                errors.append("firmware_version 必须为 string 或 null"
                              "（LWT offline 允许 null）")
            rssi = data.get("wifi_rssi_dbm")
            if rssi is not None and not isinstance(rssi, int):
                errors.append("wifi_rssi_dbm 必须为 int 或 null")
            bc = data.get("broker_connected")
            if not isinstance(bc, bool):
                errors.append("broker_connected 必填且必须为 bool")
        elif leaf == "event":
            data = msg["data"]
            etype = data.get("event_type")
            severity = data.get("severity")
            message = data.get("message")
            if not isinstance(etype, str) or not etype:
                errors.append("event.data.event_type 必填（非空 string）")
            elif etype not in EVENT_REGISTRY:
                errors.append(f"event_type='{etype}' 不在 §6.1 冻结注册表"
                              f"（新增必须经 ADR）")
            if severity not in SEVERITY_ENUM:
                errors.append(f"severity='{severity}' 不在冻结枚举 "
                              f"info|warning|error")
            elif isinstance(etype, str) and etype in EVENT_REGISTRY \
                    and severity != EVENT_REGISTRY[etype]:
                warnings.append(f"severity='{severity}' 与注册表默认 "
                                f"'{EVENT_REGISTRY[etype]}' 不一致"
                                f"（允许偏差，需说明）")
            if not isinstance(message, str) or not message:
                errors.append("event.data.message 必填（非空 string）")
        elif leaf == "command":
            # §7.1：command/parameters/command_id 在消息层（轻量 envelope，无 data）
            for key in ("command_id", "command", "parameters"):
                if key not in msg:
                    errors.append(f"command 消息缺少必填字段 {key}")
            out = validate_payload_obj(
                "command", {"command_id": msg.get("command_id"),
                            "command": msg.get("command"),
                            "parameters": msg.get("parameters")})
            errors.extend(out["errors"])
            warnings.extend(out["warnings"])
        elif leaf == "response":
            # §7.2：result/error_code/message/applied 与 command_id 位于消息层
            resp_obj = {k: msg[k] for k in
                        ("command_id", "result", "error_code", "message",
                         "applied") if k in msg}
            out = validate_payload_obj("response", resp_obj,
                                       mqtt_layer=mqtt_layer_response)
            errors.extend(out["errors"])
            warnings.extend(out["warnings"])
    return _outcome(errors, warnings)


# ---- LWT ----

def build_lwt_offline(device_id: str, gateway_uptime_ms: int,
                      message_id: str = "lwt-offline") -> Tuple[str, dict]:
    """构造 ESP LWT 消息 → (topic, payload_obj)。§1/§5。"""
    payload = {
        "schema_version": SCHEMA_VERSION_CURRENT,
        "message_id": message_id,
        "device_id": device_id,
        "timestamp_utc_ms": None,      # LWT 时无法保证时间源
        "gateway_uptime_ms": gateway_uptime_ms,
        "type": "status",
        "data": {
            "state": "offline",
            "firmware_version": None,  # LWT 允许 null
            "wifi_rssi_dbm": None,     # LWT 允许 null
            "broker_connected": False,
        },
    }
    return f"{TOPIC_ROOT}/{device_id}/status", payload


# ---- event 限频判据 ----

class EventRateLimiter:
    """同一 event_type 未恢复状态下 60 s 最多 1 条（§6）。

    - 成对 *_recovered 不受限频约束；
    - recovered 到达即复位对应 lost 类型的限频状态（视为"已恢复"）；
    - uart_error_rate_high / publish_failed 在 V1.0 注册表无 recovered 对，
      按持续"未恢复"处理（持续 60 s 限频）。
    """

    def __init__(self, window_ms: int = RATE_LIMIT_MS):
        self.window_ms = window_ms
        self.last_ms: Dict[str, int] = {}
        self.in_flight: Dict[str, bool] = {}  # 该类型是否处于"未恢复"

    def allow(self, event_type: str, now_ms: int) -> Tuple[bool, str]:
        """→ (是否允许发布, 理由)。"""
        if event_type not in EVENT_REGISTRY:
            return False, f"event_type '{event_type}' 不在冻结注册表"
        recovered_for = None
        for lost, rec in EVENT_RECOVERY_PAIRS.items():
            if rec == event_type:
                recovered_for = lost
        if recovered_for is not None:
            # recovered 不受限频，且复位 lost 状态
            self.in_flight[recovered_for] = False
            self.last_ms.pop(recovered_for, None)
            return True, "成对 recovered 事件不受限频约束"
        last = self.last_ms.get(event_type)
        if last is not None and (now_ms - last) < self.window_ms:
            return False, (f"'{event_type}' 距上次发布 {now_ms - last} ms "
                           f"< {self.window_ms} ms（未恢复状态限频）")
        self.last_ms[event_type] = now_ms
        self.in_flight[event_type] = True
        return True, "允许发布"


# ---- QoS 1 幂等判据 ----

class MessageIdDedup:
    """Qt 按 message_id 幂等（§10）：device 内重复 → 跳过。"""

    def __init__(self):
        self._seen: Dict[str, set] = {}
        self.duplicates = 0

    def first_time(self, device_id: str, message_id: str) -> bool:
        seen = self._seen.setdefault(device_id, set())
        if message_id in seen:
            self.duplicates += 1
            return False
        seen.add(message_id)
        return True

# 重发策略（UART §7）的判据位于 commands.retry_policy（命令域归属）
