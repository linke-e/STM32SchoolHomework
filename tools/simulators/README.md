# Simulators — Agent 05

**所有权：** Agent 05 | **依据：** UART_PROTOCOL.md v1.2 / MQTT_PROTOCOL.md v1.2 / DATA_SCHEMA.md v1.2

## 目录结构

```
tools/simulators/
├── protocol/            # 协议参考实现（测试判据 / test oracle，非产品代码）
│   ├── crc.py           #   CRC-16/MODBUS：逐位法+查表法双实现，0x4B37 验签自测
│   ├── frame.py         #   帧编解码 + 增量解析状态机 + 五诊断计数器 + RxRing
│   ├── payloads.py      #   六类 UART payload 校验器 + MQTT data 形态
│   ├── mqtt.py          #   envelope 双形态校验/schema 三步判定/限频/幂等/LWT/QoS 矩阵
│   └── commands.py      #   命令白名单 × result×error_code 矩阵/生命周期/重发策略
├── uart_simulator.py    # UART 链路模拟器
├── mqtt_simulator.py    # MQTT 网关模拟器
└── README.md
```

**角色说明**：`protocol/` 是 Agent 05 维护的测试判据——Agent 01/02/03 的产品实现
须与之一致并通过同一向量集（`tests/vectors/`）；冲突时以协议文档为唯一权威。

## UART Simulator（uart_simulator.py）

| 模式 | 用途 | 示例 |
|---|---|---|
| `decode` | 字节流 → 事件与五计数器报告（串口/文件/stdin/内联 hex） | `python -I -B uart_simulator.py decode --hex "AA 55 ..."` |
| `send` | 周期发送合法遥测+心跳帧（驱动 ESP/Qt 开发） | `python -I -B uart_simulator.py send --port COM3 --loop` |
| `attack` | 重放任意 TV-FRAME 向量字节流（分片/粘连/坏 CRC/超时…） | `python -I -B uart_simulator.py attack --vector TV-FRAME-013 --port COM3 --realtime` |
| `respond` | 模拟 STM32 命令响应（set_sampling_interval/get_*，含 1001–1003 拒绝） | `python -I -B uart_simulator.py respond --port COM3`；离线联调加 `--wrap-json` |

串口为 115200 8N1（pyserial 3.5）；不给 `--port` 时走文件/stdout（无硬件可测）。

## MQTT Simulator（mqtt_simulator.py）

| 模式 | 用途 | Broker 依赖 |
|---|---|---|
| `validate` | 离线校验一条消息（envelope 全量规则） | **无**——当前即可用 |
| `gateway` | ESP8266 行为模拟：retained online → 订阅 command → 1001–1004 校验 → response 发布；LWT 挂载 | 有（O2） |
| `attack` | 注入 QoS 1 重复 ×3 / sequence 乱序 / 限频违规 event / 坏 schema / device 不匹配 | 有（O2） |

```bash
# 离线校验（立即可用）
python -I -B mqtt_simulator.py validate --topic "iot/v1/devices/stm32_001/telemetry" --message msg.json

# Broker 就绪后（Agent 06 O2 完成）
python -I -B mqtt_simulator.py gateway --host <PC_LAN_IP> --uart-out uart.bin --loopback-response
python -I -B mqtt_simulator.py attack --host <PC_LAN_IP>
```

- 传输层 `--transport auto|paho|mqttx-cli`：优先 paho-mqtt（`pip install paho-mqtt`）；
  mqttx-cli 为备选（本机 1.13.2 可用，但实测其对连接失败返回码 0——工具内已用
  TCP preflight 规避，不可依赖其返回码）。
- Broker 不可达时快速失败并输出 `status=BLOCKED`（**不会静默伪通过**）。
- 凭据经 `--username/--password` 或环境变量 `MQTT_USERNAME/MQTT_PASSWORD` 传入，
  不写入本仓库；日志不输出明文密码（AGENTS.md）。

## 状态（2026-11-27，SIMULATED）

- 判据已对齐 v1.2 基线（REVIEW_T05-001 CR-05 整改，判据缺陷 OD-1～12 修复；
  探针 P1–P10 复验全绿）——见 `tests/reports/SIMULATED/RPT-T05-002*.md`。
- protocol/ + uart 四模式：可用，已实测。
- mqtt validate：可用；gateway/attack：**BLOCKED**（前置 O2 EMQX 部署未完成）。
- 运行建议 `python -I -B`：不写 `__pycache__` 进仓库（OD-12）。
