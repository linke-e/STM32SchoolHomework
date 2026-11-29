# RPT-T02-002 — Agent 02 固件硬件测试报告（HARDWARE）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T02-002 |
| **Task ID** | T-02 |
| **执行日期** | —（未执行） |
| **测试模式** | **HARDWARE**（真实 ESP-01S + STM32 + EMQX） |
| **当前状态** | **BLOCKED / NOT_RUN**（前置条件未满足，见 §2；AGENTS.md：不得将模拟测试冒充硬件测试，未执行必须 NOT_RUN） |
| **关联** | RPT-T02-001（SIMULATED，已执行）；TEST_PLAN Hardware 场景；M3 Gate |

## 1. 已完成的硬件无关验证（引用）

- 目标构建（ESP-01S 1MB / dout / Core 3.1.2 锁定）：**SUCCESS**（R6 构建级关闭）。
- 全部协议逻辑（帧层/编解码/命令管线/事件/队列/看门狗）：SIMULATED 层全绿
  （RPT-T02-001）。

## 2. BLOCKED 原因

| 前置条件 | 状态 |
|---|---|
| 真实 ESP-01S + 转接底板（实物针脚/供电核对） | NOT_RUN（硬件在位情况待确认；FLASHING.md §4 给出核对清单） |
| EMQX 实例与凭据（T-06a / M0 遗留 O2） | NOT_RUN（本机 1883 不可达，2026-11-28 复测） |
| STM32 侧固件（T-01，UART 对接互审） | NOT_RUN（Agent 01 未交付） |
| PC 局域网 IP 固定（R7） | NOT_RUN |

## 3. 待执行清单（前置条件满足后逐项补录）

依据 TEST_PLAN.md Hardware 场景 + ACCEPTANCE_CRITERIA Agent 02：

| # | 场景 | 判据 | 状态 |
|---|---|---|---|
| H-01 | ESP-01S 独立供电、启动绑带核对、boot 日志 | 启动自检 PASS（TV-CRC-001 0x4B37 日志） | NOT_RUN |
| H-02 | Wi-Fi 连接/断线恢复（指数退避） | `wifi_disconnected → connected` 事件对 + retained online 恢复 | NOT_RUN |
| H-03 | EMQX 认证失败/成功、ACL 拒绝 | 认证失败不发布；成功后订阅 command | NOT_RUN |
| H-04 | LWT：ESP 断电 → retained offline；恢复 → online | 二次掉线 offline 均呈现（ADR-0003 J9 硬件项） | NOT_RUN |
| H-05 | MQTT 命令转发 STM32、响应反向发布 | Qt 呈现 success/rejected/timeout 四态 | NOT_RUN |
| H-06 | STM32 无响应重发耗尽 → timeout/1006（4200 ms） | 串口日志 3 次尝试 + Qt timeout 呈现 | NOT_RUN |
| H-07 | Broker 重启自动恢复（退避 + 重订阅 + 队列倾泻顺序） | ADR-0004 §3.2 顺序：online 先行 | NOT_RUN |
| H-08 | 断网 60 s 队列满载策略（R8/ADR-0004） | 丢弃计数与串口诊断一致；无 OOM（堆水位日志） | NOT_RUN |
| H-09 | UART RX overrun 注入（帧中段丢字节）后继帧恢复 | 后继帧解出、错帧率事件符合窗口规则 | NOT_RUN |
| H-10 | DHT22 采样周期命令生效 | applied.interval_ms = 实际生效值 | NOT_RUN |
| H-11 | RSSI 上报与 status 60 s 刷新 | retained status RSSI ∈ [-128,0] | NOT_RUN |
| H-12 | 24h 无持续内存泄漏/不可恢复故障；**ADR-0004 §11 A3 实测门**：正常连接态空闲堆实测（连续观测，非单点） | 堆水位曲线、错帧/丢弃计数平稳；若正常连接态空闲堆 <12 KB → **禁止未实测即调参**，经 minor ADR 重调水位阈值（8/10 KB） | NOT_RUN |
| H-13 | 环缓冲溢出观测（长时间 Wi-Fi 阻塞） | buffer_overflow/ring_overflow 计数、回扫恢复 | NOT_RUN |

## 4. 执行义务

前置条件满足后由 Agent 02 补录各场景：环境（版本/供电/接线实测）、步骤、
预期、实际、日志引用。独立验证由 Agent 05 执行（TEST_PLAN 层级表）。

— Agent 02，2026-11-28（占位建档，如实标注全部 NOT_RUN/BLOCKED）
