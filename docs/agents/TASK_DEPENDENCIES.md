# Agent 任务依赖与并行计划

## 依赖图

```mermaid
%%{init: {"theme":"base","themeVariables":{"background":"#000000","primaryColor":"#000000","primaryTextColor":"#ffffff","primaryBorderColor":"#ffffff","lineColor":"#ffffff","secondaryColor":"#000000","secondaryTextColor":"#ffffff","secondaryBorderColor":"#ffffff","tertiaryColor":"#000000","tertiaryTextColor":"#ffffff","tertiaryBorderColor":"#ffffff","clusterBkg":"#000000","clusterBorder":"#ffffff","edgeLabelBackground":"#000000","titleColor":"#ffffff"}}}%%
flowchart TD
    A00["M0: Agent 00<br/>Architecture / Contracts"]
    A05["Agent 05<br/>Simulators / Test Harness"]
    A01["Agent 01<br/>STM32 Firmware"]
    A02["Agent 02<br/>ESP8266 Gateway"]
    A03["Agent 03<br/>Qt Infrastructure"]
    A04["Agent 04<br/>Qt UI / Business"]
    A06["Agent 06<br/>Integration / Release"]
    A00 --> A01
    A00 --> A02
    A00 --> A03
    A00 --> A05
    A00 --> A04
    A05 --> A01
    A05 --> A02
    A05 --> A03
    A03 --> A04
    A01 --> A06
    A02 --> A06
    A03 --> A06
    A04 --> A06
    A05 --> A06
```

## 阶段与 Gate

### M0 — 架构与工具准备
Agent 00 冻结协议/接口/目录；Agent 05 建立测试骨架和协议向量；Agent 06 验证 EMQX 部署路径。
**Gate：** UART、MQTT、数据库接口冻结，工具链风险记录完成。

### M1 — 并行模块实现
Agent 01 STM32；Agent 02 ESP8266；Agent 03 Qt 基础设施；Agent 05 模拟器和自动化测试；Agent 04 可做静态 UI 原型。
开工前置：Agent 01/02/03/04 首项完成 v1.2 可实施性确认（M0_GATE_REVIEW 遗留项 O5）。
**Gate：** 模块独立构建，模拟器可驱动 Qt/ESP 测试；以向量集 1.2.0（对齐协议 v1.2，经 Agent 00 复核）为判据。

### M2 — Qt 业务接入
Agent 03 发布稳定 MqttService、Repository、领域模型 API；Agent 04 完成 UI 接入；Agent 05 测试。
**Gate：** UI 不直接访问 MQTT/SQL。

### M3 — 设备联调
STM32↔ESP UART；ESP↔EMQX；Qt↔EMQX；MQTTX 观察和发测试消息。
**Gate：** 真实遥测到达 Qt，Qt 命令到达 STM32 并返回响应。

### M4 — 系统验收与发布
Agent 06 组织端到端、异常恢复、24h 稳定性和发布；Agent 05 独立报告；Agent 00 审查。
**Gate：** 真实硬件主链路和发布文档完成。

## 阻塞规则
依赖未通过 Gate 不得验收；公共接口变化时受影响任务转 BLOCKED；并行任务用独立分支/Worktree；Agent 06 不得私改模块内部实现绕过缺陷。
