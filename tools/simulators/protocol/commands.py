# -*- coding: utf-8 -*-
"""命令白名单与 result×error_code 矩阵判据（测试判据 / test oracle）。

依据：MQTT_PROTOCOL.md v1.1 §7–§8、UART_PROTOCOL.md v1.1 §4.4/§4.5/§7、
      DATA_SCHEMA.md v1.1 §5、INTERFACE_CONTRACTS.md v1.1（命令生命周期）

矩阵（冻结）：
  未知命令            -> rejected, 1001
  参数缺失/类型错误   -> rejected, 1002
  参数越界            -> rejected, 1003（不执行、不截断——V1.0 一律拒绝）
  device_id 不匹配    -> rejected, 1004（且不得转发到 UART）
  执行失败            -> error,    1005
  STM32 无响应        -> timeout,  1006（ESP 生成；仅 MQTT 层合法值）

判定顺序解释（已列入报告未解决问题清单，待 Agent 00 确认）：
  device_id 不匹配（1004）最先判定（安全闸门，拒绝即不解析内容）；
  其次未知命令（1001）→ 参数类型（1002）→ 参数范围（1003）。

UI 命令状态机（INTERFACE_CONTRACTS 冻结）：
  pending -> success | rejected | error | timeout；
  Qt 默认超时 5000 ms；超时后迟到 response 仍入库但不改变 UI 已呈现终态。
"""

from dataclasses import dataclass
from typing import Any, Dict, List, Optional, Tuple

from .payloads import ERROR_CODE_REGISTRY

COMMAND_SET_SAMPLING_INTERVAL = "set_sampling_interval"
COMMAND_GET_DEVICE_INFO = "get_device_info"
COMMAND_GET_SENSOR_STATUS = "get_sensor_status"

INTERVAL_MIN_MS = 2000     # 冻结（含端点）
INTERVAL_MAX_MS = 3600000  # 冻结（含端点）
INTERVAL_DEFAULT_MS = 5000

# 白名单（冻结；扩展必须经 ADR）
COMMAND_WHITELIST = {
    COMMAND_SET_SAMPLING_INTERVAL,
    COMMAND_GET_DEVICE_INFO,
    COMMAND_GET_SENSOR_STATUS,
}

EC_UNKNOWN_COMMAND = 1001
EC_INVALID_PARAMETERS = 1002
EC_PARAMETER_OUT_OF_RANGE = 1003
EC_DEVICE_ID_MISMATCH = 1004
EC_EXECUTION_FAILED = 1005
EC_COMMAND_TIMEOUT = 1006

# Qt 命令超时默认值（INTERFACE_CONTRACTS 冻结）
QT_COMMAND_TIMEOUT_MS_DEFAULT = 5000


@dataclass
class CommandDecision:
    """命令校验裁决。forward_to_uart=False 表示不得转发 UART。"""
    accepted: bool
    error_code: int = 0
    result: str = "success"
    message: str = ""
    forward_to_uart: bool = True

    def as_dict(self) -> dict:
        return {
            "accepted": self.accepted,
            "result": self.result,
            "error_code": self.error_code,
            "message": self.message,
            "forward_to_uart": self.forward_to_uart,
        }


def _is_int(v: Any) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def validate_command_content(command: Any, parameters: Any) \
        -> CommandDecision:
    """命令内容校验（白名单/参数类型/范围），不含 device 闸门。

    供两层复用：
      - ESP/MQTT 层（validate_command_request）在 device 校验通过后调用；
      - STM32/UART 层直接调用（UART COMMAND payload §4.4 无 device_id，
        device 闸门在 ESP 转发前完成——MQTT §8"不匹配不得转发到 UART"）。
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
    if command == COMMAND_SET_SAMPLING_INTERVAL:
        interval = parameters.get("interval_ms")
        if interval is None:
            return CommandDecision(
                accepted=False, result="rejected",
                error_code=EC_INVALID_PARAMETERS,
                message="缺少参数 interval_ms",
                forward_to_uart=False)
        if not _is_int(interval):
            return CommandDecision(
                accepted=False, result="rejected",
                error_code=EC_INVALID_PARAMETERS,
                message=f"interval_ms 类型错误（got "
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
    # get_device_info / get_sensor_status：无参命令
    if parameters:
        # 解释性约定：无参命令携带任何参数按 1002 拒绝（白名单"无"参数）
        return CommandDecision(
            accepted=False, result="rejected",
            error_code=EC_INVALID_PARAMETERS,
            message=f"{command} 不接受参数（白名单约束：无）",
            forward_to_uart=False)
    return CommandDecision(accepted=True, result="success",
                           error_code=0, message="accepted")


def validate_command_request(msg: Dict[str, Any], *,
                             self_device_id: str) -> CommandDecision:
    """ESP 侧命令校验（MQTT command → UART COMMAND 转发前的全部闸门）。

    msg 为完整 MQTT command envelope（§7.1：command_id/device_id/type/
    command/parameters）。
    """
    dev = msg.get("device_id")
    if dev != self_device_id or not isinstance(dev, str):
        # 安全闸门：不匹配不得转发 UART，内容不再判定的语义见模块 docstring
        return CommandDecision(
            accepted=False, result="rejected",
            error_code=EC_DEVICE_ID_MISMATCH,
            message=f"device_id '{dev}' 不匹配本网关 '{self_device_id}'",
            forward_to_uart=False)
    return validate_command_content(msg.get("command"), msg.get("parameters"))


def validate_uart_command(cmd: Dict[str, Any]) -> CommandDecision:
    """STM32/UART 层命令校验（UART COMMAND payload §4.4，无 device_id）。"""
    return validate_command_content(cmd.get("command"),
                                    cmd.get("parameters"))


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
    """重发耗尽后由 ESP 生成的 MQTT response（§7.2：result=timeout,1006）。"""
    return {
        "schema_version": "1.0",
        "message_id": message_id,
        "command_id": command_id,
        "device_id": device_id,
        "type": "response",
        "result": "timeout",
        "error_code": EC_COMMAND_TIMEOUT,
        "message": "stm32 no response after retries exhausted",
    }


def retry_policy(attempt: int) -> Tuple[bool, int]:
    """ESP→STM32 命令重发策略（UART §7）：同一 command_id 最多 3 次尝试。

    attempt 从 1 计。返回 (是否继续尝试, 建议重发间隔 ms ≥500)。
    3 次尝试仍失败 → 由 ESP 生成 result=timeout/error_code=1006 的
    MQTT response（esp_timeout_response）。禁止无限重试（AGENTS.md）。
    """
    if attempt < 3:
        return True, 500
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
