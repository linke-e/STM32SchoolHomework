# -*- coding: utf-8 -*-
"""集成场景脚本 — MQTT 链路健壮性测试（Agent 05 / Agent 06 协作）。

场景（TEST_PLAN.md v1.1「MQTT 场景」）：
  1 broker_restart — Broker 重启：ESP 重连退避、Qt 重订阅、retained status 恢复
  2 duplicate      — QoS 1 重复投递（mqtt_simulator attack A 段）
  3 out_of_order   — 遥测 sequence 乱序到达（attack B 段）
  4 rate_limit     — 限频违规 event 注入（attack C 段，ESP 责任侧观测）
  5 schema/device  — 非法 schema_version / device_id 不匹配拒绝（attack D/E 段）

状态：全部 NOT_RUN（M0）。前置条件：
  - Agent 06 完成 EMQX 部署（deploy/emqx/README.md，版本回填）
  - 凭据经环境变量 MQTT_USERNAME/MQTT_PASSWORD 提供（不落盘）
  - Qt 端可运行（T-INT-002 需要 Agent 03 交付）

用法（Broker 就绪后）：
  python tests/scripts/integration_mqtt.py --scenario broker_restart \
      --host <PC_LAN_IP> --port 1883
  python tests/scripts/integration_mqtt.py --scenario duplicate --host ...

结果输出：JSON（机器）+ stdout（人类），状态词汇仅
PASS/FAIL/NOT_RUN/BLOCKED/NOT_APPLICABLE。
"""

import argparse
import json
import socket
import subprocess
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "simulators"))

MQTT_SIM = REPO_ROOT / "tools" / "simulators" / "mqtt_simulator.py"

SCENARIOS = {
    "broker_restart": {
        "title": "Broker 重启恢复",
        "steps": [
            "1. 启动 mqtt_simulator.py gateway（retained online + 订阅 command）",
            "2. 停止 Broker（Agent 06 提供的受控方式），等待 gateway 断线",
            "3. 重启 Broker",
            "4. 断言：gateway 指数退避重连成功（初始 1s 倍增上限 60s）；"
            "LWT offline 消息曾以 retained 发布；恢复后发布 retained online；"
            "command 订阅恢复",
            "5. Qt 侧（若运行）：断线事件 mqtt_disconnected 入库；恢复后"
            "mqtt_connected 入库；retained status 刷新在线状态",
        ],
        "pass_criteria": ["重连成功", "LWT/online 序列正确", "重订阅成功"],
    },
    "duplicate": {
        "title": "QoS 1 重复投递幂等",
        "steps": [
            "1. Qt 端运行并订阅",
            "2. mqtt_simulator.py attack 注入同一 message_id 遥测 ×3",
            "3. 断言：Qt 仅处理一次（telemetry_messages 1 行；幂等统计 +2）",
        ],
        "pass_criteria": ["无重复入库", "幂等计数=2"],
        "vectors": "TV-MQTT-021",
    },
    "out_of_order": {
        "title": "遥测 sequence 乱序",
        "steps": [
            "1. 注入 sequence 1002 后 1001",
            "2. 断言：Qt 按到达序记录，不插补不丢帧；间隙统计不误报",
        ],
        "pass_criteria": ["两条均入库", "无插补"],
        "vectors": "TV-MQTT-020 关联 TV-FRAME-018",
    },
    "rate_limit": {
        "title": "event 限频违约观测",
        "steps": [
            "1. 注入 stm32_heartbeat_lost 两条（间隔 <60s）",
            "2. 断言（产品 ESP 为被测对象时）：真实固件第二条不应存在；"
            "（模拟器注入用于验证 Qt 不因重复事件崩溃）",
        ],
        "pass_criteria": ["Qt 稳定处理", "（固件复测时）第二条未发布"],
        "vectors": "TV-MQTT-018",
    },
    "schema_device": {
        "title": "schema_version / device_id 一致性拒绝",
        "steps": [
            "1. 注入 schema_version=2.0 与 device_id≠Topic 消息",
            "2. 断言：Qt 全部拒绝；schema_mismatch 事件入库（error）",
        ],
        "pass_criteria": ["零入库", "schema_mismatch 事件存在"],
        "vectors": "TV-MQTT-005/003",
    },
}


def broker_reachable(host: str, port: int) -> bool:
    try:
        with socket.create_connection((host, port), timeout=3):
            return True
    except OSError:
        return False


def run_scenario(args) -> int:
    sc = SCENARIOS[args.scenario]
    report = {
        "scenario": args.scenario,
        "title": sc["title"],
        "mode": "SIMULATED",
        "status": None,
        "steps": sc["steps"],
        "pass_criteria": sc["pass_criteria"],
        "environment": {"host": args.host, "port": args.port},
        "label": "SIMULATED",
    }
    if not broker_reachable(args.host, args.port):
        report["status"] = "BLOCKED"
        report["detail"] = (f"Broker {args.host}:{args.port} 不可达——"
                            "前置条件 O2（EMQX 部署）未完成")
        print(json.dumps(report, ensure_ascii=False, indent=2))
        return 3

    # Broker 可达但 M0 无被测 Qt 端：除无被测对象场景外保持 NOT_RUN 声明
    if args.execute:
        # M1+ 阶段扩展点：驱动 mqtt_simulator attack / 观测 Qt 行为
        if args.scenario == "duplicate":
            r = subprocess.run(
                [sys.executable, "-I", str(MQTT_SIM), "attack",
                 "--host", args.host, "--port", str(args.port)],
                capture_output=True, text=True, timeout=120)
            report["detail"] = {"attack_exit": r.returncode,
                                "stdout_tail": r.stdout[-2000:]}
            report["status"] = "NOT_RUN"  # 断言端未接入，注入成功≠测试通过
        else:
            report["status"] = "NOT_RUN"
            report["detail"] = "断言端（Qt）未交付，无法判定 PASS/FAIL"
    else:
        report["status"] = "NOT_RUN"
        report["detail"] = ("--execute 未指定；本脚本当前仅做前置检查与"
                            "场景声明（M0 状态，禁止标 PASS）")
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 0 if report["status"] in ("PASS", "NOT_RUN") else 3


def main() -> int:
    ap = argparse.ArgumentParser(description="MQTT 集成场景脚本 (Agent 05)")
    ap.add_argument("--scenario", choices=list(SCENARIOS), required=True)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=1883)
    ap.add_argument("--execute", action="store_true",
                    help="执行注入步骤（仍需断言端才可判 PASS）")
    args = ap.parse_args()
    return run_scenario(args)


if __name__ == "__main__":
    raise SystemExit(main())
