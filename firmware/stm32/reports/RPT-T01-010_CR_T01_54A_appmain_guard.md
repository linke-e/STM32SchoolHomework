# RPT-T01-010 — CR-T01-54-A 补全：app_main.c 调用点防护（回应 REVIEW_T01-009 §3）

**Owner**: Agent 01（STM32 Firmware Engineer）
**日期**: 2026-12-07
**依据**: `docs/reports/REVIEW_T01-009_crt0154a_regression_guard.md` §3（CR-T01-54-A 保持 OPEN 的剩余一项）
**约束遵守**: 产品代码零修改（md5 基线核对，见 §4）；未重新烧录；Boards 固件保持 Soak 所用版本

---

## 0. 结论（一段版）

REVIEW_T01-009 §3 的判据——"app_main.c 与 command_handler.c 四处调用点，任何一处改回『把 smgr_sample(0) 当数组基址』，宿主套件都必须变红"——**已全数达成并经四轮回退反证实证**。防护为双层：**行为层**（app_main.c 编入 harness 翻译单元，新命令 EGTEL/EGSTA 直驱其静态回调 on_cycle_done/on_status_changed，覆盖两个可达调用点）+ **结构层**（runner 源码扫描 `src_egress_basescan_crt0154a`，按 00 §3 验证的单元素形式规则扫描 app/ 全树，覆盖全部四个调用点——含行为不可达的 APP_Init 启动点）。四轮回退各自命中：回退 1/2 = 行为+扫描双报（27/29）；回退 3 = 扫描单报（28/29，APP_Init 点行为不可达，双层设计的原因）；回退 4 = 三重报（26/29）。恢复后 **29/29 + 32/32 全绿**，产品文件 md5 与任务前逐字一致。

## 1. 防护设计（REVIEW_T01-009 §3 允许的"别的做法"与 00 验证做法的组合）

| 层 | 机制 | 覆盖 |
|---|---|---|
| 行为层 | `harness.c` 以 `#include "../app/app_main.c"` 把产品编排单元编入 harness TU（bh.bat 增 `/Ihost_shims`，宿主专用最小 HAL shim 头满足 app_main.c 的遗迹性 include——其代码路径零 HAL 符号使用）；新命令 **EGTEL**（直驱静态 `on_cycle_done(9,777)`，即目标板采样周期完成路径）与 **EGSTA**（直驱静态 `on_status_changed(888)`，状态变迁路径；`booted=1` 为同 TU 测试缝——APP_Init 因解引用 0x08000000 向量表无法在宿主执行，该标志仅门控发送决策）；runner 判据 **`cmd_appmain_egress_guard_crt0154a`**（断言两帧 slot1=sensor_002/BH1750 且无 sensor_corrupt） | on_cycle_done、on_status_changed 两点，**任意等价写法**（不限于逐字回退） |
| 结构层 | runner 判据 **`src_egress_basescan_crt0154a`**：扫描 `app/` 全树（除拥有存储的 sensor_manager.*），剥注释后要求每个 `smgr_sample(` 出现处的前文必须是 sanctioned 单元素形式 `const sensor_sample_t *x = smgr_sample(...)`——参数位置/数组基址用法即标红并报文件:行号（00 §3 验证的规则原样落地） | **全部四点**，含 APP_Init 启动点 |

stub_target.c 补 app_main.c 链接所需 8 桩（bsp_dbg_init/bsp_uart_init/app_selftest_run/smgr_boot/smgr_start/smgr_service/smgr_on_*），全部 no-op 并注明原因。

**已知残留限制（如实记录）**：形式规则对"先赋值给指针变量、再把该变量当数组基址"的等价错写不敏感（00 规则固有）；该形态在两个行为层覆盖的调用点上仍会被 EGTEL/EGSTA 抓住，APP_Init 点依赖未来重构者遵守形式约定。此限制不构成对 REVIEW §3 判据的偏离（判据=四点逐字回退必须红，已证）。

## 2. 反证记录（四轮，输出全部归档）

| # | 回退点 | 套件结果 | 报警判据 |
|---|---|---|---|
| 1 | app_main.c `on_cycle_done`（遥测） | **27/29，rc=1** | `FAIL cmd_appmain_egress_guard_crt0154a`（EGTEL 腿）+ `FAIL src_egress_basescan_crt0154a app_main.c:39` |
| 2 | app_main.c `on_status_changed`（状态变迁） | **27/29，rc=1** | 同上双腿，扫描报 `app_main.c:61` |
| 3 | app_main.c `APP_Init` 启动帧 | **28/29，rc=1** | 仅 `FAIL src_egress_basescan_crt0154a app_main.c:110`（该点行为不可达——双层设计的分工，结构层兜底） |
| 4 | command_handler.c `get_sensor_status` | **26/29，rc=1** | `FAIL cmd_get_sensor_status` + `FAIL cmd_egress_identity_crt0154a` + 扫描报 `commands\command_handler.c:153` |

恢复后终态：**run_cmd_tests 29/29（rc=0）+ run_vectors 32/32（rc=0）**，两个新判据 PASS。

## 3. 状态用词与流程纪律（§4 备注落实）

本报告起反证结果用词为 **"SIMULATED FAIL（预期结果）"**（替代上轮不合规的 "FAIL-as-designed"）；其余判据用词沿用规定词汇。产品代码零变更经 md5 双向核对（§4），故无需 Keil 重建、无需重烧——板上固件保持 Soak 所用版本不变。

## 4. 产品代码零变更核对

- 任务开始前基线：`app/app_main.c` = `6ce7ae162bfe881e8df694ac1bcaad9d`，`app/commands/command_handler.c` = `7de150e8b9a1085cfeca15cc3aa88051`
- 四轮回退+恢复后终态：**两文件 md5 与基线逐字一致**（`product_md5_baseline.txt` 前后两段）
- 其余产品文件本轮未触碰

## 5. 交付与验证级别

- 报告：本文件；证据：`reports/evidence/RPT-T01-010/`（8 件：四轮回退输出、终态套件/向量输出、首轮全绿输出、md5 基线）
- 宿主套件: **SIMULATED PASS**（29/29，含 `cmd_appmain_egress_guard_crt0154a` + `src_egress_basescan_crt0154a`）
- 向量集: **SIMULATED PASS**（32/32）
- 四轮回退: **SIMULATED FAIL（预期结果）**，输出归档
- 产品代码: **零变更**（md5 核对）；烧录: 未执行（遵守指令）
- **CR-T01-54-A：全项达成，报 00 复核关闭**（M4 复核前期限内）

---
Agent 01, 2026-12-07
