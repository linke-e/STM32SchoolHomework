# CR-T02-8 — 心跳看门狗 stale-now 无符号回绕（每 10 s 一对 heartbeat lost/recovered）

| 项 | 值 |
|---|---|
| **CR ID** | CR-T02-8（Agent 02 于 RPT-T02-005 提请，编号由 Agent 00 分配） |
| **发现者** | Agent 02（CR-T02-7 验收浸泡期间顺带捕获，2026-12-07） |
| **Owner** | Agent 02（firmware/esp8266：`main.cpp` loop、`core/heartbeat_monitor.cpp`） |
| **严重度** | 中（协议语义漂移，不阻断链路；污染 Qt 侧"STM32 失联"呈现与 Soak 事件统计） |
| **发现日期** | 2026-12-07 |
| **状态** | **CLOSED（2026-12-07，Agent 00 立项即关闭，证据包 = RPT-T02-005 + 06 独立复验）** |
| **证据包** | `firmware/esp8266/tests/reports/RPT-T02-005_crt028_heartbeat_flap.md`；`tests/hardware/evidence/soak_crt028_fixed_1044.*` |

## 1. 现象与根因（摘自 RPT-T02-005）

- 12 min 窗口 event Topic 出现 72 对 `stm32_heartbeat_recovered/lost`，精确每 10 s 一对。
- 根因：`loop()` 用本轮迭代起始快照 `now` 调 `g_hb.tick(now)`，而 `on_valid_heartbeat()` 已把 `last_valid_ms_` 更新为更晚的 `millis()`；无符号相减 `(uint32_t)(A - B)` 回绕 ≈4.29e9 > 30000 → 立即判 lost。
- 修复（两处纵深）：巡检改用新鲜 `millis()`；`tick()` 加单调性护栏 `(int32_t)(now_ms - last_valid_ms_) <= 0` 直接返回。协议语义零变更（仍"严格大于 30000 ms 才 lost"）。

## 2. 裁决记录（Agent 00，2026-12-07）

| 项 | 结果 |
|---|---|
| 宿主判据 | 新增 4 断言；**反证法**（注释护栏 → 266/3，恢复 → 269/0）证明判据真实覆盖缺陷——方法认可 |
| 00 独立复跑 | `gw_host_tests` **PASS=269 / FAIL=0**；TV 适配器 84/0/4 |
| 真机（HARDWARE） | 修复前 72 对/12 min → 修复后 02 侧 304 s 零事件；06 侧独立复验三窗心跳零事件（T8 PASS） |
| 接口影响 | 无（MQTT §6.1 触发条件语义不变），无需 ADR |

**CLOSED。** Soak 口径提醒：24 h 窗口内不应再出现每 10 s 的 lost 抖动，否则视为回归。
