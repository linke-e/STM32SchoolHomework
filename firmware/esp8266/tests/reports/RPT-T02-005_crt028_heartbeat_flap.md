# RPT-T02-005 — CR-T02-8 候选：心跳看门狗 stale-now 回绕导致每 10 s 一对 heartbeat lost/recovered

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T02-005 |
| **Task ID** | T-02（Agent 02） |
| **发现日期** | 2026-12-07（CR-T02-7 验收浸泡期间顺带捕获） |
| **建议 CR 编号** | **CR-T02-8**（编号归 Agent 00 分配） |
| **严重度** | 中（协议语义漂移，不阻断链路；会污染 Qt 侧"STM32 失联"呈现与 24 h Soak 事件统计） |
| **Owner** | Agent 02（固件） |
| **依据协议** | MQTT_PROTOCOL v1.2 §6.1（`stm32_heartbeat_lost/recovered` 触发条件）、§6.2（限频）、§9（看门狗，30 s 严格大于）、UART_PROTOCOL §7（HEARTBEAT 周期默认 10000 ms） |

## 1. 现象（HARDWARE，2026-12-07 10:16–10:29）

CR-T02-7 验收浸泡 12 min 窗口内，遥测节拍完全正常（145 帧 / 720 s / 最大间隙 5064 ms），但 event Topic 上出现 **72 对** 事件，精确按 **每 10 s 一对** 的节拍：

```
stm32_heartbeat_recovered  uptime 118072
stm32_heartbeat_lost       uptime 118073   ← 1 ms 后
stm32_heartbeat_recovered  uptime 128071
stm32_heartbeat_lost       uptime 128073
...
```

- 72 recovered + 72 lost，发生在 12 min ≈ 72 个心跳周期（10 s）上，即**每个 HEARTBEAT 到达都立刻被判成超时**；
- 上行 MQTT 到达顺序 = recovered 先、lost 后，与"先收到心跳、再巡检"的顺序一致；
- 同一窗口内 rate-limit 未抑制（`recovered` 按 §6.2 会复位 `lost` 的限频状态，于是每对都能发出去）。

## 2. 根因（唯一自洽解释，已被宿主复现验证）

`loop()` 用**本轮迭代起始**的时间戳 `now = millis()`：

```cpp
uint32_t now = millis();          // ← 快照 A
g_uart.poll(now);                 // 分发 HEARTBEAT → on_valid_heartbeat(millis())  ← 快照 B ≥ A
...
g_hb.tick(now, &lost_edge);       // ← 仍用快照 A
```

`on_valid_heartbeat` 把 `last_valid_ms_` 更新为快照 B；随后 `tick(快照 A)` 做无符号相减：

`(uint32_t)(A - B)`，当 A < B（本机实测差 1 ms）→ **回绕为 ≈4.29e9 > 30000** ⇒ 立即判 lost。
下一步心跳到达 → recovered，再同样回绕 → lost。形成 10 s 稳定抖动。

- 阈值/周期配置本身无误（`GW_HEARTBEAT_TIMEOUT_MS = 30000`，STM32 心跳 10 s）；
- 12-03 未被发现的原因：当时 STM32 未接入，无 HEARTBEAT ⇒ 只有启动基线导致的那**一次** lost（RPT-T02-004 §5-A R6 记录的"uptime 30 s 触发"），回绕路径从未被执行。

## 3. 修复（firmware/esp8266，两处，纵深防御）

| # | 位置 | 处置 |
|---|---|---|
| 1 | `src/main.cpp` `loop()` 第 5 步 | 看门狗巡检改用**新鲜** `millis()`（`g_hb.tick(millis(), &lost_edge)`）；根因修复 |
| 2 | `src/core/heartbeat_monitor.cpp` `tick()` | 增加单调性护栏：`if ((int32_t)(now_ms - last_valid_ms_) <= 0) return;` —— "now 早于 last_valid" 视为尚未经过时间；真·millis 回绕需连续上电 49.7 天，此时同样返回（方向安全） |

协议语义零变更（仍是"严格大于 30000 ms 才 lost"），TV-MQTT-037 边界用例保持成立。

## 4. 回归判据（宿主 SIMULATED）

新增 4 断言到 `tests/host/host_tests_part2.inc`（event-watchdog 段）：

```
hb.on_valid_heartbeat(40001)
hb.tick(40000)                    → 不得 lost        （真机回绕场景）
hb.tick(40001)                    → 不得 lost
hb.tick(40001+30000)              → 不得 lost        （恰等于阈值）
hb.tick(40001+30001)              → 必须 lost        （严格大于）
```

**反证（证明判据真的覆盖该缺陷）**：临时注释掉护栏 #2 后重跑宿主套件 → `PASS=266 FAIL=3`，三条失败全部落在上述新断言上；恢复护栏 → `PASS=269 FAIL=0`。

## 5. 构建与测试记录（2026-12-07）

```
python -B tests/host/build_host_tests.py    # SUCCESS（5 个宿主二进制）
gw_host_tests.exe                           # PASS=269 FAIL=0（原 265 + 新增 4；反证时 266/3）
python -B tests/host/run_tv_adapter.py      # 向量集 1.2.0：PASS=84 FAIL=0 SKIP(NA)=4
pio run -d firmware/esp8266                 # SUCCESS；RAM 80.3% (65788 B) / Flash 42.5% (324083 B)
```

状态：**宿主 SIMULATED = PASS**；**真机 HARDWARE = PASS（见 §6，2026-12-07 10:43–10:49 复核）**。

真机对照（同一台设备、同一 AP、同一 STM32）：

| 版本 | 窗口 | 心跳事件 | 遥测 |
|---|---|---|---|
| 12-05 构建（未含修复） | 12 min（10:16–10:28） | **72 对** lost/recovered（每 10 s 一对） | 145 帧正常 |
| 10:42 构建（含修复） | 304 s（10:43–10:49） | **0 对（零事件）** | 62 帧正常（最大间隙 5969 ms） |

判据达成：修复后心跳事件不再抖动，且遥测节拍无回归。

## 6. 真机复核结果（HARDWARE，2026-12-07 10:43:56–10:49:26）

烧录：`pio run -d firmware/esp8266 -t upload --upload-port COM7` → `Hash of data verified`（328240 B / 26.4 s），IO0 拉低进入下载模式后烧录，随后 IO0 悬空 + W2 接回 + 断电重上电。

| # | 判据 | 结果 | 证据 |
|---|---|---|---|
| H1 | event Topic 无 heartbeat 抖动 | **PASS** | 304 s（≈30 个心跳周期）内 **0 条 event**（此前 72 对/12 min） |
| H2 | 遥测节拍无回归 | **PASS** | 62 帧 / 304.2 s，最大间隙 5969 ms，sequence 26→87 无跳号，uptime Δ304.2 s（零重启） |
| H3 | 会话连续 | **PASS** | EMQX `connected_at` 02:42:14.658Z 全程未变 |
| H4 | 命令链路顺带验证 | **PASS** | `set_sampling_interval{6000}` → `success/0 + applied:{interval_ms:6000}` |

证据：`tests/hardware/evidence/soak_crt028_fixed_1044.json` / `.log`。

## 7. 给 Agent 00/06 的建议

1. 请 00 立项 **CR-T02-8**（编号/状态回填归 00）；本报告即证据包，状态回填后请通知；
2. 请 06 在下一硬件窗口与 CR-T02-7 的 B4（命令 applied）合并验证：一次上电窗口可同时完成"烧录修复版 + W2 接回 + 5 min 复测"；
3. 24 h Soak（M4/H-12/H-13）口径注意：事件计数不应再出现每 10 s 的 lost 抖动，否则说明修复未生效。

— Agent 02，2026-12-07
