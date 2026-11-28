# -*- coding: utf-8 -*-
"""UART payload 校验器（六类消息，测试判据 / test oracle）。

依据：UART_PROTOCOL.md v1.2 §4–§5、DATA_SCHEMA.md v1.2 §1–§5
  - UTF-8、无 BOM、不含 NUL；顶层必须为 object；键名区分大小写精确匹配；未知键忽略
  - 发送方字符串仅可打印 ASCII（约束列明示的字段）；整数字段必须为 JSON
    整数字面量（1.0/1e3/true/"1" 均为类型错误；metric 数值不受此限）
  - 位宽（DATA_SCHEMA §4）：sequence/uptime/mcu_uptime/gateway_uptime/stats.*
    为 uint32；timestamp_utc_ms 为 ≥0 int 或 null
  - ID 格式（DATA_SCHEMA §1）：^[a-z0-9_][a-z0-9_-]{0,31}$，精确整串匹配
  - sensor.status 枚举 ok|error|unavailable；error_code=0 当且仅当 ok；
    unavailable ⇔ 2003；status≠ok 必须携带非 0 注册码
  - result↔错误码类别对应（DATA_SCHEMA §5 冻结）：success↔0；
    rejected↔1001-1004；error↔1005；timeout↔1006（仅 MQTT 层）
  - RESPONSE.message 必填 1..128 可打印 ASCII（UART 层；Q3 裁决 J3）
  - applied：仅 set_sampling_interval 的 success 响应出现（含 uint32 interval_ms）；
    其余情况不得出现
  - 数组上限：sensors 元素数 telemetry/sensor_status 0..8、device_info 1..8
  - 指标有效范围强制点：驱动侧（标 error/2002）与 Qt 入库侧（逐 metric 拒收 +
    sensor_error 事件，DB §4.2）；UART/ESP 传输层不拒绝、只告警（J2 裁决）
"""

import json
import math
import re
from typing import Any, List, Optional

# DATA_SCHEMA §1：ID 精确整串匹配——使用 fullmatch（行尾锚点 $ 会放行尾随换行，
# 属 REVIEW_T05-001 OD-1 判据缺陷，v1.2 明确禁止）
ID_RE = re.compile(r"[a-z0-9_][a-z0-9_-]{0,31}")

# DATA_SCHEMA §1：message_id 格式（精确整串匹配）
MESSAGE_ID_RE = re.compile(r"[A-Za-z0-9_-]{1,64}")

# DATA_SCHEMA §6：schema_version 格式（'01.0' 由主版本字符串比较拒绝）
SCHEMA_VERSION_RE = re.compile(r"[0-9]+\.[0-9]+")

SENSOR_STATUS_ENUM = ("ok", "error", "unavailable")

UINT32_MAX = 4294967295
RSSI_MIN, RSSI_MAX = -128, 0

# 可打印 ASCII（发送方字符串约束；约束列明示的字段强制）
PRINTABLE_ASCII_MIN, PRINTABLE_ASCII_MAX = 0x20, 0x7E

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

# DATA_SCHEMA §5：result ↔ 错误码类别对应（冻结；不满足即校验失败）
RESULT_CATEGORY = {
    "success": {0},
    "rejected": {1001, 1002, 1003, 1004},
    "error": {1005},
    "timeout": {1006},
}
RESULT_ENUM_UART = ("success", "rejected", "error")
RESULT_ENUM_MQTT = ("success", "rejected", "error", "timeout")

# HEARTBEAT stats 冻结五计数器（UART §4.3，全有或全无）
STATS_KEYS = ("crc_errors", "length_errors", "unknown_type",
              "dropped_frames", "buffer_overflow")

# capabilities V1.0 固定值（UART §4.2，变更须 ADR）
CAPABILITIES_FIXED = {
    "sampling_interval_min_ms": 2000,
    "sampling_interval_max_ms": 3600000,
    "sampling_interval_default_ms": 5000,
}

# 数组上限（UART §4.1/§4.2/§4.6）
SENSORS_MAX = 8
SENSORS_MIN_DEVICE_INFO = 1

PAYLOAD_TYPE_NAMES = {
    0x01: "telemetry", 0x02: "device_info", 0x03: "heartbeat",
    0x10: "command", 0x11: "response", 0x12: "sensor_status",
}


class ValidationOutcome(dict):
    """{"valid": bool, "errors": [...], "warnings": [...]}。"""

    @property
    def valid(self) -> bool:
        return bool(self["valid"])


def _outcome(errors: List[str], warnings: List[str]) -> ValidationOutcome:
    return ValidationOutcome(valid=not errors, errors=errors,
                             warnings=warnings)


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
    """JSON 整数字面量：int 且非 bool（1.0/1e3 为 float、true 为 bool → 均否）。"""
    return isinstance(v, int) and not isinstance(v, bool)


def _check_uint32(v: Any, name: str, errors: List[str], *,
                  required: bool = True) -> None:
    if v is None and not required:
        return
    if not _is_int(v):
        _fail(errors, f"{name} 必须为 JSON 整数字面量"
                      f"（int 字段不接受 {type(v).__name__}）")
        return
    if not (0 <= v <= UINT32_MAX):
        _fail(errors, f"{name}={v} 超出 uint32 范围 [0, {UINT32_MAX}]")


def _is_printable_ascii(s: str) -> bool:
    return all(PRINTABLE_ASCII_MIN <= ord(c) <= PRINTABLE_ASCII_MAX
               for c in s)


def _check_ascii_len(v: Any, name: str, errors: List[str], *,
                     lo: int, hi: int, required: bool = True) -> None:
    if v is None and not required:
        return
    if not isinstance(v, str):
        _fail(errors, f"{name} 必须为 string")
        return
    if not (lo <= len(v) <= hi):
        _fail(errors, f"{name} 长度 {len(v)} 超出 [{lo}, {hi}]")
        return
    if not _is_printable_ascii(v):
        _fail(errors, f"{name} 含非可打印 ASCII 字符（发送方约束，"
                      f"UART v1.2 §5）")


def _check_common(obj: Any, errors: List[str]) -> None:
    if not isinstance(obj, dict):
        _fail(errors, "payload 必须是 JSON object")
        return


def _check_id(value: Any, name: str, errors: List[str],
              required: bool = True) -> None:
    if value is None:
        if required:
            _fail(errors, f"缺少必填字段 {name}")
        return
    if not isinstance(value, str):
        _fail(errors, f"{name} 必须为 string")
        return
    if ID_RE.fullmatch(value) is None:
        _fail(errors, f"{name}='{value}' 不符合 ID 格式（精确整串匹配）"
                      f"^[a-z0-9_][a-z0-9_-]{{0,31}}$")


def _check_metric_values(values: Any, sensor_type: str, status: str,
                         errors: List[str], warnings: List[str]) -> None:
    if not isinstance(values, dict):
        _fail(errors, "values 必须为 object")
        return
    for key, num in values.items():
        if key not in METRIC_REGISTRY:
            _warn(warnings, f"未注册指标键 '{key}'（DATA_SCHEMA §2 注册表外，"
                            f"接收方忽略、不入库）")
            continue
        reg = METRIC_REGISTRY[key]
        if isinstance(num, bool) or not isinstance(num, (int, float)):
            _fail(errors, f"指标 '{key}' 必须为 JSON number")
            continue
        if isinstance(num, float) and not math.isfinite(num):
            _fail(errors, f"指标 '{key}' 为非有限数值")
            continue
        # 整数字面量规则不适用于 metric 数值（25 与 25.0 等价，DATA_SCHEMA §4）
        if isinstance(num, float) and round(num, 1) != num:
            _warn(warnings, f"指标 '{key}'={num} 精度超过 1 位小数"
                            f"（发送端约束，接收端不拒绝）")
        if sensor_type in ("DHT22", "BH1750") \
                and sensor_type not in reg["sensor_types"]:
            _warn(warnings, f"指标 '{key}' 与 sensor_type '{sensor_type}' "
                            f"不匹配（注册表：{sorted(reg['sensor_types'])}）")
        if not (reg["min"] <= num <= reg["max"]):
            # J2 裁决：传输层不拒绝只告警；强制点=驱动侧(2002)与入库侧(逐 metric 拒收)
            _warn(warnings, f"指标 '{key}'={num} 超出有效范围 "
                            f"[{reg['min']}, {reg['max']}]（status={status} "
                            f"时驱动侧应标 error/2002；Qt 逐 metric 拒收）")


def _check_sensor_entry(entry: Any, errors: List[str], warnings: List[str],
                        *, require_error_code: bool,
                        require_values: bool) -> None:
    """sensor 元素校验（telemetry 与 sensor_status 共用，v1.2 对齐语义）。

    error_code 规则（DATA_SCHEMA §3/§5 冻结，OD-2 修复：两路径一致）：
      - status=ok：可省略；出现必须为 0
      - status=error：必须携带非 0 注册码
      - status=unavailable：必须携带且必须为 2003
    未注册码：告警不拒绝（DATA_SCHEMA §5）。
    """
    if not isinstance(entry, dict):
        _fail(errors, "sensors[] 元素必须为 object")
        return
    _check_id(entry.get("sensor_id"), "sensor_id", errors)
    stype = entry.get("sensor_type")
    _check_ascii_len(stype, "sensor_type", errors, lo=1, hi=16)
    if isinstance(stype, str) and stype not in ("DHT22", "BH1750"):
        _warn(warnings, f"未知 sensor_type '{stype}'（接收方透传，"
                        f"UI 按'未知类型'展示）")
    status = entry.get("status")
    if status not in SENSOR_STATUS_ENUM:
        _fail(errors, f"status='{status}' 不在冻结枚举 "
                      f"ok|error|unavailable（区分大小写）")
        status = None
    ecode = entry.get("error_code")
    if require_error_code and ecode is None and "error_code" not in entry:
        # §4.6：SENSOR_STATUS（及其 data 映射）元素 error_code 必填——
        # 即使 status=ok（=0）；telemetry 路径 ok 时可省略
        _fail(errors, "error_code 必填（sensor_status 元素必填项，"
                      "status=ok 时为 0；UART §4.6）")
    if status == "ok":
        if ecode is not None:
            if not _is_int(ecode):
                _fail(errors, "error_code 必须为 JSON 整数字面量")
            elif ecode != 0:
                _fail(errors, f"status=ok 时 error_code 必须为 0 或省略，"
                              f"得到 {ecode}（=0 当且仅当 ok）")
    elif status in ("error", "unavailable"):
        # status≠ok：error_code 必填（telemetry 与 sensor_status 一致）
        if not _is_int(ecode):
            _fail(errors, "status≠ok 时必须携带 error_code"
                          "（JSON 整数字面量）")
        else:
            if ecode == 0:
                _fail(errors, f"status={status} 时 error_code 不得为 0"
                              f"（=0 当且仅当 status=ok）")
            elif status == "unavailable" and ecode != 2003:
                _fail(errors, f"status=unavailable 时 error_code 必须为"
                              f" 2003，得到 {ecode}（unavailable ⇔ 2003）")
            elif ecode not in ERROR_CODE_REGISTRY:
                _warn(warnings, f"error_code={ecode} 为未注册码"
                                f"（DATA_SCHEMA §5，新增须经 ADR）")
    if require_values:
        values = entry.get("values")
        if values is None:
            _fail(errors, "values 必填（允许空对象 {}）")
        else:
            _check_metric_values(values, stype if isinstance(stype, str)
                                 else "?", status if isinstance(status, str)
                                 else "?", errors, warnings)
    else:
        if "values" in entry:
            _warn(warnings, "sensor_status 消息不携带 values（UART §4.6）")
    emsg = entry.get("error_message")
    if emsg is not None:
        _check_ascii_len(emsg, "error_message", errors, lo=1, hi=64,
                         required=False)


# ---- 六类 payload 校验 ----

def validate_telemetry(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("device_id"), "device_id", errors)
        _check_uint32(obj.get("sequence"), "sequence", errors)
        _check_uint32(obj.get("uptime_ms"), "uptime_ms", errors)
        sensors = obj.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组（可为空数组）")
        else:
            if len(sensors) > SENSORS_MAX:
                _fail(errors, f"sensors 元素数 {len(sensors)} 超出上限 "
                              f"{SENSORS_MAX}（UART §4.1）")
            for entry in sensors:
                _check_sensor_entry(entry, errors, warnings,
                                    require_error_code=False,
                                    require_values=True)
    return _outcome(errors, warnings)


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
        _check_uint32(obj.get("sequence"), "sequence", errors)
        _check_uint32(obj.get("mcu_uptime_ms"), "mcu_uptime_ms", errors)
        sensors = obj.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组（可为空数组）")
        else:
            if len(sensors) > SENSORS_MAX:
                _fail(errors, f"sensors 元素数 {len(sensors)} 超出上限 "
                              f"{SENSORS_MAX}")
            for entry in sensors:
                _check_sensor_entry(entry, errors, warnings,
                                    require_error_code=False,
                                    require_values=True)
    return _outcome(errors, warnings)


def validate_device_info(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("device_id"), "device_id", errors)
        _check_ascii_len(obj.get("device_model"), "device_model", errors,
                         lo=1, hi=32)
        _check_ascii_len(obj.get("firmware_version"), "firmware_version",
                         errors, lo=1, hi=32)
        pv = obj.get("protocol_version")
        if pv != "1.0":
            _fail(errors, f"protocol_version 必须为 \"1.0\"（V1.0 固定，"
                          f"线协议标识不随文档修订号变化），得到 {pv!r}")
        caps = obj.get("capabilities")
        if not isinstance(caps, dict):
            _fail(errors, "capabilities 必填且必须为 object")
        else:
            for key, fixed in CAPABILITIES_FIXED.items():
                v = caps.get(key)
                _check_uint32(v, f"capabilities.{key}", errors)
                if _is_int(v) and v != fixed:
                    _fail(errors, f"capabilities.{key}={v} ≠ V1.0 固定值 "
                                  f"{fixed}（变更须 ADR）")
            if (_is_int(caps.get("sampling_interval_min_ms"))
                    and _is_int(caps.get("sampling_interval_max_ms"))
                    and caps["sampling_interval_min_ms"]
                    > caps["sampling_interval_max_ms"]):
                _fail(errors, "capabilities.min_ms > max_ms")
        sensors = obj.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组")
        else:
            if len(sensors) < SENSORS_MIN_DEVICE_INFO:
                _fail(errors, f"device_info.sensors 至少 "
                              f"{SENSORS_MIN_DEVICE_INFO} 个元素（UART §4.2）")
            if len(sensors) > SENSORS_MAX:
                _fail(errors, f"sensors 元素数 {len(sensors)} 超出上限 "
                              f"{SENSORS_MAX}")
            for entry in sensors:
                if not isinstance(entry, dict):
                    _fail(errors, "sensors[] 元素必须为 object")
                    continue
                _check_id(entry.get("sensor_id"), "sensor_id", errors)
                st = entry.get("sensor_type")
                _check_ascii_len(st, "sensor_type", errors, lo=1, hi=16)
                if isinstance(st, str) and st not in ("DHT22", "BH1750"):
                    _warn(warnings, f"未知 sensor_type '{st}'")
    return _outcome(errors, warnings)


def validate_heartbeat(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("device_id"), "device_id", errors)
        _check_uint32(obj.get("uptime_ms"), "uptime_ms", errors)
        stats = obj.get("stats")
        if stats is not None:
            if not isinstance(stats, dict):
                _fail(errors, "stats 必须为 object（可选字段）")
            else:
                # 全有或全无（J7 裁决）：一旦出现，五个键必须齐全
                missing = [k for k in STATS_KEYS if k not in stats]
                if missing:
                    _fail(errors, f"stats 全有或全无：缺少 {missing}"
                                  f"（五计数器冻结枚举）")
                for key in STATS_KEYS:
                    if key in stats:
                        _check_uint32(stats[key], f"stats.{key}", errors)
                extra = set(stats) - set(STATS_KEYS)
                if extra:
                    _warn(warnings, f"stats 含冻结枚举外键 {sorted(extra)}"
                                    f"（接收方忽略）")
    return _outcome(errors, warnings)


def validate_command(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        # command_id 缺失/非法 → 无法关联响应：丢弃并计 dropped_frames，
        # 不发送 RESPONSE（UART §4.5；Q6 裁决 J6）——帧层归因 payload_bad
        _check_id(obj.get("command_id"), "command_id", errors)
        cmd = obj.get("command")
        if not isinstance(cmd, str) or not cmd:
            _fail(errors, "command 必填且必须为非空 string")
        params = obj.get("parameters")
        if not isinstance(params, dict):
            _fail(errors, "parameters 必填（无参命令为 {}）")
    return _outcome(errors, warnings)


def _check_applied(applied: Any, result: Optional[str],
                   errors: List[str], warnings: List[str]) -> None:
    """applied 规则（UART §4.5 / MQTT §7.2 冻结）：仅 set_sampling_interval
    的 success 响应出现且必含 uint32 interval_ms（2000..3600000）；其余不得出现。"""
    if applied is None:
        return
    if not isinstance(applied, dict):
        _fail(errors, "applied 必须为 object")
        return
    if result is not None and result != "success":
        _fail(errors, f"result={result} 时不得携带 applied"
                      f"（仅 set_sampling_interval success 响应允许）")
        return
    interval = applied.get("interval_ms")
    if not _is_int(interval):
        _fail(errors, "applied.interval_ms 必须为 JSON 整数字面量")
    elif not (2000 <= interval <= 3600000):
        _fail(errors, f"applied.interval_ms={interval} 越界 "
                      f"[2000, 3600000]（实际生效值必在白名单范围内）")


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
            _fail(errors, "error_code 必填且必须为 JSON 整数字面量")
        else:
            if result == "success" and ecode != 0:
                _fail(errors, "error_code=0 当且仅当 result=success")
            if result in ("rejected", "error", "timeout") and ecode == 0:
                _fail(errors, f"result={result} 时 error_code 不得为 0")
            # 类别对应（DATA_SCHEMA §5 冻结；不满足即校验失败）
            if result in RESULT_CATEGORY:
                if ecode not in RESULT_CATEGORY[result]:
                    _fail(errors, f"result='{result}' 与错误码类别不对应："
                                  f"{result} ↔ {sorted(RESULT_CATEGORY[result])}，"
                                  f"得到 {ecode}（DATA_SCHEMA §5）")
            if ecode not in ERROR_CODE_REGISTRY:
                _warn(warnings, f"error_code={ecode} 为未注册码")
        # message 必填（J3 裁决）：UART 1..128 可打印 ASCII；MQTT 1..256 字符
        msg = obj.get("message")
        if mqtt_layer:
            if not isinstance(msg, str) or not (1 <= len(msg) <= 256):
                _fail(errors, "message 必填且长度必须为 1..256 字符"
                              f"（got {msg!r}）")
        else:
            _check_ascii_len(msg, "message", errors, lo=1, hi=128)
        _check_applied(obj.get("applied"), result
                       if isinstance(result, str) else None, errors, warnings)
    return _outcome(errors, warnings)


def validate_sensor_status(obj: Any) -> ValidationOutcome:
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(obj, errors)
    if isinstance(obj, dict):
        _check_id(obj.get("device_id"), "device_id", errors)
        _check_uint32(obj.get("uptime_ms"), "uptime_ms", errors)
        sensors = obj.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组")
        else:
            if len(sensors) > SENSORS_MAX:
                _fail(errors, f"sensors 元素数 {len(sensors)} 超出上限 "
                              f"{SENSORS_MAX}")
            for entry in sensors:
                _check_sensor_entry(entry, errors, warnings,
                                    require_error_code=True,
                                    require_values=False)
    return _outcome(errors, warnings)


# ---- 查询响应 data 结构（MQTT §7.3，OD-3 修复）----

def validate_query_data_device_info(data: Any) -> ValidationOutcome:
    """get_device_info 的 success response.data = UART DEVICE_INFO payload
    去 device_id 后平铺（MQTT §7.3）。"""
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(data, errors)
    if isinstance(data, dict):
        if "device_id" in data:
            _warn(warnings, "查询响应 data 不应包含 device_id"
                            "（= payload 去 device_id 后平铺）")
        _check_ascii_len(data.get("device_model"), "device_model", errors,
                         lo=1, hi=32)
        _check_ascii_len(data.get("firmware_version"), "firmware_version",
                         errors, lo=1, hi=32)
        if data.get("protocol_version") != "1.0":
            _fail(errors, "protocol_version 必须为 \"1.0\"")
        caps = data.get("capabilities")
        if not isinstance(caps, dict):
            _fail(errors, "capabilities 必填且必须为 object")
        else:
            for key, fixed in CAPABILITIES_FIXED.items():
                v = caps.get(key)
                _check_uint32(v, f"capabilities.{key}", errors)
                if _is_int(v) and v != fixed:
                    _fail(errors, f"capabilities.{key}={v} ≠ V1.0 固定值 {fixed}")
            if (_is_int(caps.get("sampling_interval_min_ms"))
                    and _is_int(caps.get("sampling_interval_max_ms"))
                    and caps["sampling_interval_min_ms"]
                    > caps["sampling_interval_max_ms"]):
                _fail(errors, "capabilities.min_ms > max_ms")
        sensors = data.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组（1..8 元素）")
        else:
            if not (1 <= len(sensors) <= SENSORS_MAX):
                _fail(errors, f"sensors 元素数须为 1..{SENSORS_MAX}")
            for entry in sensors:
                if not isinstance(entry, dict):
                    _fail(errors, "sensors[] 元素必须为 object")
                    continue
                _check_id(entry.get("sensor_id"), "sensor_id", errors)
                _check_ascii_len(entry.get("sensor_type"), "sensor_type",
                                 errors, lo=1, hi=16)
    return _outcome(errors, warnings)


def validate_query_data_sensor_status(data: Any) -> ValidationOutcome:
    """get_sensor_status 的 success response.data = UART SENSOR_STATUS payload
    去 device_id、uptime_ms 更名 mcu_uptime_ms（MQTT §7.3）。"""
    errors: List[str] = []
    warnings: List[str] = []
    _check_common(data, errors)
    if isinstance(data, dict):
        if "device_id" in data:
            _warn(warnings, "查询响应 data 不应包含 device_id")
        if "uptime_ms" in data and "mcu_uptime_ms" not in data:
            _fail(errors, "查询响应 data 使用 mcu_uptime_ms（uptime_ms "
                          "已更名，MQTT §7.3）")
        _check_uint32(data.get("mcu_uptime_ms"), "mcu_uptime_ms", errors)
        sensors = data.get("sensors")
        if not isinstance(sensors, list):
            _fail(errors, "sensors 必填且必须为数组")
        else:
            if len(sensors) > SENSORS_MAX:
                _fail(errors, f"sensors 元素数 {len(sensors)} 超出上限 "
                              f"{SENSORS_MAX}")
            for entry in sensors:
                _check_sensor_entry(entry, errors, warnings,
                                    require_error_code=True,
                                    require_values=False)
    return _outcome(errors, warnings)


QUERY_DATA_VALIDATORS = {
    "get_device_info": validate_query_data_device_info,
    "get_sensor_status": validate_query_data_sensor_status,
}


def validate_query_data(command: Optional[str], data: Any) \
        -> ValidationOutcome:
    """按查询命令校验响应 data。command=None 时两结构逐一尝试，
    均不匹配即失败（接收方总是知道自己发出了哪条命令；None 仅为
    离线向量便利路径）。"""
    if command in QUERY_DATA_VALIDATORS:
        return QUERY_DATA_VALIDATORS[command](data)
    errors: List[str] = []
    warnings: List[str] = []
    attempts = []
    for name, fn in QUERY_DATA_VALIDATORS.items():
        outcome = fn(data)
        attempts.append((name, outcome))
        if outcome["valid"]:
            for w in outcome["warnings"]:
                _warn(warnings, f"[按 {name} 结构判定] {w}")
            return _outcome([], warnings)
    for name, outcome in attempts:
        errors.append(f"不匹配 {name} 结构: {'; '.join(outcome['errors'])}")
    errors.append("查询响应 data 不匹配任何 §7.3 结构（MQTT §7.3 校验义务）")
    return _outcome(errors, warnings)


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
        return _outcome(errors, warnings)
    if payload.startswith(b"\xEF\xBB\xBF"):
        _fail(errors, "payload 含 UTF-8 BOM（禁止）")
    if b"\x00" in payload:
        _fail(errors, "payload 含 NUL 字节（禁止）")
    try:
        text = payload.decode("utf-8")
    except UnicodeDecodeError as exc:
        _fail(errors, f"payload 不是合法 UTF-8: {exc}")
        return _outcome(errors, warnings)
    try:
        obj = parse_json_strict(text)
    except ValueError as exc:
        _fail(errors, f"payload 不是合法 JSON: {exc}")
        return _outcome(errors, warnings)
    validator = _VALIDATORS.get(message_type)
    if validator is None:
        # 未知类型在帧层已拦截；防御性兜底
        _fail(errors, f"未知 message_type=0x{message_type:02X}")
        return _outcome(errors, warnings)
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
        return _outcome([f"未知 payload 类型 '{type_name}'"], [])
    return fn(obj)
