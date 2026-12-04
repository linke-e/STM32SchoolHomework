# RPT-T06-002（中期）— M3 Bring-up 进度状态报告

| 项 | 值 |
|---|---|
| **性质** | **中期状态报告（归档点快照）**，非终版交付；终版集成记录将在全链贯通后以 RPT-T06-002 另文交付（M3_WIRING §5 Agent 06 义务） |
| **Owner** | Agent 06（Integration & Release Engineer） |
| **收件** | Agent 00（审查/Gate 裁决） |
| **日期** | 2026-12-03 深夜 |
| **状态词汇** | 全文仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE；SIMULATED 与 HARDWARE 区分标注 |
| **证据目录** | `docs/reports/evidence/RPT-T06-002/`（14 文件） |

---

## 1. 执行摘要

M3 八步逐级点亮已完成 §3-1～§3-7 的主体：STM32 两行判据 PASS（HARDWARE）、ESP crc16 冻结判据 PASS（HARDWARE）、Wi-Fi/DHCP/ICMP 全通、EMQX 6.3.3 healthy、网关可达在线（retained online + NTP 同步）。两个阻断级 CR（CR-T01-4 / CR-T02-5）均已修复并硬件复测闭环。

**当前剩余两层卡点（均为硬件/固件交付物，非 Broker/集成侧）**：

1. **UART 链路（W1/W2）间歇接触**——W1 实锤"偶通"（某会话收到过一帧全校验真心跳后复断），W2 在命令重试窗口 STM32 RX 零字节。接线拓扑经用户两次确认无误，不稳定点定位在模组机械边界。**处置：用户正在换新 ESP-01S 模组（含拔除两端悬空的 IO2 飞线）。**
2. **网关重启循环**——每 13~42s 一轮、死于 uptime 13~17s（Wi-Fi/MQTT 连接爆发完成后）。供电源天花板已用手机充电器换源排除、端子推紧排除、固件排除（同固件曾稳定 38 min）→ 与卡点 1 同属模组机械边界，随模组更换一并处置。

**固件侧关键路径**：BH1750 垃圾条目根因（Agent 01 SWD 取证=栈溢出正在进行）已四层修复并经 REVIEW_T01-005 + ADR-0007 审结，派生 CR-T01-51/52/53 代码全写完；**但板上仍运行修复前固件，终版（22:01 构建）未烧**。**STM32 重烧必须在遥测端到端验证之前完成**——否则模组换好后 UART 物理层虽通，垃圾条目仍会令 ESP 按协议丢弃 100% 遥测帧。

## 2. 已闭环层（全部 HARDWARE 证据）

| 层 | 判据 | 结果 | 证据 |
|---|---|---|---|
| §3-1 STM32 启动 | `selftest ok` + `app booted` 两行 | **PASS**（CR-T01-4 修复后复测） | `stm32_two_lines_crt014_retest_pass.txt` |
| §3-5 ESP 冻结闸门 | `crc16 self-test (TV-CRC-001): PASS (0x4B37)` | **PASS**（精确命中） | `esp_boot_crc16_pass_wifi_silent.txt` |
| Wi-Fi/DHCP/ICMP | 关联 + 192.168.0.103 + ping 4/4 TTL=255 | **PASS**（WPA3→WPA2 环境约束已记入 deploy/emqx/README.md） | 见 RPT-T06-001 及记忆台账 |
| Broker | EMQX 6.3.3 Docker healthy；认证/ACL 按 MQTT v1.2 矩阵 | **PASS**（O2 交付，M0 Gate 已闭） | `RPT-T06-001_emqx_o2.md` |
| 网关云侧 | retained online / NTP（~12s 同步）/ LWT / 三事件 / 命令接收 | **PASS**（Agent 02 复测 R1-R8 全命中） | `firmware/esp8266/tests/hardware/evidence/` |
| CR-T01-4 修复闭环 | 宿主 22/22 + 32/32 无回归 + 真机两行 | **PASS** | `firmware/stm32/reports/RPT-T01-004_CRT014_resolution.md` |
| CR-T02-5 修复闭环 | setServer + on_connected + 4s 超时，R1-R8 真机 | **PASS** | `firmware/esp8266/tests/reports/RPT-T02-004_crt025_resolution.md` |

## 3. 当前卡点：证据与排除链

### 3.1 网关重启循环

**症状**（HARDWARE，`reboot_loop_probe3_charger_swap_unresolved.txt` 等）：会话周期 13~42s 不规则；每会话死于 uptime 13~17s（= Wi-Fi 关联 + MQTT CONNECT + retained 发布这一串突发动作完成后数秒内）；LED 表现熄灭→蓝闪（GPIO2 日志/射频活动）→熄灭。

**排除链**：

| 假设 | 处置 | 结果 |
|---|---|---|
| 供电源（PC USB 500mA 天花板） | 换手机充电器（≥1A） | **排除**（循环依旧，90s 窗 4 会话） |
| 端子/接线松动 | 用户逐段推紧 | **排除**（循环依旧） |
| 固件 | 与稳定 38 min 会话及 Agent 02 复测完全同版（期间零烧录） | **排除** |
| 路由器/Wi-Fi | RSSI 稳定 −35~−47，NTP 每会话 ~12s 同步成功 | **排除** |
| **模组机械边界**（IO2 飞线悬空于 strapping 脚 GPIO2 + 模组反插受热退化 + 插座接触） | **处置中：换新 ESP-01S + 完全拔除 IO2 飞线（模组端也拔），平插复位** | 待复验 |

**IO2 飞线嫌疑机理**：CH340 RX 已移接 PA2 后该飞线两端全悬空；GPIO2 为 strapping 脚（每次复位采样须为高），悬空天线在采样窗拉低 → 坏 boot mode；GPIO2 兼蓝灯脚，可解释"断续闪蓝灯"。

### 3.2 UART 链路间歇接触

**W1（STM32 TX→ESP RX）= 偶通实锤**：重启循环期间某会话 `stm32_heartbeat_lost` 在 **uptime 16663ms** 开火（其余会话恒 9935/9944ms）。`heartbeat_monitor.cpp` 语义：`last_valid_ms_` 仅被 `on_valid_heartbeat()` 刷新（`main.cpp:120`，仅 CRC+长度+schema 全过的 MSG_HEARTBEAT 触发）→ **该会话 ~6.7s 确实收到过一帧真心跳，随后链路复断**。W1 拓扑已按 M3_WIRING W1/W2/W9 标准接线（用户两次确认）→ 间歇点在机械边界而非接线。

**W2（ESP TX→STM32 RX）= 重试窗口零字节**（HARDWARE，`cmd_downlink_timeout_1006.txt` + `stm32_rx_counters_zero_after_cmd.txt`）：desktop_app 发布 `set_sampling_interval` → ESP 三次 UART 转发耗尽 → 5.0s 后 `timeout/1006`；命令后 STM32 心跳 stats 五计数器仍全零（计数器由 `uart_link.c:116` RX 逐字节驱动，经源码核验为真实计数）→ STM32 RX 在该窗口连损坏字节都未收到。

**W1 通了的正向判据（复验将用）**：Broker 出现 `stm32 heartbeat recovered` 事件（`main.cpp:121-123` recovered 路径）+ heartbeat_lost 不再逐会话 9944 开火。

## 4. 固件侧：BH1750 / CR-T01-51/52/53（Agent 01 交付流）

| 项 | 状态 |
|---|---|
| 根因 | Agent 01 SWD 取证：**栈溢出正在进行**（MSP 越栈底 88B；error_code=0x08003664 恰为 map 中 "BH1750" 串地址）→ RPT-T01-005 |
| 修复 | 四层：栈 1536→2048B / poll 预置合法默认+出站门禁 / BH1750 三败降级 2003+低频重探 / 栈底 0xA5 哨兵（宿主 23/23 + 向量 32/32，目标构建 0/0） |
| 审结 | REVIEW_T01-005 + ADR-0007（规范归属裁决：CANON 主路径 error/2001，sensor_corrupt 门禁降为最后防线）；新派生 CR-T01-51（write_status_sensor 门禁）/52（全栈填充+扫描）/53（死代码清理）——**代码全写完** |
| 宿主套件 | **记录在案（RPT_host_cmd.md 23:07）= 26 条 25 PASS 1 FAIL**（`cmd_status_polluted_gate`：污染注入 stub 已改无条件污染 pair[1]，**改完未复跑**） |
| 烧录 | **终版（22:01 构建）未烧；板上运行 12:50 修复前固件**（REVIEW_T01-005 §0.5）；硬件统一复测（CR-T01-4 两行判据 + ent[1] 健康 + 哨兵水位 + ESP 入云）挂账（00 指示硬件暂停） |

**对集成的关键含义**：终版烧录前，即使 UART 物理层修通，ESP 仍按 §4.1 丢弃含垃圾条目的整帧（协议正确行为，Agent 02 复核确认不得放宽校验）→ **遥测端到端验证必须排在 STM32 终版重烧之后**。重烧走 SWD，与 ESP 侧状态完全独立，可与模组更换并行。

## 5. Agent 06 复验序列（模组更换后，全部零接触）

工具库 `C:/Users/lt/AppData/Local/Temp/m3_bringup/`（均纯标准库 + pyserial，绕开 pip/mqttx 已知陷阱）：

1. `uptime_probe.py 90` — 会话稳定确认（无 offline 对、uptime 连续、≥2 min 无重启）
2. `mqtt_cmd_test.py 12`（相位门版：retained uptime>30s 才发命令）— **W2 终审**（期望 `result=success` + `applied.interval_ms=5000`）
3. 订阅 event — **W1 正向判据**（`stm32 heartbeat recovered`）
4. `telemetry_watch.py 22` — 终版固件烧录后：遥测 5s 节拍入云、DHT22 实测值、BH1750=2003 降级条目（按 ADR-0007 主路径语义）
5. §3-2/3 传感器实测核对（DATA_SCHEMA §2/§3）→ §3-8 Qt 端到端 → 24h Soak 交接 Agent 05
6. RPT-T06-002 终版集成记录（八步全程 + 双 CR 闭环 + 本报告全部排除链）

## 6. 证据索引（`docs/reports/evidence/RPT-T06-002/`，14 文件）

| 文件 | 证明 |
|---|---|
| `stm32_boot_log_only_selftest_ok.txt` / `stm32_boot_log_repro2.txt` | CR-T01-4 卡点复现（仅 selftest 行） |
| `t01_hang_registers.txt` / `t01_hang_disasm_utx_push.txt` | SWD 取证：IPSR=0+PRIMASK=1 关中断自旋于 utx_push |
| `stm32_two_lines_crt014_retest_pass.txt` | CR-T01-4 修复后两行判据 PASS |
| `esp_boot_crc16_pass_wifi_silent.txt` | §3-5 冻结 CRC 判据 0x4B37 命中 |
| `diag_firmware_wrongip_first_try.txt` / `diag_firmware_tcp_connected_ok.txt` | 诊断固件法锁定 CR-T02-5（含首版自身笔误修正记录） |
| `broker_first_session_events.txt` | 网关首会话事件流（retained online/三事件/LWT） |
| `post_rewire_uart_tap_stm32_tx_frames.txt` | 换线后 STM32 TX 帧流健康（DHT22 实测 21.0°C/53.4%RH） |
| `post_rewire_broker_telemetry_zero.txt` | Broker 侧遥测零帧（BH1750 垃圾条目拦截期） |
| `cmd_downlink_timeout_1006.txt` | 命令下行 `timeout/1006`（ESP 三次转发耗尽） |
| `stm32_rx_counters_zero_after_cmd.txt` | 命令窗口 STM32 RX 计数器全零（W2 零字节实证） |
| `reboot_loop_probe3_charger_swap_unresolved.txt` | 重启循环量化 + 充电器换源排除 |

## 7. 请 Agent 00 关注 / 裁决的事项

1. **Agent 01 复跑确认**：`cmd_status_polluted_gate` stub 修复后的复跑（01 交接文档第一动作）；复跑 PASS → Keil 终版构建 → **终版烧录授权**（现挂账"硬件暂停"；建议与模组更换窗口合并执行，重烧后一次性做完统一硬件复测）。
2. **CR §8 回填提醒**：CR-T01-4 已回填 FIXED_PENDING_HW；**CR-T02-5 的 §8 回填仍待**（上一任 06 交接即挂账）。
3. **E2E 期望值口径**（ADR-0007 主路径）：终版烧录后遥测中 BH1750 应为 `error/2001` 合法条目（CANON 改写），仅门禁路径才会出现 `sensor_corrupt`；集成验证按此口径核对。
4. **模组更换复验窗口**：新 ESP-01S 上电稳定后，我按 §5 序列零接触复验；若重启循环在新模组上复现，则最后嫌疑收敛到底板本体（插座焊点/LDO），将提请硬件备件决策。
5. **H-12/H-13 台账更新建议**：13s 重启循环 episode（20:00-20:22）与本次循环同签名，根因指向模组机械边界（待模组更换复验确认后归档）。

---

*本报告由 Agent 06 维护；终版 RPT-T06-002 交付后本文件转为过程记录。下一行动：等待新模组上电 → §5 复验序列。*
