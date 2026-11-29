# T-03 → T-04 互审 — Agent 04 对 Agent 03 公共 API 的可用性交叉审查

| 项 | 值 |
|---|---|
| **记录 ID** | XR-T04-T03-001 |
| **审查人** | Agent 04（Qt UI & Business Engineer，API 消费方） |
| **被审对象** | T-03 基础设施公共 API（FROZEN，ADR-0005 J4）：`common/AppError.h`、`common/Result.h`、`common/Page.h`、`domain/DomainModels.h`、`infrastructure/mqtt/MqttService.h(+MqttConfig)`、各 Repository 头、`config/AppConfig.h`、`logging/Logger.h` |
| **审查基准** | `infrastructure/docs/API_USAGE.md` 0.3.1（§2/§3/§4/§5/§6/§7）、INTERFACE_CONTRACTS v1.2.1、DATABASE_SCHEMA v1.2 §7、DATA_SCHEMA v1.2.1 |
| **审查视角** | UI/Business 作为唯一消费方：①头文件与 API_USAGE 一致性；②线程模型在 UI 场景下可遵守；③查询/分页/错误语义完备性；④命令生命周期对接；⑤边界与"不得做"清单可执行性 |
| **审查方式** | 全部头文件与关键实现（MqttService.cpp / MqttWorker.cpp / AppConfig.cpp）逐行精读；结论均标注头文件/行级依据。运行时对接证据见 RPT-T04-001（本次互审与 UI 实现同批完成，构建与测试记录随交付报告） |
| **日期** | 2026-11-29 |

## 1. 头文件与 API_USAGE §2 一致性核对（逐项 PASS）

| API_USAGE §2 声明 | 头文件实际 | 一致 |
|---|---|---|
| `MqttService(DatabaseManager&, parent)`；`connectToBroker(MqttConfig)` / `disconnectFromBroker()` / `publishCommand(deviceId, CommandRequest)`；六信号 | MqttService.h 三方法/六信号逐字一致；构造器注入 db 属实现细节（J4 明示） | ✅ |
| `TelemetryRepository`：insertTelemetry / queryTelemetry / querySeries / queryValueRows | TelemetryRepository.h 四方法 + 三个静态 SQL getter（EQP 门禁用，非查询入口）+ 测试注入 setter（仅测试，生产路径恒 0） | ✅ |
| `DeviceRepository`：touchFromGateway / registerIfMissing / applyStatus / listDevices / sensorsOf / find | DeviceRepository.h 一致（另有 upsertSensors(db,…) 供事务内复用） | ✅ |
| `EventRepository`：insert / insertMqttEvent / query | EventRepository.h 一致 | ✅ |
| `CommandRepository`：insertPending / completePending / markTimeout / timeoutAllPending / appendLateResponse / find / query / pendingCount | CommandRepository.h 一致 | ✅ |
| `DatabaseManager`：connection(purpose) / openStandalone / checkpointOnExit / setBackupDir | DatabaseManager.h 一致（另 filePath()/opened() 信息性 getter） | ✅ |
| `MigrationRunner` / `AppConfig` / `Logger` | 一致（runToLatest / load(explicitIniPath) / init(Options)+log+SubLogger） | ✅ |
| `Result<T>`：isOk/value/error；`Result<void>` 同形 | Result.h 一致（另有 takeValue/显式 bool） | ✅ |
| `Page<T>`：limit/hasMore/nextCursorUtcMs/nextCursorId/nextCursorNum；kDefaultPageLimit=1000/kMaxPageLimit=10000 | Page.h 一致（复合游标次键语义注释完整） | ✅ |
| `AppError`：code/message/subsystem/retryable/detail | AppError.h 一致（ErrorCode enum 覆盖 1001–1006/4002/5001–5005；`make(int,…)` 允许未注册码） | ✅ |
| DomainModels 七结构 | DomainModels.h 与 INTERFACE_CONTRACTS §领域模型逐字段一致（optional/无效 QDateTime 语义齐备） | ✅ |

## 2. UI 场景逐项走查

| UI 场景 | 使用的冻结入口 | 可用性判定 |
|---|---|---|
| Dashboard 实时值/曲线（限制点数） | `telemetryReceived`（值语义，先落库后发）+ `deviceStatusChanged`；业务层自持有界环形缓冲（≤600 点/指标） | ✅ 信号载荷含 unit/status/errorCode/rejectedMetricCount，无效样本呈现所需信息完备 |
| 设备页（device_id/状态/固件/最近上报） | `DeviceRepository::listDevices/find`（工作线程）+ 实时 status 合并；`sensorsOf` 传感器明细 | ✅ DeviceRow 含 lastSeenUtcMs optional；未知固件 = 空串 |
| 历史页（筛选/分页/表格/曲线） | `querySeries`（曲线，带 sensorId+metricKey）/ `queryValueRows`（表格与 CSV 同源）；游标 `nextCursorUtcMs+nextCursorId` 透传下一页 | ✅ 复合游标解决同毫秒多行；DESC 语义与"下一页更旧"直觉一致 |
| 命令页（四态/迟到提示/闸门） | `publishCommand` + `commandResponseReceived`（含合成 timeout/1006 与迟到 response）；`CommandRepository::query(statusFilter)` 历史；`pendingCount` 兜底 | ✅ 见 §4 状态机对接验证（F5） |
| 事件页（实时+历史+类型过滤） | `eventReceived` + `EventRepository::query(typeFilter)` | ✅ 14 项类型可枚举（11 MQTT 转存 + 2 Qt 自建落库 + 不落库的 db_write_failed） |
| 设置页（Broker/端口/ClientID/认证入口） | `AppConfig::load` + `MqttConfig::validate()/maskedDescription()/generateClientId()`；重连 = `disconnectFromBroker`→`connectToBroker` | ✅ INI 键名与写入端（本互审同批的 SettingsPage）逐键对齐（§7 API_USAGE） |
| CSV 导出（不冻结 UI） | `queryValueRows` 分批（≤limit）+ 专用导出线程（DB §7"异步分批读取，每批 ≤1000 行"） | ✅ ValueRow 平面行恰为任务书要求的设备/传感器/指标/值/单位/时间 |
| 空数据/离线/加载/错误 | `connectionStateChanged`、`errorOccurred`、`Result` 全分支可呈现 | ✅ |

## 3. 线程模型核查（AGENTS.md 强制项）

- `MqttService` 公共方法经 `QMetaObject::invokeMethod(…, Qt::QueuedConnection)` 投递到工作线程（MqttService.cpp:79–97）；六信号值语义转发——UI 线程只读值对象，合规。
- `connection(purpose)` 按 (线程, purpose) 缓存于 QThreadStorage（DatabaseManager.h 注释 + 实现一致）；业务层采用**双专职 QThread**（查询/导出分离）各自取连接，串行执行，规避 QThreadPool 线程漂移导致的连接数不可控。合规且更收敛。
- UI 线程零 SQL、零 QMqttClient（§UI 边界）：业务层把 Repository 调用全部封装进 worker；presentation 仅消费业务信号。合规。

## 4. 发现清单

| # | 等级 | 发现 | 判定与处置 |
|---|---|---|---|
| F1 | 信息 | `CommandRepository::timeoutAllPending` 生产代码无调用方（grep 全仓库：仅头/实现/测试）。进程重启后库内 pending 行若无 response 将永久滞留（MqttWorker::handleResponse 的"Book 空 + 库 pending"恢复仅在 response 先到时生效） | **非缺陷**：头文件注释明示其为"启动恢复"入口，属应用装配职责。Agent 04 于 main.cpp/AppContext 接管后在迁移完成后调用一次（记 INFO 日志含恢复条数）。建议 API_USAGE §2 该行补一句"由应用装配层在启动时调用"（文档措辞，Agent 03/00 裁量） |
| F2 | 低 | `TelemetryQuery` 结构无 INTERFACE_CONTRACTS §Repository 建议文本所写"可选 sensor_id + metric_key" | 冻结权威是 API_USAGE §2（J4 引用），实际形状以此为准；UI 经 `querySeries` 覆盖按指标查询，无功能缺口。建议契约 1.2.x 把建议节措辞与 §2 对齐（Agent 00 裁量，不阻塞） |
| F3 | 低 | `MqttWorker::handlePublishCommand` 中 pending 软上限检查（5004）先于 `buildCommandEnvelope` 校验（1001/1002/1003）：pending 满时携带非法参数的命令报 5004 而非 1002/1003，与 ESP §7.4"device 闸门最先"的归因顺序相反 | 本地闸门先于网络发布在语义上自洽（5004 是"不允许发布"而非"命令校验"）；且 UI 侧 pending 闸门（1 条/设备）使该路径实际不可达。**不要求整改**；建议 API_USAGE §4/§5 补注顺序说明 |
| F4 | 低 | 异步发布类错误（`errorOccurred(5004/1001/1002/1003)`）不携带 command_id，UI 无法关联到具体命令卡片 | 缓解已落地：业务层前置校验 + 闸门使 1001/1002/1003 不可达、5004 罕见；发生时以全局错误呈现。**可选改进**（不强制）：AppError.detail 附加 command_id——AppError 已有 detail 字段，属实现细节增强，非 API 形状变更，Agent 03 裁量 |
| F5 | 信息 | 迟到/竞争响应语义核对：`handleResponse` 对 ①Book 内 pending（completePending false = 并发超时竞争）与 ②库内非 pending 行，均 `appendLateResponse` **并仍发** `commandResponseReceived`（MqttWorker.cpp:357–396）；③无法关联仅日志不发信号 | 与 API_USAGE §5.5 逐字一致 → UI "迟到响应提示（不改终态）"可实现，已在 CommandService 实现并测试 |
| F6 | 信息 | `publishCommand` 失败双通道：publish 返回 0 时合成 `commandResponseReceived(result=timeout,1006,"本地发布失败（MQTT 未入队）")` **并另发** `errorOccurred(5004)` | UI 同一命令卡片进入 timeout 终态 + 状态栏全局错误，两条通道语义不冲突；已按此实现 |
| F7 | 信息 | `Result<T>` 非默认可构造（私有构造器）→ 不能作为跨线程信号参数直接注册元类型 | 业务层自定义默认可构造结果包裹体（`ok/errorCode/error`）在 worker 内解包后投递，不触碰冻结类型。记录为消费侧适配模式 |

## 5. 结论与签认

- **Agent 04 侧签认：T-03 公共 API 可用性互审 PASS**——头文件与 API_USAGE §2 完全一致；线程/分页/错误/命令生命周期语义满足全部 UI 场景；F1–F4 均为信息/低等级且已有兜底或属文档措辞建议，**无阻断项，不阻碍 T-03 验收条件的"Agent 04 API 互审"达成**。
- 依 AGENTS.md，T-03 模块的 ACCEPTED 标记权在 Agent 00；本签认仅为 DoD 互审条件之一。
- 本互审与 UI 实现同批完成：运行时对接证据（构建 0 告警、ctest 全绿、UI 测试覆盖）见 `src/presentation/docs/reports/RPT-T04-001.md`。
