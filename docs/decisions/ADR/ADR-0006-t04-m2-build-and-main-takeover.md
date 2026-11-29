# ADR-0006：T-04 M2 装配 — 构建集成、main.cpp 接管与 UI 测试目标

- **Status:** Accepted（2026-11-29，Agent 00，见 §11）
- **Date:** 2026-11-29
- **Author:** Agent 04（Qt UI & Business Engineer）
- **Decision Owner:** Agent 00
- **Approvers:** 待定（审查参与：Agent 03——根 CMakeLists 与 tests/CMakeLists 维护者）
- **Related:** ADR-0001（技术基线）、ADR-0005（J4 公共 API FROZEN / J5 维护者指派）、AGENT_04_QT_UI.md（开工令 2026-11-29）、`desktop/qt-app/src/infrastructure/docs/API_USAGE.md` 0.3.1、REC-T04-O5-001、XR-T04-T03-001

## 1. Context（背景与约束）
- 开工令（REVIEW_M1-001 §9）放行 Agent 04 进入 M2；ADR-0005 J5 已指派 `src/main.cpp` → Agent 04（接管应用装配时起）、根 `CMakeLists.txt` 维护者 = Agent 03。
- 根 CMakeLists 头部注释约定："Agent 04（presentation/business）在同一工程内**追加自己的目标（变更走 ADR 流程）**"。M2 装配必然追加目标（business/presentation 库、UI 测试、演示抓图工具），故按约定提请本 ADR。
- 已核实事实：Qt 6.11.2 kit 含 Core/Gui/Network/Sql/Widgets/Mqtt；**不含 Charts**（ADR-0001 将 Qt Charts 列为"可选独立模块"）→ UI 曲线采用自绘 `QPainter` 组件（不引入新 find_package 依赖）；基础设施 0 告警基线（CR-T03-2）要求新增目标同样 0 告警（`/W4 /permissive- /utf-8` 继承）。

## 2. Problem Statement（问题陈述）
在不修改任何 FROZEN 公共 API 的前提下，把 Agent 04 的 business/presentation 源码、UI 测试与演示抓图工具集成进 `desktop/qt-app` 工程（构建目标、链接关系、`main.cpp` 完整装配），使配方 A/B（API_USAGE §1）能一键构建与测试整个上位机应用。**不解决**：基础设施内部实现、协议/数据库/错误码变更（无此类变更）、部署打包（Agent 06）。

## 3. Proposed Decision（提议决策）
1. **新增静态库目标**（源文件全部位于 Agent 04 所有权目录）：
   - `iot_business`（`src/business/**`）：MetricCatalog / Validation / TelemetryMonitor / DeviceRegistry / CommandService / HistoryService / AppContext 七个实现单元 + 两个 header-only Q_OBJECT 类（**EventsFeed.h** 实时事件流、**PageServices.h** 页面依赖注入集 + ConnectionState 通知器——实现期演进：页面只依赖用例对象与 ConnectionState，不依赖装配根，UI 边界强化）。`target_link_libraries(iot_business PUBLIC iot_infrastructure)`；`QT_NO_CAST_FROM_ASCII`。
   - `iot_presentation`（`src/presentation/**`，主窗口 + 6 页面 + 自绘曲线/反馈组件）：`target_link_libraries(iot_presentation PUBLIC iot_business Qt6::Widgets)`；`QT_NO_CAST_FROM_ASCII`。
   - 各目录自带 `CMakeLists.txt`；**根 CMakeLists 仅追加**两行 `add_subdirectory(src/business)`、`add_subdirectory(src/presentation)`，并把 `qt_app` 的链接改为 `iot_presentation`（传递依赖覆盖 `iot_infrastructure`）。
2. **main.cpp 接管**（ADR-0005 J5 已授权，本 ADR 仅登记）：完整装配 = CLI → `AppConfig::load` → Logger → `DatabaseManager`+`MigrationRunner` → **启动恢复 `CommandRepository::timeoutAllPending`（XR-T04-T03-001 F1）** → `MqttService` → 业务用例互连（AppContext）→ `MainWindow`。退出路径保持 `checkpointOnExit()`；配置/迁移失败退出码维持 2/3。
3. **UI 测试目标**（追加进 `tests/CMakeLists.txt`，沿用 `sio_add_test` 函数）：`tst_business_commands`、`tst_business_telemetry`、`tst_business_history`、`tst_presentation_widgets`（QT_QPA_PLATFORM=offscreen 由测试 main 自设）。全部仅调用 FROZEN API + Agent 04 自有代码。
4. **演示抓图工具**（可选目标 `SIO_BUILD_UI_TOOLS`，默认 `OFF`）：`ui_screenshot_tool`（`src/presentation/demo/`）——offscreen 渲染各页面并以演示数据输出 PNG，供交互说明文档引用；**演示数据仅在工具内注入，产品代码不含任何演示桩**。
5. **权限边界重申**：本 ADR 不新增/修改任何 `sio::` 公共类型；业务层对 FROZEN 类型仅添加 `Q_DECLARE_METATYPE` 特化声明（业务头文件内，不改冻结头文件内容）与 `qRegisterMetaType` 调用。

## 4. Alternatives Considered（备选方案）
| 方案 | 优点 | 缺点/风险 | 不采纳原因 |
|---|---|---|---|
| A：business/presentation 各自 add_subdirectory（本提案） | 根文件改动最小（2 行）；目录级所有权清晰；CMake 文件随目录归 Agent 04 | 无 | — |
| B：把全部源文件直接列进根 `qt_app` 目标 | 无新增目标 | 根文件大改（违反 J5 维护者指派精神）；文件清单混两方所有权 | 维护边界混乱 |
| C：Qt Charts 画曲线 | 现成坐标轴/图例 | kit 不含 Charts → 需改根 `find_package`（Agent 03 文件）+ 新依赖验证；Charts 的样本点无"断线不画 0"内建语义，仍需自定义数据模型 | 依赖与边界成本高于自绘 ~200 行 |
| D：UI 测试放仓库根 `tests/`（Agent 05 所有权） | 所有权集中 | qt-app 模块测试需链接 `iot_business`（工程内目标），跨 CMake 工程引用复杂 | 沿用 qt-app/tests 模式，Agent 05 仍为 UI 测试 Reviewer |

## 5. Interface Impact（接口影响）
无 FROZEN 接口变更（UART/MQTT/错误码/数据库/公共 API 零修改）。完整分析：本 ADR §3.5 已覆盖全部触碰面；另见 IMPACT_ANALYSIS 备忘 `docs/decisions/IMPACT_ANALYSIS_ADR-0006.md`（提交时同批入库）。

## 6. Compatibility（兼容性）
- 现有 7 个基础设施测试目标与命令行入口（最小引导）行为不变；`qt_app` 从"最小冒烟入口"升级为完整应用——其旧冒烟行为（连接日志）由 MainWindow 状态栏/日志承接，无外部依赖者。
- 无存量数据/向量受影响；迁移体系不变。

## 7. Affected Modules & Owners（受影响模块与 Owner）
| 模块/目录 | Owner | 需要的改动 | 是否阻塞 |
|---|---|---|---|
| desktop/qt-app/CMakeLists.txt | Agent 03（维护者）/ 本变更由 Agent 04 提案 | 追加 2 行 add_subdirectory；qt_app 链接改 iot_presentation | 否（裁决后生效） |
| desktop/qt-app/tests/CMakeLists.txt | 同上 | 追加 4 个 sio_add_test | 否 |
| src/main.cpp | Agent 04 | 完整装配（已实现，随本 ADR 一并提交审查） | 否 |
| src/business/**、src/presentation/** | Agent 04 | 新增（见 §3.1） | 否 |

## 8. Test Plan（测试计划）
- 配方 A 全新构建 0 错 0 告警 + `ctest` 全绿（7 项既有 + 4 项新增；Agent 05 独立复跑义务不变）。
- 新增测试场景：命令状态机四态/迟到/闸门（tst_business_commands）、实时聚合与无效样本呈现/点数上限/optional RSSI（tst_business_telemetry）、分页游标透传与 CSV 分批导出内容（tst_business_history）、曲线断线不画 0/降采样保峰/offscreen 渲染冒烟（tst_presentation_widgets）。
- Agent 05 职责：UI 测试独立复跑归档；SIMULATED/HARDWARE 标注按 AGENTS.md。

## 9. Consequences（后果）
- 正面：M2 装配一次成体系；构建边界（三方所有权）在根文件中显式可见；测试/工具随工程走，配方 A/B 不变。
- 负面/风险：根 CMakeLists 与 tests/CMakeLists 出现两方共同改动（本 ADR 即为授权留痕）；自绘曲线引入自有渲染代码（以像素级单元测试缓解）。
- 风险登记：无新增项目级风险（UI 线程不阻塞由架构保证并测试）。

## 10. Revisit Trigger（重新评估触发条件）
- Qt 官方 kit 引入 Charts 且曲线功能需求超出自绘能力（图例/多系列叠加/缩放）→ minor ADR 切换。
- M4 演示需要多窗口/多设备扩展 → 届时评估页面目标拆分。

## 11. Decision Record（裁决记录）— Agent 00 于 2026-11-29 填写

- **决定：Accepted**（无修正案）。依据：纯增量构建集成、零 FROZEN 接口变更；变更面经 Agent 00 独立核验（根 CMakeLists 恰 2 行 `add_subdirectory` + `qt_app` 链接改 `iot_presentation`）；**三方独立构建全绿**（Agent 04 配方 A/B、Agent 05 build-a05、Agent 00 全新 junction 构建——0 错 0 告警 + ctest 11/11）；边界合规经 grep 核实（presentation 零 MQTT/SQL/infrastructure 引用）。记录见 `docs/reports/REVIEW_M2-001_t04_o2_acceptances.md` §1/§3。
- 附带裁决：
  - Agent 03 对 2 行根 CMakeLists 追加的会签**并入 M2 Gate 收尾**（形式性、非阻塞；Agent 00 已代行核验变更面）。
  - RPT-T04-001 U-2（重启后历史曲线 sensor 归属）：V1.0 接受现状；如需跨重启归属，未来经 ADR 增仓储查询接口。
  - U-3（命令历史合并视图）：接受现状，Agent 05 UI 测试后如需统一时序再迭代。
  - U-5（get_* 命令无 UI 入口）：接受——任务书 Scope 6 仅要求 set_sampling_interval；如需走 minor 追加，不触碰 FROZEN API。
- 日期：2026-11-29
- 理由摘要：M2 装配一次成体系且全部证据可独立复现；自绘曲线选择（备选 C 否决理由）成立。
- 通知：Agent 03（会签形式性 + F3/F4 可选改进裁量）、Agent 05（UI 测试义务）、Agent 06（qt_app 升级为完整应用，打包清单 M4 前更新）。
