# -*- coding: utf-8 -*-
"""MQTT envelope 校验与规则判据（测试判据 / test oracle）。

依据：MQTT_PROTOCOL.md v1.2 §1–§11、DATA_SCHEMA.md v1.2 §1/§5/§6
  - Topic：iot/v1/devices/{device_id}/(telemetry|status|event|command|response)，
    精确整串匹配（尾随换行非法，OD-1）
  - schema_version：^[0-9]+\.[0-9]+$ 格式 + 三步判定（缺失/格式非法 → 拒绝+
    schema_mismatch；主版本**字符串**相同 → 接受；不同 → 拒绝）
  - message_id：^[A-Za-z0-9_-]{1,64}$（精确整串匹配）
  - §3.2 按类型必填矩阵：五类均必填 schema_version/message_id/device_id/type；
    timestamp_utc_ms 五类均必填（command 必须为非 null int；其余 int|null）；
    gateway_uptime_ms 必填于网关四类（command 不得携带→出现则忽略）；
    data 必填于 telemetry/status/event（response 条件必填；command 不得携带）
  - §3.3 接收校验八步顺序
  - §5 status：firmware_version/wifi_rssi_dbm 键必填（值可 null，RSSI −128..0）
  - §6 event 注册表 11 项（含 uart_error_rate_recovered）；severity 必须等于
    注册表值；限频适用集 {heartbeat_lost, uart_error_rate_high, publish_failed}，
    <60000 ms 抑制、≥60000 允许；recovered 不受限频并复位对应 lost
  - §7.2 response：result↔错误码类别对应；applied/data 条件必填（情形矩阵）
  - §7.3 查询响应 data 按 §7.3 结构校验（OD-3 修复）
  - §10 幂等范围：telemetry/event/response 按 message_id；**status 不去重**（J9）
  - §11 ESP：串行处理、command_id 幂等缓存（LRU 16）、时序预算 4200 < 5000
"""

import re
from collections import OrderedDict
from typing import Dict, List, Optional, Tuple

from .payloads import (ID_RE, MESSAGE_ID_RE, SCHEMA_VERSION_RE,
                       validate_payload_obj, validate_query_data,
                       ERROR_CODE_REGISTRY, RESULT_CATEGORY,
                       UINT32_MAX, RSSI_MIN, RSSI_MAX)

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

# §1/§10 连接策略（冻结）
CLEAN_SESSION = True                 # J10：两端 CleanSession=true
STATUS_REFRESH_MS = 60_000           # J11：在线期间 retained status 刷新
STATUS_REFRESH_MIN_MS = 10_000
STATUS_REFRESH_MAX_MS = 3_600_000
RECONNECT_BACKOFF_INITIAL_MS = 1000
RECONNECT_BACKOFF_MULTIPLIER = 2
RECONNECT_BACKOFF_CAP_MS = 60_000

SEVERITY_ENUM = ("info", "warning", "error")

# §6.1 event_type 注册表（V1.0 冻结，11 项；新增必须经 ADR）
EVENT_REGISTRY = {
    "gateway_started": "info",
    "wifi_connected": "info",
    "wifi_disconnected": "error",
    "mqtt_connected": "info",
    "mqtt_disconnected": "error",
    "stm32_heartbeat_lost": "error",
    "stm32_heartbeat_recovered": "info",
    "uart_error_rate_high": "warning",
    "uart_error_rate_recovered": "info",
    "publish_failed": "warning",
    "schema_mismatch": "error",
}

# §6.2 限频适用集（冻结）与成对恢复事件
RATE_LIMITED_EVENTS = {"stm32_heartbeat_lost", "uart_error_rate_high",
                       "publish_failed"}
EVENT_RECOVERY_PAIRS = {
    "stm32_heartbeat_lost": "stm32_heartbeat_recovered",
    "uart_error_rate_high": "uart_error_rate_recovered",
}
RATE_LIMIT_MS = 60_000  # <60000 抑制；≥60000 允许

TOPIC_RE = re.compile(
    r"iot/v1/devices/([a-z0-9_][a-z0-9_-]{0,31})/"
    r"(telemetry|status|event|command|response)")

# §3.2 类型专属必填字段
RESPONSE_REQUIRED = ("command_id", "result", "error_code", "message")
COMMAND_REQUIRED = ("command_id", "command", "parameters")


class ValidationOutcome(dict):
    @property
    def valid(self) -> bool:
        return bool(self["valid"])


def _outcome(errors: List[str], warnings: List[str]) -> ValidationOutcome:
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


def parse_topic(topic: str) -> Optional[Tuple[str, str]]:
    """解析 Topic → (device_id, leaf)；非法（含尾随换行）返回 None。

    使用 fullmatch 整串匹配（OD-1：行尾锚点 $ 会放行尾随换行）。"""
    m = TOPIC_RE.fullmatch(topic) if isinstance(topic, str) else None
    if not m:
        return None
    return m.group(1), m.group(2)


def schema_version_ok(schema_version: object) -> Tuple[bool, str, bool]:
    """DATA_SCHEMA §6 三步判定 → (接受?, 理由, 是否 schema_mismatch 事件)。

    1. 缺失或格式非法（^[0-9]+\.[0-9]+$ 整串匹配）→ 拒绝 + schema_mismatch；
    2. 主版本号（点号前部分，字符串精确比较——'01.0' 的主版本 '01' ≠ '1'）
       相同 → 接受；
    3. 主版本不同 → 拒绝 + schema_mismatch。
    """
    if schema_version is None:
        return False, "缺失 schema_version", True
    if not isinstance(schema_version, str) \
            or SCHEMA_VERSION_RE.fullmatch(schema_version) is None:
        return False, (f"schema_version 格式非法: {schema_version!r}"
                       f"（须匹配 ^[0-9]+\\.[0-9]+$）"), True
    cur_major = SCHEMA_VERSION_CURRENT.split(".", 1)[0]
    got_major = schema_version.split(".", 1)[0]
    if got_major == cur_major:
        return True, "主版本相同，接受（未知可选字段忽略）", False
    return False, (f"主版本不同: got='{schema_version}' "
                   f"cur='{SCHEMA_VERSION_CURRENT}'"), True


def _check_envelope_common(msg: object, topic: str, errors: List[str],
                           warnings: List[str]) -> Optional[Tuple[str, str]]:
    """§3.3 八步校验的第 1–7 步（envelope 层 + 按类型必填矩阵）。

    返回 (device_id, leaf) 或 None（Topic/JSON/type 级失败，无法继续）。
    """
    if not isinstance(msg, dict):
        errors.append("消息必须是 JSON object")
        return None
    parsed = parse_topic(topic)
    if parsed is None:
        errors.append(f"Topic 非法: {topic!r}（应为 {TOPIC_ROOT}/{{device_id}}/"
                      f"{{telemetry|status|event|command|response}}，"
                      f"精确整串）")
        return None
    device_id_topic, leaf = parsed

    # 第 3 步：schema_version（缺失/格式非法/主版本不同 → 拒绝 + mismatch）
    ok, reason, mismatch = schema_version_ok(msg.get("schema_version"))
    if not ok:
        errors.append(f"schema_version 判定拒绝: {reason}"
                      + ("（记 schema_mismatch, error）" if mismatch else ""))

    # 第 4 步：message_id 格式（精确整串）
    mid = msg.get("message_id")
    if not isinstance(mid, str) or MESSAGE_ID_RE.fullmatch(mid) is None:
        errors.append(f"message_id={mid!r} 不符合格式 "
                      f"^[A-Za-z0-9_-]{{1,64}}$（精确整串匹配）")

    # 第 5 步：device_id 格式 + 与 Topic 一致
    dev = msg.get("device_id")
    if not isinstance(dev, str) or ID_RE.fullmatch(dev) is None:
        errors.append(f"device_id={dev!r} 缺失或不符合 ID 格式")
    elif dev != device_id_topic:
        errors.append(f"device_id('{dev}') 与 Topic 内('{device_id_topic}')"
                      f"不一致，必须丢弃并记录")

    mtype = msg.get("type")
    if mtype not in ENVELOPE_TYPES:
        errors.append(f"type='{mtype}' 不在冻结枚举 {'|'.join(ENVELOPE_TYPES)}")
        return None

    # 第 6 步：type ↔ Topic 一致性
    if mtype != leaf:
        errors.append(f"type('{mtype}') 与 Topic('{leaf}') 不一致，"
                      f"必须丢弃并记录")

    # 第 7 步：按类型的时间字段与 data 必填矩阵（§3.2 冻结）
    ts = msg.get("timestamp_utc_ms")
    if mtype == "command":
        if not isinstance(ts, int) or isinstance(ts, bool) or ts < 0:
            errors.append("command.timestamp_utc_ms 必填且必须为非负 int"
                          "（Qt 生成命令时刻，不得为 null，§3.2）")
    else:
        if ts is not None and (not isinstance(ts, int) or isinstance(ts, bool)):
            errors.append("timestamp_utc_ms 必须为 int 或 null"
                          "（未同步必须为 null）")
        elif isinstance(ts, int) and ts < 0:
            errors.append("timestamp_utc_ms 必须为 ≥0 的 UTC Unix 毫秒")

    if mtype == "command":
        # gateway_uptime_ms/data 不得携带；出现则忽略（§3.2）
        pass
    elif mtype == "response":
        up = msg.get("gateway_uptime_ms")
        if not isinstance(up, int) or isinstance(up, bool) \
                or not (0 <= up <= UINT32_MAX):
            errors.append("gateway_uptime_ms 必填且必须为 uint32"
                          "（网关四类消息共用 envelope 构造路径，§3.2）")
        # data 条件必填：仅查询类 success 响应必填；其余不得携带
        # （§3.2/§7.2 情形矩阵——在 _validate_response_message 中判定）
    else:  # telemetry/status/event
        up = msg.get("gateway_uptime_ms")
        if not isinstance(up, int) or isinstance(up, bool) \
                or not (0 <= up <= UINT32_MAX):
            errors.append("gateway_uptime_ms 必填且必须为 uint32"
                          "（网关四类消息共用 envelope 构造路径，§3.2）")
        data = msg.get("data")
        if not isinstance(data, dict):
            errors.append("data 必填且必须为 object（结构由 type 决定）")
            return None
    return dev, leaf


def validate_mqtt_message(msg: object, topic: str, *,
                          query_command: Optional[str] = None) \
        -> ValidationOutcome:
    """整条 MQTT 消息校验（§3.3 八步 + data）。

    query_command：response 的关联命令名（get_device_info/get_sensor_status/
    set_sampling_interval），用于 §7.2 情形矩阵与 §7.3 data 结构校验；
    None 时按无 context 规则校验（data 出现则须匹配任一查询结构）。
    """
    errors: List[str] = []
    warnings: List[str] = []
    parsed = _check_envelope_common(msg, topic, errors, warnings)
    if parsed is not None:
        _, leaf = parsed
        if leaf == "telemetry":
            out = validate_payload_obj("telemetry_data_mqtt", msg["data"])
            errors.extend(out["errors"])
            warnings.extend(out["warnings"])
        elif leaf == "status":
            data = msg["data"]
            state = data.get("state")
            if state not in ("online", "offline"):
                errors.append(f"status.data.state='{state}' 不在冻结枚举 "
                              f"online|offline")
            # §5：键必填（遗嘱中值为 null；键缺失即校验失败，OD-7 修复）
            if "firmware_version" not in data:
                errors.append("status.data.firmware_version 键必填"
                              "（遗嘱中为 null）")
            elif data["firmware_version"] is not None \
                    and not isinstance(data["firmware_version"], str):
                errors.append("firmware_version 必须为 string 或 null")
            if "wifi_rssi_dbm" not in data:
                errors.append("status.data.wifi_rssi_dbm 键必填（未知为 null）")
            else:
                rssi = data["wifi_rssi_dbm"]
                if rssi is not None:
                    if not isinstance(rssi, int) or isinstance(rssi, bool):
                        errors.append("wifi_rssi_dbm 必须为 int 或 null")
                    elif not (RSSI_MIN <= rssi <= RSSI_MAX):
                        errors.append(f"wifi_rssi_dbm={rssi} 超出有效范围 "
                                      f"[{RSSI_MIN}, {RSSI_MAX}]")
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
                # OD-8 修复：severity 必须等于注册表值（拒绝，不再仅告警）
                errors.append(f"severity='{severity}' ≠ 注册表值 "
                              f"'{EVENT_REGISTRY[etype]}'（§6：必须等于）")
            if not isinstance(message, str) or not (1 <= len(message) <= 256):
                errors.append("event.data.message 必填且长度为 1..256 字符")
        elif leaf == "command":
            # §7.1：command/parameters/command_id 在消息层（data 不得携带）
            for key in COMMAND_REQUIRED:
                if key not in msg:
                    errors.append(f"command 消息缺少必填字段 {key}")
            out = validate_payload_obj(
                "command", {"command_id": msg.get("command_id"),
                            "command": msg.get("command"),
                            "parameters": msg.get("parameters")})
            errors.extend(out["errors"])
            warnings.extend(out["warnings"])
        elif leaf == "response":
            _validate_response_message(msg, query_command, errors, warnings)
    return _outcome(errors, warnings)


def _validate_response_message(msg: dict, query_command: Optional[str],
                               errors: List[str], warnings: List[str]) -> None:
    """§7.2 response 校验：必填字段 + result↔类别 + applied/data 条件矩阵。"""
    for key in RESPONSE_REQUIRED:
        if key not in msg:
            errors.append(f"response 消息缺少必填字段 {key}")
    resp_obj = {k: msg[k] for k in
                ("command_id", "result", "error_code", "message", "applied")
                if k in msg}
    out = validate_payload_obj("response", resp_obj, mqtt_layer=True)
    errors.extend(out["errors"])
    warnings.extend(out["warnings"])
    result = msg.get("result")
    has_data = "data" in msg
    has_applied = "applied" in msg
    if result == "success":
        if query_command in ("get_device_info", "get_sensor_status"):
            # 情形矩阵：查询 success → data 必填（§7.3 结构）、applied 不得出现
            if not has_data:
                errors.append(f"{query_command} 的 success 响应必填 data"
                              f"（§7.2 情形矩阵）")
            else:
                q = validate_query_data(query_command, msg["data"])
                errors.extend(q["errors"])
                warnings.extend(q["warnings"])
            if has_applied:
                errors.append("查询类 success 响应不得携带 applied"
                              "（§7.2 情形矩阵）")
        elif query_command == "set_sampling_interval":
            if has_data:
                errors.append("set_sampling_interval 的 success 响应不得携带"
                              " data（§7.2 情形矩阵）")
            if not has_applied:
                errors.append("set_sampling_interval 的 success 响应必填 "
                              "applied（含 interval_ms，§7.2）")
        else:
            # 无 context：data 出现须匹配任一查询结构（OD-3）
            if has_data:
                q = validate_query_data(None, msg["data"])
                errors.extend(q["errors"])
                warnings.extend(q["warnings"])
    else:
        # 非 success 响应不得携带 data/applied（§7.2：其余不得携带）
        if has_data:
            errors.append(f"result={result} 时不得携带 data"
                          f"（仅查询类 success 响应允许，§7.2）")
        if has_applied:
            errors.append(f"result={result} 时不得携带 applied"
                          f"（仅 set_sampling_interval success 响应允许）")


# ---- LWT ----

def build_lwt_offline(device_id: str, gateway_uptime_ms: int,
                      message_id: Optional[str] = None) -> Tuple[str, dict]:
    """构造 ESP LWT 消息 → (topic, payload_obj)。§1/§5。

    message_id 每次连接必须新生成（J9：一次会话内固定，跨连接新生成）。"""
    payload = {
        "schema_version": SCHEMA_VERSION_CURRENT,
        "message_id": message_id or ("lwt-" + str(gateway_uptime_ms)),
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
    """§6.2 限频：适用集 {stm32_heartbeat_lost, uart_error_rate_high,
    publish_failed}；同一类型距上次发布不足 60000 ms 的新触发被抑制
    （≥60000 可再发布）。成对 recovered 不受限频并复位对应 lost 状态。
    注册表内其他类型（gateway_started/mqtt_connected 等）不受限频。"""

    def __init__(self, window_ms: int = RATE_LIMIT_MS):
        self.window_ms = window_ms
        self.last_ms: Dict[str, int] = {}

    def allow(self, event_type: str, now_ms: int) -> Tuple[bool, str]:
        """→ (是否允许发布, 理由)。"""
        if event_type not in EVENT_REGISTRY:
            return False, f"event_type '{event_type}' 不在冻结注册表"
        for lost, rec in EVENT_RECOVERY_PAIRS.items():
            if rec == event_type:
                self.last_ms.pop(lost, None)  # 复位对应 lost 限频状态
                return True, "成对 recovered 事件不受限频约束"
        if event_type not in RATE_LIMITED_EVENTS:
            return True, "不在限频适用集（§6.2），允许发布"
        last = self.last_ms.get(event_type)
        if last is not None and (now_ms - last) < self.window_ms:
            return False, (f"'{event_type}' 距上次发布 {now_ms - last} ms "
                           f"< {self.window_ms} ms（限频抑制）")
        self.last_ms[event_type] = now_ms
        return True, "允许发布"


# ---- QoS 1 幂等判据 ----

class MessageIdDedup:
    """§10 幂等范围（J9 冻结）：telemetry/event/response 按 message_id 去重
    （device 内唯一）；**status 不去重**（遗嘱 message_id 一次会话内固定，
    去重会吞掉第二次掉线）——status 消息恒返回 True（处理，最后到达者为准）。"""

    def __init__(self):
        self._seen: Dict[str, set] = {}
        self.duplicates = 0

    def first_time(self, device_id: str, message_id: str,
                   mtype: Optional[str] = None) -> bool:
        if mtype == "status":
            return True  # §5：status 不做 message_id 去重
        seen = self._seen.setdefault(device_id, set())
        if message_id in seen:
            self.duplicates += 1
            return False
        seen.add(message_id)
        return True


# ---- 心跳超时看门狗（§9；CR-05-17 新增判据模型）----

class HeartbeatWatchdog:
    """ESP 心跳看门狗：距最近一次合法 HEARTBEAT 的时间**严格大于**
    heartbeat_timeout_ms（默认 30000）→ lost；再次收到合法 HEARTBEAT
    → recovered。恰为 30000 ms 不触发（§9：严格大于）。"""

    def __init__(self, timeout_ms: int = 30000):
        self.timeout_ms = timeout_ms
        self.last_heartbeat_ms: Optional[int] = None
        self.lost = False

    def on_heartbeat(self, now_ms: int) -> List[str]:
        """收到合法 HEARTBEAT。返回应发布的事件（恢复时含
        stm32_heartbeat_recovered）。"""
        events: List[str] = []
        if self.lost:
            events.append("stm32_heartbeat_recovered")
            self.lost = False
        self.last_heartbeat_ms = now_ms
        return events

    def poll(self, now_ms: int) -> List[str]:
        """周期评估。返回应发布的事件。"""
        if self.last_heartbeat_ms is None or self.lost:
            return []
        if (now_ms - self.last_heartbeat_ms) > self.timeout_ms:
            self.lost = True
            return ["stm32_heartbeat_lost"]
        return []
