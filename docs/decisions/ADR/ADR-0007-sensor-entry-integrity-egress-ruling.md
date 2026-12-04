# ADR-0007 — 传感器条目出站完整性语义（规范归属裁决）

| 项 | 值 |
|---|---|
| **ADR ID** | ADR-0007 |
| **状态** | Accepted |
| **日期** | 2026-12-03 |
| **提案/裁决** | Agent 00（应 Agent 01 RPT-T01-005 §6.2 提请） |
| **审查记录** | [REVIEW_T01-005](../../reports/REVIEW_T01-005_ruling_sensor_corrupt_and_stack.md) |
| **影响分析** | 本文 §5 即接口影响（无冻结接口变更，无 IMPACT_ANALYSIS 模板强制场景） |

## 1. Context（背景与约束）

M3 实物联调发现（证据 `docs/reports/evidence/RPT-T06-002/post_rewire_uart_tap_stm32_tx_frames.txt`）：STM32 在栈溢出窗口期发出的 TELEMETRY 条目携带 RAM 垃圾（`sensor_id`/`sensor_type` 指针被覆盖），ESP 按 UART §4.1 校验**整帧拒收**，同帧内 DHT22 有效数据一并丢失（遥测零入云）。Agent 01 四层修复（RPT-T01-005）：栈扩容、出站门禁、风暴根除、取证哨兵。其中出站门禁将损坏条目降级为占位条目 `sensor_id="sensor_corrupt", sensor_type="corrupt", status=error, error_code=2001`，并提请 Agent 00 裁决其数据模型语义。

约束：DATA_SCHEMA v1.2.1（ID 正则 `^[a-z0-9_][a-z0-9_-]{0,31}$`、sensor_type 未知值可透传、`unavailable ⇔ 2003`、错误码注册表）；DATABASE_SCHEMA v1.2.0（sensors 复合主键、UPSERT 自动注册语义）；Qt 侧 `TelemetryRepository::insertTelemetry` 对**所有**遥测条目（不分 status）执行 sensors UPSERT 且全仓无删除逻辑（`TelemetryRepository.cpp:126-140` 实证）。

## 2. Problem Statement（问题陈述）

损坏条目（运行期内存覆盖所致）不应导致 ESP 整帧拒收（保帧诉求，已实现）。但占位标识 `sensor_corrupt` 格式合法，会被 DB UPSERT 注册为**独立永久幽灵传感器**（UI 显示"未知类型"+error），而内存破坏是**固件内部瞬态事件**、不是传感器状态——占位入云使一次性固件缺陷在用户数据模型中永久留痕。需裁决：保帧前提下，损坏条目的**带内呈现形态**。

## 3. Proposed Decision（裁决）

1. **主路径 = 规范归属（canonical attribution）**：smgr 层在序列化读取点自检 `ent[i].last`——id/type 必须等于该槽位注册身份（**flash 常量表** `CANON[2]`，不信任可被 RAM 破坏的 `ent[i].drv` 句柄拷贝）；status 枚举合法；(status==ok) ⇔ (error_code==0)；status==unavailable ⇒ error_code==2003（DATA_SCHEMA §3）。任一违规：**就地改写**为 CANON[i] 身份 + `status=error, error_code=2001, error_message="corrupt entry", values 清零`。语义："该传感器本拍样本无效"（真命题，2001 = sensor_read_failed 恰覆盖）。
2. **出站门禁双写覆盖**：`write_tel_sensor` 现有门禁保留；`write_status_sensor`（UART §4.6）**补齐同型门禁**（占位降级）。门禁为最后防线，触发窗口 = 自检修复后、序列化中被击穿。
3. **占位条目语义声明**：`sensor_corrupt/corrupt/2001` 仅许作为最后防线输出。**云端出现该条目 = 出站完整性最后防线被击穿 = 按严重缺陷处理（CR + SWD 取证）**，而非常规运营数据；DB 中可能残留的幽灵行按缺陷清理，不赋予数据模型语义。
4. **固件内部可观测通道 = PA2 调试台**：自检修复/门禁命中输出日志（含槽位）；禁止占用 UART §6.2 五计数器（RX 侧诊断专用）。
5. **栈水位判据（Soak Gate 硬条件）**：F-4 哨兵升级为**全栈填充+扫描**（64 B 粒度只能报警不能量化）；全栈法最坏水位 ≤ 1536 B（2048 × 75%）方可进入 Soak；超限 → 栈常量 2560 B 重测。Cortex-M3 单 MSP，实测水位天然含 ISR 嵌套；ISR 预算专项审查仅在水位逼近判据线时启动。凡触碰 ISR / HAL 错误路径深链的变更，Soak/发布前必须复测水位。

## 4. Alternatives Considered（备选方案）

| 方案 | 裁决 | 理由 |
|---|---|---|
| A. 占位条目为常规输出 | 否决 | DB 幽灵传感器永久驻留；语义错位（固件事件≠传感器状态）；UI"未知类型"噪音 |
| B. 规范归属 + 2001 | **采纳** | 诚实（身份来自不可破坏的 flash 常量）、DB 零污染、复用已注册错误码 |
| C. 丢弃损坏条目（帧内省略） | 否决 | 带内零痕迹；2001 语义本为"样本无效"而设；B 严格优于 C |
| D. 伪装 unavailable/2003 | 否决 | §3 冻结 `unavailable ⇔ 2003 = 未接入`——传感器可能在位且健康，谎报缺席 |
| E. 新增专用事件帧/事件类型上报固件内部事件 | 暂缓 | 需动 UART 帧类型 + ESP + Qt 三层，M3 中期侵入过大；PA2 日志已覆盖观测需求；若未来需要带内固件健康通道，另立 ADR |

## 5. Interface Impact（接口影响）

- **无冻结接口变更**：帧格式、MQTT Topic/JSON、错误码注册表（2001 复用既有语义）、数据库结构（主键/迁移）均不动。
- DATA_SCHEMA §1"未知 sensor_type 可透传"的既有条款继续有效（占位条目据此可通过 ESP 校验）。
- 新增**行为约定**（本 ADR 为权威）：STM32 出站条目完整性自检 + 双写门禁；`sensor_corrupt` 条目的"最后防线"语义。
- UART_PROTOCOL v1.2.1 在 §11（非规范性实现提示）增补该模式，帧格式零变更。

## 6. Compatibility（兼容性）

- 规范归属条目与现有 ESP 校验器、Qt 八步校验、DB UPSERT 完全兼容（均为已注册身份 + 已注册错误码）。
- 历史数据：若占位条目曾在数据库产生幽灵行（联调期），可由用户手动清理（全仓无传感器删除逻辑，属一次性运维操作）。
- schema_version 不变（无字段增删/语义变更）。

## 7. Affected Modules & Owners（受影响模块与 Owner）

| 模块 | 变更 | Owner |
|---|---|---|
| firmware/stm32/app/sensors/sensor_manager.c | 规范归属自检修复 + CANON 表 | Agent 01 |
| firmware/stm32/app/protocol/messages.c | write_status_sensor 门禁 + 死代码清理 | Agent 01 |
| firmware/stm32/host_tests | 用例断言更新 + STATUS 污染新用例 | Agent 01 |
| firmware/stm32/app/app_main.c | F-4 全栈填充升级 | Agent 01 |
| docs/protocol/UART_PROTOCOL.md §11 | 非规范性提示 | Agent 00（已完成） |
| desktop/qt-app、firmware/esp8266 | **无变更** | — |

## 8. Test Plan（测试计划）

1. 宿主（SIMULATED）：更新 `cmd_corrupt_entry_downgraded_m3` 断言为规范归属；新增命令触发 GET_SENSOR_STATUS 的污染条目用例；全量 23+ 用例与 32 向量由 Agent 00 独立复跑。
2. 硬件（HARDWARE）：烧录后 ent[1] 持续健康；全栈填充法水位数值回填 RPT-T01-005 §5；ESP tap/订阅确认 TELEMETRY 入云（协作 Agent 06）。
3. Soak 前以最终固件复测水位（判据 ≤1536 B）。

## 9. Consequences（后果）

- 云端数据模型不再可能被固件内部缺陷污染（除最后防线被击穿的严重缺陷场景）。
- 固件内部可观测性移至 PA2 调试台（本就是 M3 标准观测位）；SWD + 哨兵承担取证。
- Agent 01 获得可执行的 Soak 前置栈判据，方法学教训（静态 callgraph 盲区）记档。

## 10. Revisit Trigger（重新评估触发条件）

- 出现占位条目入云（最后防线被击穿）→ 严重缺陷流程 + 重新评估本裁决。
- 需要带内固件健康上报（如量产运维）→ 另立事件通道 ADR（备选 E 复活）。
- 传感器数量超过 2 / 槽位动态化 → CANON 表与自检逻辑需重审。

## 11. Decision Record（裁决记录）— Agent 00 于 2026-12-03 填写

Accepted。裁决全文见 §3；审查与实证见 REVIEW_T01-005。通知：Agent 01 经用户转发 CR-T01-51/52/53 实施本裁决；Agent 02/03/04/06 无需实现变更，经本 ADR 知悉 `sensor_corrupt` 条目的最后防线语义。
