# -*- coding: utf-8 -*-
"""命令白名单与 result×error_code 矩阵判据（测试判据 / test oracle）。

依据：MQTT_PROTOCOL.md v1.2 §7–§8/§11、UART_PROTOCOL.md v1.2 §4.4/§4.5/§7、
      DATA_SCHEMA.md v1.2 §5、INTERFACE_CONTRACTS.md v1.2（命令生命周期）

矩阵（冻结）：
  envelope 校验失败（§3.3 第 1–7 步）→ 丢弃，不响应（§7.4 步 0）
  command_id 缺失/非法 ID 格式 → 丢弃，不响应（§7.4 步 1）
  device_id ≠ 网关自身  → rejected, 1004；不转发 UART；响应发布在
                          网关自身 response Topic（§7.4 步 2，Q4 裁决 J4）
  未知命令              → rejected, 1001（§7.4 步 3）
  parameters 缺失/非 object/键集与 §8 不完全一致 → rejected, 1002（步 4）
  参数类型错误 / 越界    → rejected, 1002 / rejected, 1003（步 5）
  执行失败              → error,    1005
  STM32 无响应          → timeout,  1006（ESP 生成；仅 MQTT 层合法值）

判定顺序（§7.4 冻结，J4 裁决）：1004 最先（安全闸门）→ 1001 → 1002 → 1003；
多项违例并发时只报告首个命中项。

键集精确匹配（J5 裁决推广）：所有命令的 parameters 键集必须与 §8 定义
完全一致，多、少均为 1002。

ESP 约束（§11 冻结，J17/J20）：
  串行：同一时刻 1 条命令，处理期间到达者丢弃不响应；
  command_id 幂等：最近 16 条，命中且响应在缓存 → 重发同 message_id，
  不得再次转发 UART；
  时序预算：STM32 执行时限 1000 ms + ESP 单次 1200 ms/间隔 300 ms/3 次
  = 最坏 4200 ms < Qt 5000 ms。

UI 命令状态机（INTERFACE_CONTRACTS 冻结）：
  pending → success | rejected | error | timeout；
  Qt 默认超时 5000 ms；超时后迟到 response 仍入库但不改变 UI 已呈现终态。
"""

from collections import OrderedDict
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional, Tuple

from .payloads import ERROR_CODE_REGISTRY, ID_RE, UINT32_MAX

COMMAND_SET_SAMPLING_INTERVAL = "set_sampling_interval"
COMMAND_GET_DEVICE_INFO = "get_device_info"
COMMAND_GET_SENSOR_STATUS = "get_sensor_status"

INTERVAL_MIN_MS = 2000     # 冻结（含端点）
INTERVAL_MAX_MS = 3600000  # 冻结（含端点）
INTERVAL_DEFAULT_MS = 5000

# §8 白名单：parameters 键集必须完全一致（多、少均为 1002）
COMMAND_PARAM_KEYS: Dict[str, set] = {
    COMMAND_SET_SAMPLING_INTERVAL: {"interval_ms"},
    COMMAND_GET_DEVICE_INFO: set(),
    COMMAND_GET_SENSOR_STATUS: set(),
}
# 白名单（冻结；扩展必须经 ADR）
COMMAND_WHITELIST = frozenset(COMMAND_PARAM_KEYS)
# 查询类命令（response 携带 data 的仅此二者）
QUERY_COMMANDS = (COMMAND_GET_DEVICE_INFO, COMMAND_GET_SENSOR_STATUS)

EC_UNKNOWN_COMMAND = 1001
EC_INVALID_PARAMETERS = 1002
EC_PARAMETER_OUT_OF_RANGE = 1003
EC_DEVICE_ID_MISMATCH = 1004
EC_EXECUTION_FAILED = 1005
EC_COMMAND_TIMEOUT = 1006

# §11/UART §7 时序预算（冻结，J17）
STM32_EXEC_DEADLINE_MS = 1000
ESP_ATTEMPT_WAIT_MS = 1200
ESP_RETRY_GAP_MS = 300
ESP_MAX_ATTEMPTS = 3
QT_COMMAND_TIMEOUT_MS_DEFAULT = 5000


def worst_case_budget_ms() -> int:
    """ESP 最坏预算 = 尝试数×单次等待 + (尝试数−1)×重发间隔 = 4200 ms，
    必须小于 Qt 命令超时 5000 ms（UART §7 冻结关系）。"""
    return ESP_MAX_ATTEMPTS * ESP_ATTEMPT_WAIT_MS \
        + (ESP_MAX_ATTEMPTS - 1) * ESP_RETRY_GAP_MS


def response_topic_for(device_id: str) -> str:
    """response Topic（§2）。1004 响应发布在网关自身的 Topic（§7.4 步 2）。"""
    return f"iot/v1/devices/{device_id}/response"


@dataclass
class CommandDecision:
    """命令校验裁决。forward_to_uart=False 表示不得转发 UART。"""
    accepted: bool
    error_code: int = 0
    result: str = "success"
    message: str = ""
    forward_to_uart: bool = True
    respond: bool = True                       # §7.4 步 0/1：不响应
    response_device_id: Optional[str] = None   # response 发布的 Topic device_id

    def as_dict(self) -> dict:
        return {
            "accepted": self.accepted,
            "result": self.result,
            "error_code": self.error_code,
            "message": self.message,
            "forward_to_uart": self.forward_to_uart,
            "respond": self.respond,
            "response_device_id": self.response_device_id,
        }


def _is_int(v: Any) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def validate_command_content(command: Any, parameters: Any) \
        -> CommandDecision:
    """命令内容校验（白名单/键集/参数类型/范围），不含 device 闸门。

    供两层复用：
      - ESP/MQTT 层（esp_process_command）在步 0–2 通过后调用（步 3–5）；
      - STM32/UART 层直接调用（UART COMMAND payload §4.4 无 device_id，
        device 闸门在 ESP 转发前完成——§7.4 步 2"不转发 UART"）。
    """
    if not isinstance(command, str) or command not in COMMAND_WHITELIST:
        return CommandDecision(
            accepted=False, result="rejected",
            error_code=EC_UNKNOWN_COMMAND,
            message=f"未知命令 '{command}'（白名单外）",
            forward_to_uart=False)
    if not isinstance(parameters, dict):
        return CommandDecision(
            accepted=False, result="rejected",
            error_code=EC_INVALID_PARAMETERS,
            message=f"parameters 缺失或类型错误（got "
                    f"{type(parameters).__name__}）",
            forward_to_uart=False)
    # 键集精确匹配（J5 裁决推广：多、少均为 1002）
    expected = COMMAND_PARAM_KEYS[command]
    got = set(parameters)
    if got != expected:
        missing = sorted(expected - got)
        extra = sorted(got - expected)
        return CommandDecision(
            accepted=False, result="rejected",
            error_code=EC_INVALID_PARAMETERS,
            message=f"parameters 键集与 §8 定义不一致"
                    f"（缺 {missing}，多 {extra}）",
            forward_to_uart=False)
    if command == COMMAND_SET_SAMPLING_INTERVAL:
        interval = parameters.get("interval_ms")
        if not _is_int(interval):
            return CommandDecision(
                accepted=False, result="rejected",
                error_code=EC_INVALID_PARAMETERS,
                message=f"interval_ms 类型错误（须为 JSON 整数字面量，got "
                        f"{type(interval).__name__}）",
                forward_to_uart=False)
        if not (INTERVAL_MIN_MS <= interval <= INTERVAL_MAX_MS):
            return CommandDecision(
                accepted=False, result="rejected",
                error_code=EC_PARAMETER_OUT_OF_RANGE,
                message=f"interval_ms={interval} 越界 "
                        f"[{INTERVAL_MIN_MS}, {INTERVAL_MAX_MS}]；"
                        f"V1.0 一律拒绝不截断",
                forward_to_uart=False)
        return CommandDecision(accepted=True, result="success",
                               error_code=0, message="accepted")
    return CommandDecision(accepted=True, result="success",
                           error_code=0, message="accepted")


def validate_command_request(msg: Dict[str, Any], *,
                             self_device_id: str) -> CommandDecision:
    """ESP 侧命令校验（步 2–5；步 0 envelope 与步 1 command_id 由
    esp_process_command 负责）。msg 为完整 MQTT command envelope（§7.1）。"""
    dev = msg.get("device_id")
    if dev != self_device_id or not isinstance(dev, str):
        # 安全闸门（步 2）：不匹配不得转发 UART；响应发布在网关自身 Topic
        return CommandDecision(
            accepted=False, result="rejected",
            error_code=EC_DEVICE_ID_MISMATCH,
            message=f"device_id '{dev}' 不匹配本网关 '{self_device_id}'",
            forward_to_uart=False, respond=True,
            response_device_id=self_device_id)
    decision = validate_command_content(msg.get("command"),
                                        msg.get("parameters"))
    if not decision.accepted:
        decision.response_device_id = self_device_id  # 拒绝响应均由网关发布
    return decision


def validate_uart_command(cmd: Dict[str, Any]) -> CommandDecision:
    """STM32/UART 层命令校验（UART COMMAND payload §4.4，无 device_id）。"""
    return validate_command_content(cmd.get("command"),
                                    cmd.get("parameters"))


def esp_process_command(msg: Dict[str, Any], *,
                        self_device_id: str,
                        envelope_valid: bool = True) -> CommandDecision:
    """§7.4 ESP 命令处理顺序（冻结）：步 0–5。返回裁决含"不响应"分支与
    response 路由。

    步 0 envelope 校验（调用方先跑 mqtt.validate_mqtt_message，将结果传入
    envelope_valid）；步 1 command_id 缺失/非法 ID 格式 → 不响应；
    步 2 device 闸门 → 1004 + 网关自身 Topic；步 3–5 内容校验。
    多项违例并发时只报告首个命中项。
    """
    if not envelope_valid:
        return CommandDecision(
            accepted=False, result="rejected", error_code=0,
            message="envelope 校验失败：丢弃 + WARNING 日志 + 计数，不响应",
            forward_to_uart=False, respond=False)
    command_id = msg.get("command_id")
    if not isinstance(command_id, str) or ID_RE.fullmatch(command_id) is None:
        return CommandDecision(
            accepted=False, result="rejected", error_code=0,
            message=f"command_id={command_id!r} 缺失或不符合 ID 格式："
                    f"丢弃，不响应（无法关联响应）",
            forward_to_uart=False, respond=False)
    decision = validate_command_request(msg, self_device_id=self_device_id)
    if not decision.accepted and decision.response_device_id is None:
        decision.response_device_id = self_device_id
    return decision


def expected_uart_response(command_id: str, decision: CommandDecision,
                           applied: Optional[Dict[str, Any]] = None,
                           message: str = "") -> Dict[str, Any]:
    """构造期望的 UART RESPONSE payload（§4.5）用于向量比对。"""
    resp = {
        "command_id": command_id,
        "result": decision.result,
        "error_code": decision.error_code,
    }
    resp["message"] = message or decision.message
    if applied is not None:
        resp["applied"] = applied
    return resp


def esp_timeout_response(command_id: str, device_id: str,
                         message_id: str) -> Dict[str, Any]:
    """重发耗尽后由 ESP 生成的 MQTT response（§7.2：result=timeout,1006）。

    v1.2 §3.2：response 必填 timestamp_utc_ms/gateway_uptime_ms。"""
    return {
        "schema_version": "1.0",
        "message_id": message_id,
        "device_id": device_id,
        "timestamp_utc_ms": None,
        "gateway_uptime_ms": 0,
        "type": "response",
        "command_id": command_id,
        "result": "timeout",
        "error_code": EC_COMMAND_TIMEOUT,
        "message": "stm32 no response after retries exhausted",
    }


def retry_policy(attempt: int) -> Tuple[bool, int]:
    """ESP→STM32 命令重发策略（UART v1.2 §7 / §11）：同一 command_id 最多
    ESP_MAX_ATTEMPTS=3 次尝试，重发间隔 ESP_RETRY_GAP_MS=300 ms。

    attempt 从 1 计。返回 (是否继续尝试, 建议重发间隔 ms)。
    耗尽后由 ESP 生成 result=timeout/error_code=1006 的 MQTT response
    （esp_timeout_response）。禁止无限重试（AGENTS.md）。
    """
    if attempt < ESP_MAX_ATTEMPTS:
        return True, ESP_RETRY_GAP_MS
    return False, 0


def ui_command_state(result: Optional[str]) -> str:
    """response.result → UI 命令终态映射（error 可归并失败展示但保留码）。"""
    mapping = {"success": "success", "rejected": "rejected",
               "error": "error", "timeout": "timeout"}
    if result is None:
        return "pending"
    return mapping.get(result, "error")


class CommandLifecycle:
    """命令生命周期判据：pending → 终态；迟到 response 入库不改终态。"""

    def __init__(self, command_id: str, timeout_ms: int =
                 QT_COMMAND_TIMEOUT_MS_DEFAULT):
        self.command_id = command_id
        self.timeout_ms = timeout_ms
        self.state = "pending"
        self.late_responses: List[Dict[str, Any]] = []

    def on_timeout(self) -> bool:
        """超时判定（Qt 侧）。返回是否发生状态迁移。"""
        if self.state == "pending":
            self.state = "timeout"
            return True
        return False

    def on_response(self, result: str, arrived_after_timeout: bool) -> str:
        """response 到达处理。

        正常：pending → 终态；
        超时后迟到：终态保持 timeout，response 记为迟到（仍入库）。
        返回最终 UI 状态。
        """
        if arrived_after_timeout or self.state == "timeout":
            self.late_responses.append({"result": result})
            return self.state  # 终态不变
        self.state = ui_command_state(result)
        return self.state

    def as_dict(self) -> dict:
        return {"command_id": self.command_id, "state": self.state,
                "late_responses": self.late_responses}


class CommandIdCache:
    """§11 command_id 幂等缓存（LRU 16）：重复到达的 command 若其最终
    response 仍在缓存 → 重发同一 response（message_id 不变），不得再次
    转发 UART；缓存未命中（如仍在处理中）→ 丢弃并记录。"""

    CAPACITY = 16

    def __init__(self):
        self._store: "OrderedDict[str, Dict[str, Any]]" = OrderedDict()

    def lookup(self, command_id: str) -> Optional[Dict[str, Any]]:
        if command_id in self._store:
            self._store.move_to_end(command_id)
            return self._store[command_id]
        return None

    def remember(self, command_id: str, response: Dict[str, Any]) -> None:
        self._store[command_id] = response
        self._store.move_to_end(command_id)
        while len(self._store) > self.CAPACITY:
            self._store.popitem(last=False)


class EspCommandWorker:
    """§11 ESP 串行处理 + 幂等缓存判据模型。

    同一时刻最多 1 条命令（自开始校验至 response 发布完成）；
    处理期间到达的其他 command 直接丢弃并计数，不响应（Qt 超时呈现）。"""

    def __init__(self, self_device_id: str):
        self.self_device_id = self_device_id
        self.busy = False
        self.dropped_while_busy = 0
        self.cache = CommandIdCache()
        self.forwarded: List[Dict[str, Any]] = []

    def submit(self, msg: Dict[str, Any], *,
               envelope_valid: bool = True) -> Dict[str, Any]:
        """处理一条 command envelope → 动作描述。"""
        command_id = msg.get("command_id")
        # 串行：处理期间到达者丢弃（§11；但"不响应"分支的丢弃发生在校验前
        # 与否不影响语义——本模型在串行闸门先于一切处理）
        if self.busy:
            self.dropped_while_busy += 1
            return {"action": "dropped_serial", "command_id": command_id,
                    "respond": False}
        # 幂等：命中缓存且响应在 → 重发同一响应，不再转发 UART
        cached = self.cache.lookup(command_id) if isinstance(command_id, str) \
            else None
        if cached is not None:
            return {"action": "resend_cached", "command_id": command_id,
                    "respond": True, "response": cached,
                    "response_topic": response_topic_for(self.self_device_id)}
        decision = esp_process_command(msg, self_device_id=self.self_device_id,
                                       envelope_valid=envelope_valid)
        result = decision.as_dict()
        result["command_id"] = command_id
        if not decision.respond:
            result["action"] = "no_response"
            result["respond"] = False
            return result
        if decision.accepted:
            self.busy = True  # 转发 UART 至 response 发布完成期间为 busy
            self.forwarded.append({"command_id": command_id,
                                   "command": msg.get("command"),
                                   "parameters": msg.get("parameters")})
            result["action"] = "forward_uart"
            result["response_topic"] = \
                response_topic_for(decision.response_device_id
                                   or self.self_device_id)
            return result
        response = esp_timeout_response(command_id,
                                        decision.response_device_id
                                        or self.self_device_id,
                                        message_id="resp-" + str(command_id))
        response.update({"result": decision.result,
                         "error_code": decision.error_code,
                         "message": decision.message})
        self.cache.remember(command_id, response)
        result["action"] = "reject_publish"
        result["respond"] = True
        result["response"] = response
        result["response_topic"] = \
            response_topic_for(decision.response_device_id
                               or self.self_device_id)
        return result

    def complete(self, response: Dict[str, Any]) -> None:
        """response 发布完成：解除串行占用并写入幂等缓存。"""
        self.busy = False
        if response.get("command_id"):
            self.cache.remember(response["command_id"], response)
