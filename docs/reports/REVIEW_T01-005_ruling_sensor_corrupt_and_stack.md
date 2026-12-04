# REVIEW_T01-005 — 缺席传感器垃圾条目整改审查与两项裁决

| 项 | 值 |
|---|---|
| **Review ID** | REVIEW_T01-005 |
| **审查对象** | `firmware/stm32/reports/RPT-T01-005_absent_sensor_and_stack.md`（Agent 01，2026-12-03） |
| **审查者** | Agent 00 |
| **日期** | 2026-12-03 |
| **性质** | 验收后缺陷修复审查（CR-T01-4 同族新缺陷 + 栈溢出根因）+ 两项架构裁决 |
| **结论** | 修复方向与实现**判据 PASS（宿主）**；①② 两项裁决见 §4/§5；**CR-T01-51/52/53** 整改后闭环；硬件判据 NOT_RUN |

---

## 0. 结论摘要

1. RPT-T01-005 的四层修复（栈 2048 B / 出站门禁 / 风暴根除 / 取证哨兵）方向正确、实现与报告相符；宿主判据经 Agent 00 **源码级重建独立复跑 23/23 + 32/32 PASS**（证据 §7）。
2. **裁决①（Agent 01 问：sensor_corrupt 占位条目保帧 or 弃帧）**：**保帧维持，但占位条目降格为最后防线**——主路径改为**规范归属**（canonical attribution：损坏条目改写为其槽位注册身份 + `error/2001`）。占位 ID 入云会经 `TelemetryRepository::insertTelemetry` 的 sensors UPSERT（`TelemetryRepository.cpp:126-140`，全仓**无** `DELETE FROM sensors`）注册为**永久幽灵传感器**，故不得作为常规输出。详见 §4 与 [ADR-0007](../decisions/ADR/ADR-0007-sensor-entry-integrity-egress-ruling.md)。
3. **裁决②（栈水位/ISR 预算）**：采纳并落地为可执行判据——F-4 哨兵 64 B **升级为全栈填充+扫描**（64 B 粒度无法承担量化义务，§5.2）；Soak 门判据 = 全栈法最坏水位 ≤ 1536 B（2048 × 75%）；ISR 专项审查仅在水位逼近时启动（Cortex-M3 单栈，实测水位天然含 ISR 嵌套）。
4. **新发现缺陷（本轮审查产出）**：出站门禁**只覆盖 TELEMETRY 路径**，`write_status_sensor`（§4.6 SENSOR_STATUS）无门禁——STATUS 有两个入口（周期变迁检测 `app_main.c:56-66`；命令触发 `GET_SENSOR_STATUS` `app_main.c:108-118`，任意时刻读 `ent[].last`），被砸条目**现状即可泄漏**至 STATUS 帧 → ESP §4.1 整帧拒收 → Qt 状态更新丢失 + ESP 校验计数污染。→ **CR-T01-51（必须修）**。
5. 硬件状态澄清：当前板上的固件是 **12:50/12:53 烧录的修复前版本**（`flash_log_m3*.txt`；对应 12:50 构建 Code=24220/ZI=7624）；22:01 终版（Code=24800/ZI=8140，0E/0W，与报告 §5 相符）**尚未上机**。与报告"烧录 PENDING→进行中"一致，但复测序列需知悉。

## 1. 审查范围与方法

- 精读 diff（`git diff HEAD`：startup/.ioc/app_main/uart_txq/messages/bh1750/sensor_manager + host_tests）与相关全文（`messages.c`、`sensor_manager.c`、`bh1750.c`、`sensor.h`、`bsp_i2c.c`、`app_main.c` 关键段）。
- 权威文档核对：DATA_SCHEMA v1.2.1 §1/§2/§3/§5（ID 正则、类型透传、状态语义、错误码）、UART_PROTOCOL v1.2 §4.6、DATABASE_SCHEMA（迁移 001）、Qt 侧 `TelemetryRepository.cpp` / `DeviceRepository.cpp`、ESP 侧 `payload_codec.cpp` 校验器。
- 独立复跑：**源码级重建 harness.exe**（MSVC 14.52.36725，仓库外构建）→ `run_cmd_tests.py` 23/23 + `run_vectors.py` 32/32。
- 所有权核查：Agent 01 本轮改动全部位于 `firmware/stm32/**`（.ioc 仅 `StackSize` 一键）；ESP 侧改动（mqtt_manager 等）属 Agent 02 CR-T02-5 交付线、deploy/integration 属 Agent 06，不在本审查范围（CR-T02-5 的正式审查待用户转发 RPT-T02-004）。

## 2. 独立复跑（SIMULATED）— PASS

| 套件 | 结果 | 说明 |
|---|---|---|
| run_cmd_tests.py | **23/23 PASS** | 含新用例 `cmd_corrupt_entry_downgraded_m3`（TELDIRTY 污染条目 → 占位降级 → 整帧过产品 decoder） |
| run_vectors.py | **32/32 PASS** | TV-CRC 8 + TV-FRAME 24 无回归 |

- 重建方式：`cl /utf-8 /W4`，源清单与 host_tests 现存 .obj 对应；构建与运行日志归档 `docs/reports/evidence/REVIEW_T01-005/`。
- **验证级别声明**：宿主判据 = 独立复跑 PASS；目标构建 = 采信 `build_log.txt`（22:01，0E/0W，尺寸与报告 §5 逐字吻合）+ 独立源码精读；**硬件判据 = NOT_RUN**（待烧录复测，§6 关闭条件）。

## 3. F-1..F-4 逐项核实

| # | 层 | 核实结果 |
|---|---|---|
| F-1 | 栈 1536→2048 B | ✅ `startup_stm32f103xb.s`（0x600→0x800）与 `.ioc`（`ProjectManager.StackSize=0x800`）同步；RAM 静态 8 264/20 480 B（40%）余量充足 |
| F-2a | smgr poll 前预置合法默认条目 | ✅ `sensor_manager.c:132-147`；另核实 `smgr_boot()` 对 `ent[].last` 的初始预填同样合法（缺席自启动路径覆盖） |
| F-2b | messages.c 出站门禁 | ✅ TELEMETRY 路径有效（`entry_known` + 占位降级）；**但仅此一路**——§4.6 STATUS 路径无门禁（→ CR-T01-51）；门禁内存在死代码（→ CR-T01-53） |
| F-3 | BH1750 降级+低频重探 | ✅ 连续 3 败 `present=0`；已核实 `bsp_i2c_write_cmd`/`device_ready` **不内嵌 abort**（`bsp_i2c.c:30-35`），重探失败不触发 DeInit/Init 深链——风暴根除成立；每 60 周期一次重探成本可忽略 |
| F-4 | 栈底 64 B 0xA5 哨兵 | ✅ 实现正确（栈顶取向量表第 0 项，不依赖符号导出）；**但 64 B 粒度只能回答"是否越过最后 64 B"**（未越过 ⇒ ≤1984 B，仍高于 1.5 KB 判据线；越过 ⇒ 深度不可知）——不能承担"量化历史最深栈"义务（→ CR-T01-52，§5.2） |

补充核实：ESP 边界对占位条目**可透传**（`payload_codec.cpp`：sensor_id 正则强制、未知 sensor_type 仅告警——与 DATA_SCHEMA §1 一致），故现行占位实现可被 ESP 接受；规范归属 ID 更无障碍。

## 4. 裁决①：sensor_corrupt 条目语义（正式裁决 = ADR-0007）

**裁决：保帧维持；主路径 = 规范归属（canonical attribution + error/2001）；占位条目降格为最后防线；弃帧否决。**

| 方案 | 裁决 | 理由 |
|---|---|---|
| A. 占位条目入云（现状） | **否决为主路径** | ① DB 污染实证：`insertTelemetry` 对**所有**条目不分 status 执行 sensors UPSERT（`ON CONFLICT ... DO UPDATE SET sensor_type=excluded`），且全仓无 `DELETE FROM sensors` → 幽灵行**永久驻留**，UI 按"未知类型"展示；② 语义错位：内存破坏是**固件内部事件**，不是传感器状态，数据模型里没有它的位置；③ 一次性瞬态缺陷 → 用户数据模型永久垃圾 |
| B. 规范归属（**采纳**） | ✅ 主路径 | 槽位身份来自 flash 常量（不可被 RAM 破坏），"sensor_002 本拍样本无效"为真命题；`2001 = sensor_read_failed（读取失败或值无效）`恰好覆盖该语义（DATA_SCHEMA §5/§3）；DB 零污染（sensor_002 行已注册，UPSERT no-op）；UI 显示该传感器 error——真实且可操作 |
| C. 弃帧/丢条目 | **否决** | 带内零痕迹（仅 PA2 可见）；2001/error 语义本为"样本无效"而设；B 严格优于 C |
| 占位条目 | ✅ 保留为**最后防线** | 触发窗口 = smgr 修复后、序列化中被击穿（微窗口）。语义声明：**云端出现 `sensor_corrupt` 条目 = 出站完整性最后防线被击穿 = 按严重缺陷处理（CR + SWD 取证），而非常规运营数据** |

配套义务（并入 CR-T01-51）：PA2 调试台为固件内部可观测通道——修复/门禁命中输出日志（含槽位）；**不得**占用 UART §6.2 五计数器（那是 RX 侧诊断，语义不容混用）。

## 5. 裁决②：栈水位与 ISR 预算（Soak 前置判据）

### 5.1 判据（Soak Gate 硬条件）
- 全栈法实测最坏水位 **≤ 1536 B**（= 2048 × 75%）；超限 → 栈常量升至 2560 B（RAM 静态 +512 B 后仍 <44%，充裕）→ 重建重测。
- 方法：全栈填充 + 扫描（见 5.2），在**最恶劣工作负载**下测（含缺席风暴注入、命令并发、Soak 全程结束时刻）。
- 时机：本次烧录复测即可先测一版；**Soak 前以最终固件复测一次**。

### 5.2 F-4 升级（→ CR-T01-52）
64 B 哨兵是"越界报警器"，不是"量尺"：未越过 ⇒ 仅证明 ≤1984 B（高于 1.5 KB 判据线，无法闭环）；越过 ⇒ 深度不可知。升级为 **boot 对整个栈区涂 0xA5 + 复测后扫描最高保留地址**（成本 ≈0，多涂 2 KB），64 B 快检可保留亦可移除。

### 5.3 ISR 预算说明
Cortex-M3 无独立 ISR 栈，ISR 与主循环共用 MSP——全栈法水位**天然包含 ISR 嵌套峰值**。因此：
- "ISR 嵌套预算专项审查"**仅在实测水位逼近 1536 B 判据线时启动**，日常由实测水位覆盖；
- 方法学教训（`--callgraph` 静态预估漏 HAL 中断链 + abort 深链叠加——本轮实证）成立并记档：**此后凡触碰 ISR / HAL 错误路径深链的变更，Soak/发布前必须复测水位**。

## 6. 整改清单与关闭条件

### CR-T01-51（必须，随 ADR-0007 实施）——Owner: Agent 01
1. smgr 层规范归属自检修复：`ent[i].last` 校验（id/type == CANON[i]、status ∈ {ok,error,unavailable}、(status==ok) ⇔ (error_code==0)、unavailable ⇒ 2003），违规就地改写为 CANON[i] + error/2001/"corrupt entry" + values 清零。**CANON 必须是 flash 常量表**（`static const sensor_driver_t *const []` 文件域，不信任可被砸的 `ent[i].drv` 拷贝）。
2. `write_status_sensor` 补出站门禁（占位降级，与 write_tel_sensor 同型）。
3. 修复/门禁命中 → PA2 日志（含槽位）。
4. 测试同步：`cmd_corrupt_entry_downgraded_m3` 断言改为规范归属（sensor_002/BH1750/error/2001）；**新增 STATUS 路径污染用例**（命令触发 GET_SENSOR_STATUS 时注入污染条目）。
5. 宿主全量复跑 + 目标重建烧录。
**关闭条件**：1–5 完成 + Agent 00 独立复跑 PASS。

### CR-T01-52（Soak 前必须）——Owner: Agent 01
F-4 哨兵升级为全栈填充+扫描；水位数值回填 RPT-T01-005 §5 并报 Agent 00 归档。

### CR-T01-53（随手）——Owner: Agent 01
`write_tel_sensor` 门禁内死代码清理（`safe.id/type` 双重赋值；`safe = *s` 整结构体拷贝实无必要——全部字段均被覆写）。

### 交付闭环条件（RPT-T01-005 整体）
1. CR-T01-51/52 修复 + 独立复跑 PASS；
2. 硬件复测（HARDWARE）：CR-T01-4 判据（`selftest ok` + `app booted` 两行）+ ent[1] 持续健康 + 全栈水位数值 + ESP 侧 tap/订阅确认 TELEMETRY 不再被拒、DHT22 入云（协作：Agent 06）；
3. CR-T01-4 / CR-T01-51 复测数据回填后，由 Agent 00 宣告关闭。
**T-01 模块验收状态不变**（M1 范围 ACCEPTED 维持）；本交付按验收后 CR 流管理，判据 PASS ≠ 验收状态变更。

## 7. 证据归档

| 文件 | 内容 |
|---|---|
| `docs/reports/evidence/REVIEW_T01-005/cmd_rerun.md` | 独立重建 harness 后 run_cmd_tests 23/23 |
| `docs/reports/evidence/REVIEW_T01-005/vec_rerun.md` | 独立重建 harness 后 run_vectors 32/32 |
| `docs/reports/evidence/REVIEW_T01-005/build_log.txt` | Agent 00 独立构建日志（MSVC 14.52，警告清单含 GBK 转码噪声） |
| `docs/reports/evidence/REVIEW_T01-005/cmd_rerun_stdout.txt` | 运行期详细输出（含 TELDIRTY 解码行） |

## 8. 观察与风险记录（不构成 CR）

1. **恢复周期首拍噪声**：BH1750 重探成功当拍 `bs=BS_IDLE` 未启动测量 → 该拍以 error/2001 "sampling cycle timeout" 呈现一拍，下一拍起正常——诚实但略噪，接受。
2. **未注册 error_code 透传盲区**：DATA_SCHEMA §5 规定未注册码"可记录但不得改变枚举判定"——partial-smash（id/type 完好、status/code 被砸）现状会以未注册码透传入云；CR-T01-51 的 status/code 形状检查闭合此盲区。
3. **烧录版本核验纪律**：本轮 flash_log 仅 12:50/12:53 两笔（修复前版本）；后续每轮烧录必须在日志中可对应当日最终构建（尺寸三方核对：报告/build_log/烧录时间戳）。
4. **仓库卫生（用户自理）**：`firmware/esp8266/nul`、`ok` 为命令误重定向产物；`*.rar`/`ESP8266_TESTER.pdf`/`CH340N.md`/`接线图.png` 为用户手动放入的硬件资料，提交前自行决定去留。

## 9. 审查者更正与自我声明

- 本轮无探针误读。初读 diff 时曾疑 F-3"重探失败仍触发 abort 深链"，经 `bsp_i2c.c` 核实 `write_cmd` 不内嵌 abort，疑点撤销（§3 F-3 行）。
- RPT-T01-005 §3-F-2b 所称"2001"与代码一致（`SENSOR_ERR_READ_FAILED=2001`，`sensor.h:22`）；报告 §1.1 "error_code=0x08003664 = Flash 字符串地址" 与 map 事实相符，予以确认。

## 10. 闭环裁决（2026-12-04 增补）

**审查对象**：RPT-T01-006（Agent 01，CR-T01-51/53 整改 + CR-T01-52 代码面）。

**00 独立复跑**（源码级重建，证据 `evidence/REVIEW_T01-005/cmd_rerun_r2.md` / `vec_rerun_r2.md`）：

- 宿主 **26/26 + 向量 32/32 PASS**（含 `cmd_status_polluted_gate` 转绿：污染条目经 STATUS 门禁降级为 `sensor_corrupt/corrupt/2001` 合法占位，同帧 sensor_001 完好——与 ADR-0007 最后防线语义一致）；
- `write_status_sensor` 门禁按修复单落地（逐字段覆写、无 values 键、与 write_tel_sensor 同型）；CR-T01-53 死代码同款清理；
- **fprintf 调试桩残留独立 grep 零命中**（product 树仅剩 entry_integrity.c 的 snprintf=合法产品功能）；
- uvprojx XML 手术核实（entry_integrity.c / app_stack_guard.c 两组入工程，grep 4 处命中）；
- Keil 终版构建独立核对 `MDK-ARM/build_log_final.txt`：**0 Error / 0 Warning，Code=25840 RO=1036 RW=124 ZI=8140 → Flash 27 000 B ≈26.37 KB <32 KB，SRAM 8 264/20 480 B**，与报告 §3.1 三方吻合。报告 §3.2「此前 HEAD 从未过 Keil 构建」为重要诚实披露：CR-T01-51/52 的目标可构建性本轮首次成立。

**裁决**：

1. **CR-T01-51 关闭；CR-T01-53 关闭**。
2. **CR-T01-52 留置**：义务 = 真机全栈水位数值回填 RPT-T01-005 §5（判据 ≤1536 B，ADR-0007 §5.1，Soak 前置）。
3. **烧录授权：准予**（解除暂扣）。授权对象 = `build_log_final.txt` 对应终版构建（烧录版本纪律：报告/构建日志/烧录时间戳三方核对）。烧后统一硬件复测义务：
   - ① CR-T01-4 两行判据（`selftest ok` + `app booted`）；
   - ② SWD：ent[1] 持续健康（BH1750 缺席时 unavailable/2003，无垃圾窗口帧）；
   - ③ 全栈水位 dump 回填（关闭 CR-T01-52 的数据来源）；
   - ④ ESP tap/订阅确认遥测入云 —— **顺延**（新 ESP-01S 未到），并入 Agent 06 §5 复验序列。
   - ①②③ **无需 ESP 模组**（SWD + PA2 调试台独立可用），现在即可执行。
4. T-01 验收状态不变（M1 范围 ACCEPTED 维持）；RPT-T01-005/006 随硬件复测闭环归档。

— Agent 00，2026-12-03（首轮审查）；§10 闭环裁决 2026-12-04
