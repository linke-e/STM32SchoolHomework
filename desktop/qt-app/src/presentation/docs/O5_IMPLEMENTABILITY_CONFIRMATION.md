# O5 开工确认记录 — Agent 04 对协议基线 v1.2 的可实施性核对

| 项 | 值 |
|---|---|
| **记录 ID** | REC-T04-O5-001 |
| **义务来源** | ADR-0003 §7（qt-app presentation/business 行："DeviceStatus optional 字段、rejectedMetricCount、UI 并发/离线约束——**开工首项**核对可实施性"）；AGENT_04_QT_UI.md 元数据「开工确认义务」；M0_GATE_REVIEW 遗留项 O5（04 部分）；REVIEW_M1-001 §9「Agent 04 放行（M2 开工）」 |
| **确认人** | Agent 04（Qt UI & Business Engineer） |
| **日期** | 2026-11-29 |
| **输入基线** | MQTT_PROTOCOL v1.2.0、DATA_SCHEMA v1.2.1、DATABASE_SCHEMA v1.2.0、INTERFACE_CONTRACTS v1.2.1、UART_PROTOCOL v1.2.0、ADR-0001/0002/0003/0005、`infrastructure/docs/API_USAGE.md` 0.3.1（头文件全部 FROZEN） |
| **核对方法** | 逐条对照 FROZEN 头文件（`common/*.h`、`domain/DomainModels.h`、`MqttService.h`、各 Repository 头）与实现（`MqttWorker.cpp`/`MqttService.cpp`）精读；结论以"UI 能否仅经冻结公共 API 语义实现"为准 |
| **结论** | **v1.2 全部条款对 Agent 04 可实施，未发现不可实施条款；无需提新 ADR**。发现 3 项与 UI 对接相关的低等级/信息级事项（timeoutAllPending 无内部调用方、TelemetryQuery 与契约建议文本差异、errorOccurred 未携带 command_id），均已就地解决或由 Agent 04 侧兜底，详见 §3 与 [T03_API_CROSS_REVIEW_A04.md](T03_API_CROSS_REVIEW_A04.md) |

## 1. 任务书「开工确认义务」三项重点逐条核对

| 义务项 | 冻结事实（出处） | UI 实现路径（本次 M2 落地） | 结论 |
|---|---|---|---|
| **DeviceStatus 以 `std::optional` 表示未知 RSSI** | `DeviceStatus.wifiRssiDbm` = `std::optional<qint64>`（DomainModels.h，FROZEN）；`firmwareVersion` 空串 = 未知（遗嘱消息） | 设备卡片/RSSI 列：`has_value()` 为假 → 显示"未知"；为真 → `"%1 dBm"`；firmware 空串 → "未知"。**不发明 0 哨兵、不把 null 时间显示为 epoch 0**（`deviceTimestampUtc` 无效 → "未同步"） | ✅ 可实施 |
| **`rejectedMetricCount` 的"无效"呈现** | `SensorData.rejectedMetricCount`（status==ok 时因越界/未注册被拒收的 metric 数，解析期已归一化：被拒 metric 不进 `metrics`）；INTERFACE_CONTRACTS §UI 边界："rejectedMetricCount>0 的项显示为'无效'而非数值"；且无效样本不入库（telemetry_values CHECK status='ok'）→ 历史查询天然只含有效样本 | 业务层 `TelemetryMonitor` 按 sensor_type 维护"期望指标集"（DATA_SCHEMA §2 注册表派生，`business/MetricCatalog`）：status==ok 且某期望指标不在 `metrics` 中且 `rejectedMetricCount>0` → 该指标卡片显示"**无效**（拒收 N 项，未绘制 0）"，与数值 0 严格区分；status≠ok → 显示传感器错误码/文案；曲线对缺失样本**断线**（不画 0），自绘 `LineChartWidget` 以 NaN 哨兵表达间隙 | ✅ 可实施 |
| **命令发送入口的并发/离线约束（SHOULD）** | 契约 §命令生命周期："同一设备存在 pending 命令时禁用发送入口；设备 offline 时禁用发送入口并提示"；基础设施已具备：`MqttWorker::handlePublishCommand` 先查 pending 软上限（超限 `errorOccurred(5004)` 拒发），本地超时 5000 ms 合成 `commandResponseReceived(result=timeout, error_code=1006)` | 业务层 `CommandService` 维护会话内命令状态机（pending → success/rejected/error/timeout；error 归并"失败"展示但 tooltip/详情保留 error_code）；发送闸门 = Broker 未连接 ∨ 设备 offline/unknown ∨ 该设备已有 pending → 禁用按钮并给出具体原因；`timeoutAllPending` 由应用装配在启动时调用（见 §3-1），保证跨会话无僵尸 pending | ✅ 可实施 |

## 2. 其余 v1.2 冻结条款对 UI 的抽样核对

- **命令 UI 四态与迟到响应**（契约 §命令生命周期 / API_USAGE §5.5）：infrastructure 对可关联 response、本地超时、迟到 response 一律发 `commandResponseReceived`，终态由 DB `completePending`/`markTimeout` 判定；UI 据此实现四态呈现 + "迟到响应（终态保持）"提示（迟到 = UI 已呈现终态后再次收到 response）。✅
- **ID/命令提交前校验**（DATA_SCHEMA §1 / 任务书「实现的接口」）：UI/业务层在调用 `publishCommand` 前自行校验 device_id 正则 `^[a-z0-9_][a-z0-9_-]{0,31}$`（整串精确匹配）与 interval_ms ∈ [2000, 3600000]（MQTT §8）；infrastructure `buildCommandEnvelope` 二次校验（1001/1002/1003）作为最后防线。✅
- **单位恒显示**（§UI 边界）：`MetricValue.unit` / `ValueRow.unit` 由解析层从注册表填好，UI 全部数值处（卡片/表格/曲线/CSV）一律携带单位。✅
- **时间语义**（DATA_SCHEMA §4）：`timestamp_utc_ms=null` → 无效 QDateTime（不得 epoch 0）——UI 展示层"未同步"；曲线以 `received_at` 为 x 轴（设备时间可能未同步/回绕，received 恒有效）。✅
- **查询约束**（DATABASE_SCHEMA §7）：UI 线程只发带 LIMIT 的短查询；历史大查询与 CSV 导出全部经业务层专职工作线程（`HistoryService` 双线程：查询/导出分离），分页游标（`Page::nextCursorUtcMs/Id/Num`）透传。✅
- **事件注册表**（MQTT §6.1 ∪ DB §4.3）：事件页过滤下拉覆盖 11 项 MQTT 转存类型 + Qt 自建 sensor_error/device_status_changed；db_write_failed 仅日志/错误通道不落库，不进下拉。✅
- **命令查询响应 data 结构**（MQTT §7.3）：校验在 infrastructure 关联层完成；V1.0 UI 只发布 `set_sampling_interval`（applied 展示），查询类命令白名单中的 get_device_info/get_sensor_status 保留协议能力但 UI 不发布（V1.0 范围，见 RPT-T04-001 未解决问题）。

## 3. 低等级/信息级事项（就地解决，未违反冻结接口）

| # | 事项 | 处置 |
|---|---|---|
| 1 | `CommandRepository::timeoutAllPending` 在生产代码中**无调用方**（MqttWorker 仅在 Book 内超时/响应迁移；进程重启后库内 pending 无 response 时将永久滞留） | 按头文件注释语义（"启动恢复：上一会话遗留的 pending 一律置 timeout"），**由 Agent 04 应用装配（main.cpp/AppContext，ADR-0005 J5 指派）在迁移完成后调用一次**并记录日志。互审记录 T03_API_CROSS_REVIEW_A04.md F1 同步登记 |
| 2 | `TelemetryQuery` 无契约建议文本中的"可选 sensor_id + metric_key"字段（INTERFACE_CONTRACTS §Repository 建议节） | 冻结权威为 API_USAGE §2（无此参数）；UI 历史页曲线用 `querySeries`（含 sensorId+metricKey）、表格用 `queryValueRows`，不受影响。登记为契约措辞差异（F2），提请 Agent 00 裁量是否在 1.2.x 同步 |
| 3 | `errorOccurred(5004/1001/1002/1003)` 不携带 command_id → UI 无法关联到具体命令卡片 | 缓解：业务层前置校验（ID 格式/区间/闸门）使 1001/1002/1003 在正常操作下不可达、5004 罕见（UI pending 闸门 = 1，软上限 16）；发生时作为全局错误呈现于状态栏。登记 F4；可选改进（AppError.detail 携带 command_id，属实现细节）提请 Agent 03 裁量 |

## 4. 结论与通知

- v1.2 对 Agent 04（presentation/business）**可实施**，无需 ADR；本记录作为 O5 的 Agent 04 部分提交 Agent 00 归档。
- §3 三项随 RPT-T04-001 一并报 Agent 00 复核；如裁决不同，修改点已局部化（TelemetryMonitor/CommandService/AppContext）。
