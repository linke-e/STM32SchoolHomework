# -*- coding: utf-8 -*-
"""UART payload 校验器（六类消息，测试判据 / test oracle）。

依据：UART_PROTOCOL.md v1.1 §3–§5、DATA_SCHEMA.md v1.1 §1–§5
  - UTF-8、无 BOM、不含 NUL；键名区分大小写精确匹配；未知键忽略
  - 数值不得输出 NaN/Infinity 字面量
  - ID 格式（device_id/sensor_id/command_id）：^[a-z0-9_][a-z0-9_-]{0,31}$
  - sensor.status 枚举 ok|error|unavailable；error_code=0 当且仅当 ok
  - 指标注册表与有效范围：DHT22 temperature_c [-40,80] / humidity_rh [0,100]；
    BH1750 illuminance_lux [0,54612.5]；越界为"数据无效"（驱动侧标 error 2002；
    Qt 侧不入库）——UART/ESP 透传层仅告警不拒绝（解释性约定，见向量 notes）

显式解释性约定（已列入报告未解决问题清单，待 Agent 00 确认）：
  - RESPONSE.message 未在 v1.1 标注必填/可选 → 本判据按"可选"处理；
  - 序列化精度"最多 1 位小数"按发送端约束处理，接收端不拒绝、仅告警。
"""

import json
import math
import re
from typing import Any, List, Optional

ID_RE = re.compile(r"^[a-z0-9_][a-z0-9_-]{0,31}$")

SENSOR_STATUS_ENUM = ("ok", "error", "unavailable")

# DATA_SCHEMA §2 指标注册表（冻结）
METRIC_REGISTRY = {
    "temperature_c": {"sensor_types": {"DHT22"}, "min": -40.0, "max": 80.0,
                      "unit": "°C"},
    "humidity_rh": {"sensor_types": {"DHT22"}, "min": 0.0, "max": 100.0,
                    "unit": "%RH"},
    "illuminance_lux": {"sensor_types": {"BH1750"}, "min": 0.0,
                        "max": 54612.5, "unit": "lx"},
}

# DATA_SCHEMA §5 错误码注册表（冻结，V1.0 初始 17 码）
ERROR_CODE_REGISTRY = {
    0: "ok", 1001: "unknown_command", 1002: "invalid_parameters",
    1003: "parameter_out_of_range", 1004: "device_id_mismatch",
    1005: "command_execution_failed", 1006: "command_timeout",
    2001: "sensor_read_failed", 2002: "value_out_of_range",
    2003: "sensor_unavailable", 3001: "crc_error",
    3002: "frame_length_error", 3003: "buffer_overflow",
    4001: "wifi_disconnected", 4002: "mqtt_disconnected",
    5001: "db_open_failed", 5002: "db_write_failed",
}

RESULT_ENUM_UART = ("success", "rejected", "error")
RESULT_ENUM_MQTT = ("success", "rejected", "error", "timeout")

# HEARTBEAT stats 冻结五计数器（UART §4.3）
STATS_KEYS = ("crc_errors", "length_errors", "unknown_type",
              "dropped_frames", "buffer_overflow")

PAYLOAD_TYPE_NAMES = {
    0x01: "telemetry", 0x02: "device_info", 0x03: "heartbeat",
    0x10: "command", 0x11: "response", 0x12: "sensor_status",
}


class ValidationOutcome(dict):
    """{"valid": bool, "errors": [...], "warnings": [...]}。"""

    @property
    def valid(self) -> bool:
        return bool(self["valid"])


def _fail(errors: List[str], msg: str) -> None:
    errors.append(msg)


def _warn(warnings: List[str], msg: str) -> None:
    warnings.append(msg)


def _reject_constant(name: str) -> float:
    """json.loads(parse_constant=...) 回调：NaN/Infinity 字面量直接拒绝。"""
    raise ValueError(f"non-finite numeric literal: {name}")


def parse_json_strict(text: str) -> Any:
    """解析 JSON：拒绝 NaN/Infinity 字面量（§5）。"""
    return json.loads(text, parse_constant=_reject_constant)


def _is_int(v: Any) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def _check_common(obj: Any, errors: List[str]) -> None:
    if not isinstance(obj, dict):
        _fail(errors, "payload 必须是 JSON object")
        return
    # NUL/BOM 在字节层检查（validate_frame_payload）；字符串层此处不重复


def _check_id(value: Any, name: str, errors: List[str],
              required: bool = True) -> None:
    if value is None:
        if required:
            _fail(errors, f"缺少必填字段 {name}")
        return
    if not isinstance(value, str):
        _fail(errors, f"{name} 必须为 string")
        return
    if not ID_RE.match(value):
        _fail(errors, f"{name}='{value}' 不符合 ID 格式 "
                      f"^[a-z0-9_][a-z0-9_-]{{0,31}}$")


def _check_metric_values(values: Any, sensor_type: str, status: str,
                         errors: List[str], warnings: List[str]) -> None:
    if not isinstance(values, dict):
        _fail(errors, "values 必须为 object")
        return
    for key, num in values.items():
        if key not in METRIC_REGISTRY:
            _warn(warnings, f"未注册指标键 '{key}'（DATA_SCHEMA §2 注册表外，"
                            f"经 ADR 前不得作为有效指标入库）")
            continue
        reg = METRIC_REGISTRY[key]
        if isinstance(num, bool) or not isinstance(num, (int, float)):
            _fail(errors, f"指标 '{key}' 必须为 JSON number")
            continue
        if isinstance(num, float) and not math.isfinite(num):
            _fail(errors, f"指标 '{key}' 为非有限数值")
            continue
        # 序列化精度：最多 1 位小数（发送端约束；接收端仅告警）
        if isinstance(num, float) and round(num, 1) != num:
            _warn(warnings, f"指标 '{key}'={num} 精度超过 1 位小数"
                            f"（发送端约束，接收端不拒绝）")
        if sensor_type not in reg["sensor_types"]:
            _warn(warnings, f"指标 '{key}' 与 sensor_type '{sensor_type}' "
                            f"不匹配（注册表：{sorted(reg['sensor_types'])}）")
        if not (reg["min"] <= num <= reg["max"]):
            # 范围外=数据无效：驱动侧应标 error/2002，Qt 不入库；
            # UART/ESP 透传层不拒绝 → 告警（解释性约定）
            _warn(warnings, f"指标 '{key}'={num} 超出有效范围 "
                            f"[{reg['min']}, {reg['max']}]（status={status} "
                            f"时应由驱动侧标 error/2002，Qt 不入库）")


def _check_sensor_entry(entry: Any, errors: List[str], warnings: List[str],
                        *, require_error_code: bool,
                        require_values: bool) -> None:
    if not isinstance(entry, dict):
        _fail(errors, "sensors[] 元素必须为 object")
        return
    _check_id(entry.get("sensor_id"), "sensor_id", errors)
    stype = entry.get("sensor_type")
    if not isinstance(stype, str) or not stype:
        _fail(errors, "sensor_type 必须为非空 string")
    elif stype not in ("DHT22", "BH1750"):
        _warn(warnings, f"未知 sensor_type '{stype}'（接收方可透传，"
                        f"UI 按'未知类型'展示）")
    status = entry.get("status")
    if status not in SENSOR_STATUS_ENUM:
        _fail(errors, f"status='{status}' 不在冻结枚举 "
                      f"ok|error|unavailable（区分大小写）")
        status = None
    if require_error_code:
        ecode = entry.get("error_code")
        if not _is_int(ecode):
            _fail(errors, "error_code 必填且必须为 integer")
        else:
            if status == "ok" and ecode != 0:
                _fail(errors, f"status=ok 时 error_code 必须为 0，得到 {ecode}")
            if status in ("error", "unavailable") and ecode == 0:
                _fail(errors, f"status={status} 时 error_code 不得为 0")
            if ecode not in ERROR_CODE_REGISTRY:
                _warn(warnings, f"error_code={ecode} 为未注册码"
                                f"（DATA_SCHEMA §5，新增须经 ADR）")
            if status == "unavailable" and ecode != 2003:
                _warn(warnings, "unavailable 状态按 DATA_SCHEMA §3 应携带 "
                                "error_code=2003")
    else:
        ecode = entry.get("error_code")
        if status is not None and status != "ok":
            if not _is_int(ecode):
                _fail(errors, "status != ok 时必须提供 error_code（integer）")
        elif _is_int(ecode) and ecode != 0 and status == "ok":
            _fail(errors, "status=ok 时 error_code 必须为 0")
    if require_values:
        values = entry.get("values")
        if values is None:
            _fail(errors, "values 必填（允许空对象 {}）")
        else:
            _check_metric_values(values, stype if isinstance(stype, str)
                                 else "?", status if isinstance(status, str)
                                 else "?", errors, warnings)
    emsg = entry.get("error_message")
    if emsg is not None and not isinstance(emsg, str):
        _fail(errors, "error_message 必须为 string")


# ---- 六类 payload 校验 ----

def validate_telemetry(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("device_id"), "device_id", errors)
        if not _is_int(obj.get("sequence")) or obj.get("sequence") < 0:
            _fail(errors, "sequence 必填且必须为非负 integer（业务采样计数）")
        up = obj.get("uptime_ms")
        if not _is_int(up) or up < 0:
            _fail(errors, "uptime_ms 必填且必须为非负 integer")
        sensors = obj.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组（可为空数组）")
        else:
            for entry in sensors:
                _check_sensor_entry(entry, errors, warnings,
                                    require_error_code=False,
                                    require_values=True)
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


def validate_telemetry_data_mqtt(obj: Any) -> ValidationOutcome:
    """MQTT telemetry 的 data 结构（MQTT_PROTOCOL §4）。

    与 UART TELEMETRY payload（§4.1）差异：device_id 由 envelope 携带
    （data 内不重复）；uptime_ms 更名为 mcu_uptime_ms。sensors[] 元素
    结构与 UART 一致（复用同一元素校验）。
    """
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        if not _is_int(obj.get("sequence")) or obj.get("sequence") < 0:
            _fail(errors, "sequence 必填且必须为非负 integer（业务采样计数）")
        up = obj.get("mcu_uptime_ms")
        if not _is_int(up) or up < 0:
            _fail(errors, "mcu_uptime_ms 必填且必须为非负 integer")
        sensors = obj.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组（可为空数组）")
        else:
            for entry in sensors:
                _check_sensor_entry(entry, errors, warnings,
                                    require_error_code=False,
                                    require_values=True)
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


def validate_device_info(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("device_id"), "device_id", errors)
        for key in ("device_model", "firmware_version", "protocol_version"):
            v = obj.get(key)
            if not isinstance(v, str) or not v:
                _fail(errors, f"{key} 必填且必须为非空 string")
        caps = obj.get("capabilities")
        if not isinstance(caps, dict):
            _fail(errors, "capabilities 必填且必须为 object")
        else:
            for key in ("sampling_interval_min_ms",
                        "sampling_interval_max_ms",
                        "sampling_interval_default_ms"):
                if not _is_int(caps.get(key)) or caps.get(key) < 0:
                    _fail(errors, f"capabilities.{key} 必填且必须为非负 "
                                  f"integer")
            if (_is_int(caps.get("sampling_interval_min_ms"))
                    and _is_int(caps.get("sampling_interval_max_ms"))
                    and caps["sampling_interval_min_ms"]
                    > caps["sampling_interval_max_ms"]):
                _fail(errors, "capabilities.min_ms > max_ms")
        sensors = obj.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组")
        else:
            for entry in sensors:
                if not isinstance(entry, dict):
                    _fail(errors, "sensors[] 元素必须为 object")
                    continue
                _check_id(entry.get("sensor_id"), "sensor_id", errors)
                st = entry.get("sensor_type")
                if not isinstance(st, str) or not st:
                    _fail(errors, "sensor_type 必须为非空 string")
                elif st not in ("DHT22", "BH1750"):
                    _warn(warnings, f"未知 sensor_type '{st}'")
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


def validate_heartbeat(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("device_id"), "device_id", errors)
        up = obj.get("uptime_ms")
        if not _is_int(up) or up < 0:
            _fail(errors, "uptime_ms 必填且必须为非负 integer")
        stats = obj.get("stats")
        if stats is not None:
            if not isinstance(stats, dict):
                _fail(errors, "stats 必须为 object（可选字段）")
            else:
                for key in STATS_KEYS:
                    v = stats.get(key)
                    if not _is_int(v) or v < 0 or v > 0xFFFFFFFF:
                        _fail(errors, f"stats.{key} 必须为 uint32（0..2^32-1）"
                                      f"（五计数器冻结枚举）")
                extra = set(stats) - set(STATS_KEYS)
                if extra:
                    # 冻结枚举外键：按未知可选字段忽略并告警
                    _warn(warnings, f"stats 含冻结枚举外键 {sorted(extra)}"
                                    f"（接收方忽略）")
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


def validate_command(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("command_id"), "command_id", errors)
        cmd = obj.get("command")
        if not isinstance(cmd, str) or not cmd:
            _fail(errors, "command 必填且必须为非空 string")
        params = obj.get("parameters")
        if not isinstance(params, dict):
            _fail(errors, "parameters 必填（无参命令为 {}）")
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


def validate_response(obj: Any, *, mqtt_layer: bool = False) \
        -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("command_id"), "command_id", errors)
        result = obj.get("result")
        allowed = RESULT_ENUM_MQTT if mqtt_layer else RESULT_ENUM_UART
        if result not in allowed:
            _fail(errors, f"result='{result}' 不在冻结枚举 "
                          f"{'|'.join(allowed)}"
                          + ("（accepted 已废弃，UART 层不允许 timeout）"
                             if result == "accepted" else ""))
        ecode = obj.get("error_code")
        if not _is_int(ecode):
            _fail(errors, "error_code 必填且必须为 integer")
        else:
            if result == "success" and ecode != 0:
                _fail(errors, "error_code=0 当且仅当 result=success")
            if result in ("rejected", "error", "timeout") and ecode == 0:
                _fail(errors, f"result={result} 时 error_code 不得为 0")
            if ecode not in ERROR_CODE_REGISTRY:
                _warn(warnings, f"error_code={ecode} 为未注册码")
            if result == "rejected" and _is_int(ecode) \
                    and not (1000 <= ecode <= 1999):
                _warn(warnings, "rejected 的 error_code 按语义应属 1xxx"
                                "（校验拒绝）")
        msg = obj.get("message")
        if msg is not None and not isinstance(msg, str):
            _fail(errors, "message 必须为 string")
        applied = obj.get("applied")
        if applied is not None and not isinstance(applied, dict):
            _fail(errors, "applied 必须为 object（可选字段）")
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


def validate_sensor_status(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("device_id"), "device_id", errors)
        up = obj.get("uptime_ms")
        if not _is_int(up) or up < 0:
            _fail(errors, "uptime_ms 必填且必须为非负 integer")
        sensors = obj.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组")
        else:
            for entry in sensors:
                _check_sensor_entry(entry, errors, warnings,
                                    require_error_code=True,
                                    require_values=False)
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


_VALIDATORS = {
    0x01: validate_telemetry,
    0x02: validate_device_info,
    0x03: validate_heartbeat,
    0x10: validate_command,
    0x11: validate_response,
    0x12: validate_sensor_status,
}


def validate_frame_payload(message_type: int, payload: bytes) \
        -> ValidationOutcome:
    """帧层 payload 校验：字节约束（UTF-8/BOM/NUL/长度）+ JSON + schema。"""
    errors: List[str] = []
    warnings: List[str] = []
    if len(payload) > 512:
        _fail(errors, f"payload 长度 {len(payload)} > 512")
        return ValidationOutcome(valid=False, errors=errors,
                                 warnings=warnings)
    if payload.startswith(b"\xEF\xBB\xBF"):
        _fail(errors, "payload 含 UTF-8 BOM（禁止）")
    if b"\x00" in payload:
        _fail(errors, "payload 含 NUL 字节（禁止）")
    try:
        text = payload.decode("utf-8")
    except UnicodeDecodeError as exc:
        _fail(errors, f"payload 不是合法 UTF-8: {exc}")
        return ValidationOutcome(valid=False, errors=errors,
                                 warnings=warnings)
    try:
        obj = parse_json_strict(text)
    except ValueError as exc:
        _fail(errors, f"payload 不是合法 JSON: {exc}")
        return ValidationOutcome(valid=False, errors=errors,
                                 warnings=warnings)
    validator = _VALIDATORS.get(message_type)
    if validator is None:
        # 未知类型在帧层已拦截；防御性兜底
        _fail(errors, f"未知 message_type=0x{message_type:02X}")
        return ValidationOutcome(valid=False, errors=errors,
                                 warnings=warnings)
    outcome = validator(obj)
    return outcome


def validate_payload_obj(type_name: str, obj: Any, *,
                         mqtt_layer: bool = False) -> ValidationOutcome:
    """对象层校验入口（供 MQTT data 校验复用；response 的 timeout 仅 MQTT 层合法）。"""
    by_name = {
        "telemetry": validate_telemetry,
        "telemetry_data_mqtt": validate_telemetry_data_mqtt,
        "device_info": validate_device_info,
        "heartbeat": validate_heartbeat,
        "command": validate_command,
        "response": (lambda o: validate_response(o, mqtt_layer=True))
                    if mqtt_layer else validate_response,
        "sensor_status": validate_sensor_status,
    }
    fn = by_name.get(type_name)
    if fn is None:
        return ValidationOutcome(valid=False,
                                 errors=[f"未知 payload 类型 '{type_name}'"],
                                 warnings=[])
    return fn(obj)
