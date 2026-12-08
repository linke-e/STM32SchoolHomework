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
（"24h"已于 2026-12-08 校准为"单次连续运行不少于 9 小时"，见 `ACCEPTANCE_CRITERIA.md` 文首的校准记录。）

## 阻塞规则
依赖未通过 Gate 不得验收；公共接口变化时受影响任务转 BLOCKED；并行任务用独立分支/Worktree；Agent 06 不得私改模块内部实现绕过缺陷。

## Gate 状态（Agent 00 维护；2026-12-08）

| Gate | 状态 | 宣告依据 |
|---|---|---|
| M0 | **CLOSED（2026-11-29）** | M0_GATE_REVIEW §8（O1–O6 全关；EMQX 6.3.3 实测固定 + Agent 00 复跑冒烟 13/13） |
| M1 | **CLOSED（2026-12-02）** | REVIEW_M2-002 §4：模块 01/02/03/05 全 ACCEPTED，官方向量集 1.2.0 四方同判据 |
| M2 | **CLOSED（2026-12-02）** | REVIEW_M2-002 §4：T-03 API FROZEN、T-04 ACCEPTED、「UI 不直接访问 MQTT/SQL」双方独立 grep 零命中 |
| M3 | **CLOSED（2026-12-07）** | REVIEW_M3-001：八个步骤在真实硬件上全部通过；联调期间的 14 个问题记录全部关闭 |
| M4 | **CLOSED（2026-12-08）** | REVIEW_M4-001：真实硬件主链路通过；9 小时连续运行测试通过并经 Agent 00 独立复核；Qt 部署说明完成。带出一项未验证事项：网关的空闲内存没有测量（H-12） |

模块验收台账：T-01/T-02/T-03/T-04 **ACCEPTED**（REVIEW_M2-001 §5 + REVIEW_M2-002 §3）；向量集 1.2.0 ACCEPTED；T-06 的集成与发布义务已在 M3、M4 完成。

## V1 封盘记录（Agent 00 维护；2026-12-08）

| 项目 | 内容 |
|---|---|
| 封盘日期 | 2026-12-08 |
| 封盘时的状态 | M0–M4 全部 CLOSED（见上表）；T-01 至 T-04 已验收；全部问题记录已关闭 |
| 封盘后不再变动 | 固件、协议和 Qt 程序的功能 |
| 封盘后只做文档整理 | 2026-12-08：`firmware/` 下原有的四份接线表合并为 `firmware/接线表.md`；仓库首页 `README.md` 重写为面向 GitHub 仓库页的项目介绍（原文是系统架构文档的旧副本）。两项都只改文档，不涉及代码和协议 |
| 封盘后的两项改动（均已验收） | ① **T-04R 界面配色与控件尺寸刷新**（Agent 04）：只改外观，ACCEPTED，记录见 `docs/reports/REVIEW_T04-002_ui_refresh.md`。② **CR-T03-8**（Agent 03）：修复"断线重连后收不到任何消息而界面仍显示已连接"，CLOSED，记录见 `docs/reports/CR-T03-8_resubscribe_silent_loss.md`。两项都不涉及固件、协议、数据库结构和 Qt 公共接口 |
| 当前自动测试基线 | Qt 16 项（新增 `tst_resubscribe`）；STM32 宿主测试 29 项加向量 32 项；网关宿主测试 269 项 |
| 带出的未验证事项 | 网关的空闲内存没有测量（H-12）；光照传感器没有做长时间验证 |

封盘之后只做答辩准备。如果发现影响演示的问题，仍按原流程处理：立案问题记录、指定负责人、复核后关闭。
