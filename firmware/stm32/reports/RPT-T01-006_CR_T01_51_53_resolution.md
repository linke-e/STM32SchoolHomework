# RPT-T01-006 — CR-T01-51/52/53 整改闭环（含 00 复跑修复单执行）

**Owner**: Agent 01（STM32 Firmware Engineer）
**日期**: 2026-12-04
**依据**: `docs/reports/REVIEW_T01-005_ruling_sensor_corrupt_and_stack.md` §6 + `docs/decisions/ADR/ADR-0007` + Agent 00 复跑裁决（2026-12-03 深夜）给出的精确修复单
**性质**: 验收后 CR 流交付（T-01 模块 ACCEPTED 状态不变；判据 PASS ≠ 验收状态变更，关闭由 Agent 00 宣告）

---

## 0. 结论（一段版）

00 复跑实锤的缺口（`write_status_sensor` 无门禁、仅存 MS1/MS4 两行 fprintf 桩）已按修复单补齐；全仓 product 代码 10 处 unguarded fprintf 调试桩及 3 处桩专用 `stdio.h` 已清除（`entry_integrity.c` 的 stdio 保留，snprintf 为 PA2 日志功能所必需）。宿主全量复跑 **run_cmd_tests 26/26 PASS**（含转 PASS 的 `cmd_status_polluted_gate`）+ **run_vectors 32/32 PASS**。**Keil 完全 Clean Build 0 Error / 0 Warning**（本次同步完成 uvprojx XML 手术：`entry_integrity.c`、`app_stack_guard.c` 两新文件入工程——此前 HEAD 从未做过 Keil 构建，见 §3.2）。硬件判据 NOT_RUN（烧录授权暂扣中，挂账不变）。

## 1. 00 修复单逐条执行记录

| # | 修复单条目 | 执行结果 |
|---|---|---|
| ① | `write_status_sensor` 套入 `entry_known` + 降级块（同型 `write_tel_sensor`；期望 `sensor_corrupt/corrupt/2001`；values 键不写） | **完成**。`app/protocol/messages.c` `write_status_sensor`：`entry_known(s)==0` 时逐字段覆写局部 `safe`（CR-T01-53 同款无结构体拷贝写法），降级为 `sensor_corrupt`/`corrupt`/`error`/2001/"corrupt entry"，values 清零字段显式写 0；§4.6 出站本身无 values 键，error_code REQUIRED 无条件输出 |
| ② | 删 MS1/MS4 fprintf×2 与 `stdio.h`（若无他用） | **完成并扩大**：全仓 product 树 10 处桩全删 — messages.c×2（MS1/MS4）、app_tx.c×2（TX1/TX2）、command_handler.c×6（CH0/CH1/G2-G5）；桩专用 `#include <stdio.h>` ×3（messages.c / app_tx.c / command_handler.c）全删。`entry_integrity.c` 的 stdio **保留**（snprintf 供日志回调，产品功能，microlib 支持）。删后 `grep -rn "fprintf\|stdio.h" app/` 仅剩 entry_integrity.c 一条合法 include |
| ③ | bh.bat 复跑 run_cmd_tests → 26/26 | **PASS**（§2） |
| ④ | Keil 终版构建 → 本报告 → 00 复核 → 烧录授权 | Keil 构建完成（§3）；本报告即 §4；烧录授权**仍暂扣**，待 00 复核 |

**如实记录**: 上一任 01 交接文档 §2.1 曾记载 "messages.c `write_status_sensor` 补最后防线门禁"，与 00 复跑时实际代码不符（该编辑未完成即被记录为已完成）——本缺口由本次会话补上。此事实已同步 memory（`stm32-agent01-t01-status`）。

## 2. 宿主判据（SIMULATED）

构建入口: `E:\stm32_build_stage\host_build\bh.bat`（GBK 版，exe 时间戳已核对更新至本轮，无"旧 exe 空转"假象）。

| 套件 | 结果 | 与上轮对比 |
|---|---|---|
| run_cmd_tests.py | **total=26 PASS=26 FAIL=0** | 上轮 25/26（`cmd_status_polluted_gate` FAIL）→ 本轮全绿 |
| run_vectors.py | **total=32 PASS=32 FAIL=0**（TV-CRC 8 + 官方向量集 1.2.0 TV-FRAME 24） | 持平全绿 |

**`cmd_status_polluted_gate` 实测帧证据**（runner 解码行，见证据 `cmd_rerun_stdout.txt`）:

```
status frame sensors: [{"sensor_id": "sensor_001", "sensor_type": "DHT22", "status": "ok", "error_code": 0},
 {"sensor_id": "sensor_corrupt", "sensor_type": "corrupt", "status": "error", "error_code": 2001, "error_message": "corrupt entry"}]
PASS cmd_status_polluted_gate
```

污染条目按修复单期望出站（占位标识 `sensor_corrupt`/`corrupt` 满足 DATA_SCHEMA §1，2001，无 values 键）；健康条目正常出站。REVIEW_T01-005 §7 中 00 复跑实锤的"原始垃圾出站（`\u0001...`/`b/134231652`）"签名已消除。

上一轮遗留的 stub 注入修复（`smgr_sample` 无条件污染 `pair[1]` + pair 数组化）经本轮复跑确认方向正确且生效。

## 3. 目标构建（Keil, HARDWARE-ADJACENT — 仅构建，未烧录）

### 3.1 构建结果

- 环境: `E:\keil5\UV4\UV4.exe -j0`，AC5 (MDK-Lite)，STM32F103CB
- 流程: `UV4 -c`（clean）→ `UV4 -b`（build），**完全 Clean Build**
- 结果: **0 Error(s), 0 Warning(s)**，Build Time 7s
- 尺寸（§8.3 三方核对基准）:
  - `Program Size: Code=25840 RO-data=1036 RW-data=124 ZI-data=8140`
  - **Flash = 25840 + 1036 + 124 = 27 000 B ≈ 26.37 KB / 32 KB（MDK-Lite 上限内，余 5.63 KB）**
  - SRAM = RW + ZI = 124 + 8140 = 8 264 B ≈ 8.07 KB / 20 KB
  - 对比上一构建基线 ≈25.9 KB：增量 ≈ +0.5 KB（entry_integrity + app_stack_guard + 出站门禁），符合预期量级
- 日志留档: `reports/evidence/RPT-T01-006/build_log_keil_final.txt`、`clean_log_keil.txt`（同 `MDK-ARM/` 下同名文件）

### 3.2 构建期间发现并修复的工程缺陷（新增事实，须 00 知悉）

首次链接失败 `L6218E: Undefined symbol stack_guard_fill / entry_integrity_check`——**`app_stack_guard.c` 与 `entry_integrity.c` 两个新文件从未被加入 `stm32_iot_node.uvprojx`**（宿主清单有、Keil 工程无；与交接文档 §3.3 记录的 CubeMX 生成器 uvprojx 缺陷一致）。已 XML 手术补入 `Application/User/App` 组（FileType=1，路径 `../app/sensors/entry_integrity.c`、`../app/app_stack_guard.c`），clean→build 后 0/0。

**含义**: 此前对 CR-T01-51/52 代码的任何"目标可构建"推断均无依据（HEAD 从未过 Keil）；本次为首次目标构建验证。

### 3.3 硬件判据 — NOT_RUN

烧录授权仍由 Agent 00 暂扣（板上为修复前固件）。烧后义务不变（交接文档 §4 序列）: Clean Build 记录→`selftest ok`+`app booted` 两行→栈水位 SWD dump（回填 RPT-T01-005 §5，判据 ≤1536 B）→与 06 协作 ESP tap 确认。

## 4. REVIEW_T01-005 §6 关闭条件对照

| CR | 条目 | 状态 |
|---|---|---|
| CR-T01-51 | 1. smgr 规范归属自检（CANON flash 常量表） | ✅ 代码在位（上轮），`cmd_integrity_canonical_m3` PASS 持平 |
| | 2. `write_status_sensor` 出站门禁 | ✅ **本轮补齐**（§1①） |
| | 3. PA2 日志含槽位 | ✅ 在位（`entry_integrity.c` snprintf→`smgr_log`→`bsp_dbg_line`；不触 §6.2 五计数器） |
| | 4. 测试同步（downgraded 断言改规范归属 + STATUS 污染用例） | ✅ 在位，本轮 26/26 实证 |
| | 5. 宿主全量复跑 + 目标重建烧录 | 宿主 ✅ 26/26 + 32/32；目标构建 ✅ 0/0；**烧录 = NOT_RUN（授权暂扣）** |
| CR-T01-52 | 全栈填充+扫描；水位回填 | 代码+宿主语义用例 ✅（`cmd_stackguard_semantics` PASS）；**真机水位数值 = PENDING（Soak 前，ADR-0007 §5.1）** |
| CR-T01-53 | `write_tel_sensor` 死代码清理 | ✅ 完成（上轮），本轮门禁写法沿用同款逐字段覆写 |

**待 00 独立复跑**后可关闭 CR-T01-51/53；CR-T01-52 留水位数值回填义务；硬件判据统一在烧录窗口恢复后复测。

## 5. 证据清单

| 文件 | 内容 |
|---|---|
| `reports/evidence/RPT-T01-006/cmd_rerun_stdout.txt` | run_cmd_tests 26/26 全输出（含 polluted_gate 解码行） |
| `reports/evidence/RPT-T01-006/cmd_rerun_stderr.txt` | stderr 侧（STUB 注入轨迹） |
| `reports/evidence/RPT-T01-006/vec_rerun_stdout.txt` | run_vectors 32/32 全输出 |
| `reports/evidence/RPT-T01-006/build_log_keil_final.txt` | Keil Clean Build 0/0 日志（含尺寸行） |
| `reports/evidence/RPT-T01-006/clean_log_keil.txt` | clean 步骤日志 |
| 改动文件 | `app/protocol/messages.c`（门禁+去桩）、`app/app_tx.c`（去桩）、`app/commands/command_handler.c`（去桩）、`MDK-ARM/stm32_iot_node.uvprojx`（XML 手术×2 文件） |

## 6. 验证级别声明（词汇纪律）

- 宿主判据: **SIMULATED / PASS**（26/26 + 32/32，Agent 01 本机复跑；待 00 独立复跑确认）
- 目标构建: **PASS（0E/0W，尺寸已记录）**——仅构建，无目标执行
- 硬件判据: **NOT_RUN**（烧录授权暂扣中）
- 验收状态: T-01 维持 ACCEPTED；本 CR 流关闭由 Agent 00 宣告

---
Agent 01, 2026-12-04
