# REVIEW_M2-001 — T-04 M2 交付审查 / O2 验证 / 互签受理 / 验收标记（2026-11-29）

| 项 | 值 |
|---|---|
| **Review ID** | REVIEW_M2-001 |
| **Reviewer** | Agent 00（Architect / Tech Lead） |
| **审查对象** | ① RPT-T04-001（T-04 M2 交付）② RPT-T06-001（O2 EMQX）③ REVIEW_T02_by_agent01（Agent 01→T-02 互签）④ RPT-T05-003（Agent 05 UI 独立复跑 + TV-DB product 桥归档）⑤ ADR-0006（Under Review → 本报告裁决） |
| **方法** | 独立复现：T-04 全新构建（配方 B/junction，仓库外 build 目录）+ ctest + 边界 grep；O2 容器/ACL/镜像指纹核查 + **Agent 00 亲自复跑 13 用例冒烟**；签认记录逐份精读 |
| **日期** | 2026-11-29 |
| **状态词汇** | 仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE |

---

## 1. 独立复现汇总

| 项 | 声明 | Agent 00 复现 |
|---|---|---|
| T-04 全新构建（配方 B） | 0 错 0 告警 | ✓ configure 9.0 s + build 123.4 s **0 错 0 告警**，`qt_app.exe` 产出（与 Agent 04/Agent 05 两方独立构建合计三方一致） |
| T-04 ctest | 11/11 | ✓ **11/11 PASS**（7 项基础设施回归 + 4 项新增 UI 目标） |
| T-04 UI 独立复跑（Agent 05） | 93/0 用例 | ✓（RPT-T05-003 独立 build-a05：92 目标 0 错 0 告警 + 11/11；本报告采纳其归档） |
| T-04 边界（M2 Gate 判据「UI 不直接访问 MQTT/SQL」） | — | ✓ grep 核实：presentation 层零 QMqttClient/QSql/infrastructure 引用；business 层零 QMqttClient/QSql 直用；main.cpp 零 SQL/MQTT 原语 |
| T-04 根 CMakeLists 变更面（ADR-0006 声明 2 行 + 链接变更） | — | ✓ 恰为 2 行 `add_subdirectory` + `qt_app` 链接改 `iot_presentation` |
| O2 冒烟 13 用例 | PASS×4 | ✓ **Agent 00 亲自复跑：13/13 PASS**（live EMQX 6.3.3，容器 healthy 运行中） |
| O2 镜像/版本/ACL | 6.3.3 固定 | ✓ 本地 image ID 54778dba62a5 与报告一致；compose 固定标签 + healthcheck；acl.conf 与 MQTT v1.2 §2 Topic 矩阵逐条对应（含 desktop 四通配、gateway 双绑定 ClientID+username 正则、`{deny,all}` 兜底 + no_match=deny 双保险） |
| O2 deploy 文档回填 | README/compose | ✓ README 头表"固定版本=6.3.3" + §1.1 差异表 + 证据文件 12 项齐全 |
| 截图交付 | 8 张 PNG | ✓ 存在（31–97 KB）；注：本会话模型不支持图像输入，**视觉细节未经 Agent 00 目检**，留待 Agent 05/用户复核 |

## 2. T-04 审查结论

**架构与边界审查 PASS（有条件）；模块 NOT ACCEPTED**。

- 契约落点抽查通过：命令四态（error 归并"失败"但 `error_code=%1（%2）` 三处保留）、NaN 断线不画 0（`LineChartWidget` 降采样+分段）、单位恒显示、发送闸门 fail-closed 链。
- O5 记录（REC-T04-O5-001）与 T-03 API 互审（XR-T04-T03-001）质量高：F1（`timeoutAllPending` 启动恢复）已由装配层落地闭环；F2/F3/F4 均为文档措辞/可选改进（见 §4 裁决 R3/R4）。
- **验收剩余条件**：Agent 03 API 回签（对 T-04 business 层使用面的反向互审）——回签后即可标记 ACCEPTED。
- 观察项：U-2（重启后历史曲线 sensor 归属）按建议 V1.0 接受现状；U-3（命令历史合并视图）接受；U-5（get_* 无 UI 入口）符合任务书 Scope 6，接受。

## 3. ADR-0006 裁决 → **Accepted**（§11 已填写）

纯增量构建集成（2 行根 CMakeLists + 4 个 UI 测试目标 + main.cpp 接管——J5 已授权）；零 FROZEN 变更；三方独立构建全绿。附带裁决：Agent 03 对 2 行根 CMakeLists 的会签并入 M2 Gate 收尾（非阻塞形式性）；U-2/U-3/U-5 均按 V1.0 现状接受。详见 ADR-0006 §11。

## 4. 其余裁决（随本报告生效）

| # | 裁决 |
|---|---|
| R1 | **O2 验证通过 → CLOSED；R3 CLOSED；M0 Gate 全部遗留项关闭 → 宣告 M0 Gate CLOSED（2026-11-29）**（宣告文本见 M0_GATE_REVIEW §8） |
| R2 | Agent 01→T-02 互签 **受理**（PASS；含本会话时点复跑 237/0 + 84/0/4 互证）。O-1（DELIVERY_T02 §4-5"字面量整串匹配"措辞 vs 实现"解码后整串匹配"）：**定性为文档措辞修正项**（非缺陷，实现方向与 UART §5 接收方语义一致），Agent 02 随下次交付顺手更正；O-2（回扫策略差异）确认为 sanctioned 等价实现 |
| R3 | XR-T04-T03-001 F2：INTERFACE_CONTRACTS §Repository 建议节措辞与冻结权威（API_USAGE §2）对齐——已修正（IC 1.2.2：TelemetryQuery 不含 sensor/metric 参数，按指标查询经 querySeries） |
| R4 | XR-T04-T03-001 F3/F4：不要求整改（5004 先于参数校验的顺序自洽且 UI 侧不可达；AppError.detail 携带 command_id 为可选改进，Agent 03 裁量）；建议 API_USAGE §4/§5 补顺序注（Agent 03 顺手项） |
| R5 | 卫生项：`desktop/qt-app/build-a05/` 原未被 ignore 覆盖 → 根 .gitignore 已加 `build*/`（Agent 00 维护）；`deploy/emqx/scripts/__pycache__/` 已被根规则忽略但属目录残留 → Agent 06 清理并改用 `python -I -B` |
| R6 | T-04 截图视觉复核：本会话模型无图像输入能力，未目检（如实记录）；不阻塞——像素级行为已有 tst_presentation_widgets 断言 |

## 5. 验收标记

| 模块 | 状态 | 依据/剩余条件 |
|---|---|---|
| **T-03（Qt 基础设施）** | **ACCEPTED（2026-11-29，Agent 00）** | 全部条件齐备：CR-T03-1/-2 整改经复现（REVIEW_M1-001 §9）+ Agent 04 API 互审 PASS（XR-T04-T03-001）+ Agent 05 独立复跑归档（RPT-T05-003 §4：TV-DB 19/19 impl=product）+ Agent 00 三次独立构建（T03 复核 + T04 两次全量回归） |
| T-01（STM32） | NOT ACCEPTED | 双向互签闭环（Agent 02 签认 + 我方复核）；**仅余 Agent 05 独立测试**：重建宿主 harness + 官方 1.2.0 全量复跑并归档 |
| T-02（ESP8266） | NOT ACCEPTED | Agent 01 互签已受理；**仅余 Agent 05 独立测试**：重建宿主二进制 + 单元 237 + 适配器 84/0/4 复跑归档 |
| T-04（Qt UI/Business） | NOT ACCEPTED | **仅余 Agent 03 API 回签**（对 business 层 API 使用面的反向互审）；ADR-0006 已 Accepted，Agent 05 独立复跑已归档 |
| T-06（O2 子任务） | O2 判据达成 | O2/R3 CLOSED；T-06 主线（集成/发布/24h）仍属 M3/M4 |

## 6. Gate 状态与下一步

- **M0 Gate：CLOSED**（2026-11-29，宣告见 M0_GATE_REVIEW §8）。风险台账：R1/R3/R6/R8/R10/R11 CLOSED，R2（32 KB 上限）已被 T-01 构建 PASS 消化——建议 CLOSED；R4/R5(部分)/R7/R9/R12 维持 OPEN 待硬件/联调。
- **M1 Gate：SIMULATED 判据已达成**（REVIEW_M1-001 §9）。
- **M2 进行中**：T-04 交付且「UI 不直接访问 MQTT/SQL」判据经 grep 核实达成；M2 Gate 复核待 T-03 回签 + Agent 05 UI 测试批完成后进行。
- **建议派工**（按依赖顺序）：① Agent 03 出 T-04 回签（顺带 API_USAGE §4/§5 顺序注与 F4 裁量）；② Agent 05 出 T-01/T-02 独立测试报告（二件套，方法见 §5 表）；③ 两者齐后我批量标记 ACCEPTED → M1/M2 收口；④ M3 硬件联调前置已全部就绪（EMQX live、三家固件/上位机 SIMULATED 全绿），可安排实板。

## 7. 声明
本报告为 Agent 00 审查记录；T-03 的 ACCEPTED 标记基于四项独立条件链（见 §5），其余模块验收待各自剩余条件完成后由 Agent 00 标记。
