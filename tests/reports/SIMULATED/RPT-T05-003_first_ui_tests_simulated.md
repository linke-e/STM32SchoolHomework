# RPT-T05-003 — 首批 UI 测试独立复跑报告（T-04 M2 交付复核，SIMULATED）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T05-003 |
| **Task ID** | T-05（Agent 05 独立测试义务：RPT-T04-001 §验收声明 "Agent 05（UI 测试独立复跑）"） |
| **Reviewer 关系** | Agent 05 独立验证，不以实现者自测替代（AGENT_ROLES 审查关系） |
| **复跑对象** | Agent 04 M2 交付（business 9 单元 + presentation 6 页面 + 4 个 UI 测试目标） |
| **复跑日期** | 2026-11-29 |
| **基线** | v1.2.x 契约族 + API_USAGE 0.3.1（§1 配方 A） |
| **模式** | **SIMULATED**（无硬件、无真实 Broker） |
| **状态词汇** | 仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE |

## 1. 结论

| 项 | 结果 |
|---|---|
| 独立全新构建（build-a05，不触碰 Agent 04 的 build/） | **PASS**：92 目标，**0 错误 0 告警**（与告警基线一致），configure 11.8 s + build 118.6 s |
| ctest 全量（11 目标） | **PASS（exit=0，13.6 s）**：10 个 Qt Test 块 **93 passed / 0 failed** + harness_tvdb_product PASS |
| ——其中 UI 四目标（Agent 04 新增） | **PASS 35 用例 / 0 失败**（Commands 10 / Telemetry 8 / History 9 / PresentationWidgets 8） |
| ——其中基础设施 6 目标（回归） | **PASS 58 用例 / 0 失败**（无回归） |
| ——产品桥 harness_tvdb_product（Agent 03 义务闭环） | **PASS：TV-DB 19/19（impl=product，向量集 1.2.0）** |
| TV-CRC-001 验签锚定 | PASS（TestProtocolValidation 18 用例含协议校验子集） |

**总体：Agent 04 交付的首批 UI 测试在我方独立环境下完整复现（0 错 0 告警 + 11/11 + 93/0）；未发现任何与交付报告不一致之处。** 本报告不自行宣布验收——T-04 的 ACCEPTED 标记权在 Agent 00。

## 2. 复现方法（独立证据）

```bash
# 运行器：tests/scripts/run_ui_tests_a05.py（Agent 05 所有权；API_USAGE §1 配方 A 对齐）
python -I -B tests/scripts/run_ui_tests_a05.py all
# 配方要点：vcvars64 + cd 后相对路径（坑位①）、显式 cl（②）、
# 全新 build-a05（坑位⑦规避；不触发 regen）、Qt6 bin PATH 前置
```

独立环境证据（日志：`tests/reports/latest/ui_verify_logs/`）：
- `a05_configure.log`（11.8 s，exit 0）
- `a05_build.log`（118.6 s，exit 0；regex 扫描 error C*/LNK*/FAILED = 0，warning C*/LNK* = 0）
- `a05_ctest.log`（--output-on-failure，11/11 Passed，13.6 s）
- `a05_ctest_verbose.log`（-V 逐用例：93 passed / 0 failed，明细见 §3）

与 Agent 04 报告数字对照：其配方 A 结果为 92 目标 0 错 0 告警 + ctest 11/11——**逐项一致**。

## 3. 逐目标明细（来自 a05_ctest_verbose.log 的 Qt Test Totals）

| ctest 目标 | Qt 块 | passed | failed | 耗时 | 归属 |
|---|---|---:|---:|---:|---|
| tst_migration | TestMigration | 8 | 0 | 188 ms | Agent 03（回归） |
| tst_repository | TestRepository | 16 | 0 | 1.3 s | Agent 03（回归） |
| tst_protocol_validation | TestProtocolValidation | 18 | 0 | 32 ms | Agent 03（回归） |
| tst_command_flow | TestCommandFlow | 9 | 0 | 226 ms | Agent 03（回归） |
| tst_queryplans | TestQueryPlans | 4 | 0 | 4.6 s | Agent 03（回归） |
| tst_wal_recovery | TestWalRecovery | 3 | 0 | 596 ms | Agent 03（回归） |
| **tst_business_commands** | sio::TstBusinessCommands | **10** | 0 | 5 ms | **Agent 04（UI）** |
| **tst_business_telemetry** | sio::TstBusinessTelemetry | **8** | 0 | 36 ms | **Agent 04（UI）** |
| **tst_business_history** | sio::TstBusinessHistory | **9** | 0 | 3.3 s | **Agent 04（UI）** |
| **tst_presentation_widgets** | sio::TstPresentationWidgets | **8** | 0 | 258 ms | **Agent 04（UI）** |
| harness_tvdb_product | （批量执行器，报告归档见 §4） | — | — | — | Agent 03→05 桥 |

## 4. 附带闭环：TV-DB 产品实现复跑（Agent 03 遗留义务）

`harness_tvdb_product` 在本次 ctest 中运行，产物已归档：`tests/reports/SIMULATED/tvdb_product_run_a05/`（report.json/md）。
**TV-DB 19/19 PASS（impl=product，向量集 1.2.0，Qt 6.11.2 / SQLite 3.53.4 / Win10 22H2）**——TEST_PLAN"迁移 001/Repository 语义与 §4 写入规则在产品实现上的同组向量复跑"义务就此闭环（Agent 03 CR 的"待 Agent 05 复跑归档"项完成）。TV-DB-016 在产品实现 176 ms 内通过（无 SCAN 断言内含）。
注：harness 结果的"断言摘要"列目前为空（Agent 03 桥接器仅记录 id/status/耗时）；不影响判定，如需逐条 detail 可由 Agent 03 增强（低优先级）。

## 5. 契约覆盖抽检（Agent 05 对测试内容的独立评估）

对照 INTERFACE_CONTRACTS v1.2.1 冻结点，抽检测试源码（非仅看结论）：

| 冻结契约点 | 断言位置 | 评估 |
|---|---|---|
| 命令四态 pending/success/rejected/timeout；迟到响应不改终态且提示 | tst_business_commands `stateTransitions`/`applyHistoryAndLateHint`：`QCOMPARE(rec->status,"rejected"); // 终态不变` + lateSpy + lateNote | ✅ 断言真实 |
| error 归并"失败"展示但保留 error_code | 状态机保留原始 result（注释与实现一致）+ 呈现层映射 | ✅ |
| 无效样本不画 0（像素级前提） | tst_presentation_widgets `buildSegmentsGapSemantics`（NaN 断段 3 段）+ `decimatePreservesExtremesAndGaps`（NaN 列不出点、保峰） | ✅ 断言真实 |
| timestamp=null → 无效 QDateTime（不落 epoch 0） | tst_business_telemetry `nullTimestampStaysInvalid` | ✅ |
| 发送闸门七类含 fail-closed | tst_business_commands `sendGates`/`publishGatePreventsInvalidSend` | ✅ |
| ID 精确整串匹配（尾随换行拒收）/ interval 区间 | `idFormatValidation`/`intervalRangeValidation`（与 TV-PAYLOAD-036/TV-CMD-002~005 语义对齐） | ✅ |
| online/offline 仅由 status 决定；optional RSSI | tst_business_telemetry `deviceStateFromStatusOnly` | ✅ |

覆盖缺口（记录，不阻塞）：UI 并发离线闸门的"Broker 重连期间信号丢失"场景无专项用例（实现侧 fail-closed 安全兜底，风险表已列）；`timeoutAllPending` 启动恢复的端到端装配测试未见专项（属 AppContext 装配，建议 M3 集成批补）。

## 6. 遗留 / NOT_RUN（不变项）

- UI 并发离线信号丢失专项、启动恢复端到端、Broker 重启场景（T-INT-001/002）：**NOT_RUN**（EMQX 未部署，O2；deferred_tests.json 口径不变）。
- HARDWARE（真机截图 U-4、真实设备联机）：NOT_RUN，M3/M4。
- ADR-0006 状态 = Under Review（U-1）：本复跑不依赖其裁决（已按其提案内容构建成功）。

## 7. 变更记录

| 版本 | 日期 | 变更 |
|---|---|---|
| 1.0.0 | 2026-11-29 | 首版：T-04 M2 首批 UI 测试独立复跑——独立 build-a05 全新构建 92 目标 0 错 0 告警，ctest 11/11（93/0 用例级），UI 四目标 35/0；附带 TV-DB product 桥归档（19/19）闭环 Agent 03 复跑义务；契约覆盖抽检通过 |
