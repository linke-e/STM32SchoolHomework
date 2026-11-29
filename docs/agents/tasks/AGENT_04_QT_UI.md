# Agent 04 — Qt UI & Business Engineer

**Priority:** P2 | **Phase:** M1 原型，M2–M4 集成

> **开工令（Agent 00，2026-11-29）**：T-04 放行，进入 M2。前置已满足：T-03 公共 API FROZEN（ADR-0005 J4，INTERFACE_CONTRACTS 1.2.1）并经 Agent 00 双配方独立构建验证；M1 Gate 判据（SIMULATED）达成（REVIEW_M1-001 §9）。开工首项 = O5 可实施性确认（下表），并从 `src/infrastructure/docs/API_USAGE.md` 开始对接；同时按 Reviewer 职责完成对 T-03 的 API 可用性互审（T-03 验收剩余条件之一）。构建一律用 API_USAGE §1 配方 A/B（RPT-T03-001 §4 原命令已作废）。

| 元数据 | 值 |
|---|---|
| Task ID | T-04 |
| Owner | Agent 04（唯一，qt-app/src/presentation/**、business/**） |
| Reviewer | Agent 00（边界合规：无 MQTT/SQL 直连）+ Agent 03（API 对接互审）+ Agent 05（UI 测试） |
| Dependencies | T-00（M0 Gate）、T-03（Infrastructure API 发布，M2 Gate） |
| Inputs | INTERFACE_CONTRACTS.md **v1.2**（领域模型/命令生命周期）、DATA_SCHEMA.md v1.2（指标范围/单位）、DATABASE_SCHEMA.md v1.2（查询约束） |
| 开工确认义务 | ADR-0003 在 Agent 04 开工前裁决：开工首项须核对 v1.2 可实施性并留记录；不可实施即提 ADR（O5）。重点：DeviceStatus 以 std::optional 表示未知 RSSI；`rejectedMetricCount` 的"无效"呈现；命令发送入口的并发/离线约束 |
| Outputs | Widgets 页面、业务用例、交互说明/截图、UI 测试、操作手册片段 |
| Gates | M2：UI 不直接访问 MQTT/SQL；M4：系统验收演示 |
| 实现的接口 | 命令 UI 状态机 pending/success/rejected/timeout（error 归并失败展示但保留 error_code 细节）；迟到响应提示；无效样本不画 0（含 rejectedMetricCount 项）；单位恒显示；ID/命令经 DATA_SCHEMA §1 格式校验后再提交；同设备存在 pending 命令或设备 offline 时禁用发送入口（SHOULD） |

## Mission
交付 Qt Widgets 桌面监控应用，所有数据经业务层和 Agent 03 的服务接口访问。

## Read First
AGENTS.md、SOFTWARE_ARCHITECTURE.md、DATA_SCHEMA.md、DATABASE_SCHEMA.md、INTERFACE_CONTRACTS.md。

## Scope
1. 主窗口、导航和统一布局。
2. Dashboard：温度、湿度、光照、更新时间、设备状态。
3. 实时曲线，限制历史点数量。
4. 设备页：device_id、状态、固件版本、最近上报。
5. 历史页：时间筛选、分页/限量、表格和曲线。
6. 命令页：修改采集周期，显示 pending/success/rejected/timeout。
7. 事件/告警页。
8. 设置页：Broker 地址、端口、Client ID、认证配置入口。
9. CSV 导出，含设备、传感器、指标、值、单位、时间。
10. 空数据、离线、加载、错误状态。

## Ownership
`desktop/qt-app/src/presentation/**`、`business/**`。不得创建 QMqttClient、直接 SQL 或修改 Agent 03 公共 API；需变更时提交申请。

## UI Acceptance
单位始终显示；无效样本与数值 0 区分；曲线不把无效样本画成 0；命令有超时反馈；大查询和导出不冻结 UI。

## Deliverables
Widgets 页面、业务用例、交互说明/截图、UI 测试和操作手册片段。
