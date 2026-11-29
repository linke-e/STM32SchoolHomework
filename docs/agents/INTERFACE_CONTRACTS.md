# 跨模块接口契约

**版本：** 1.2.2 | **修订日期：** 2026-11-29

## 契约优先级
已批准协议文档（DATA_SCHEMA.md 注册表为最高权威）> 本契约 > 公共头文件/API > 模块实现 > 示例代码/历史讨论。发生冲突立即报告 Agent 00。

## 冻结状态标记
- **[FROZEN]**：结构、签名、枚举已冻结，变更必须经 ADR。
- **[PENDING]**：最终定义由指定 Owner 提交并经 Agent 00 批准后转为 FROZEN。
- 当前状态：§STM32↔ESP8266、§ESP8266↔EMQX、§EMQX↔Qt、§领域模型、§MqttService 信号集、§命令生命周期、§错误语义 为 FROZEN；**1.2.1 起 §Repository 方法集与查询语义、Result/Page/AppError/DomainModels 头文件亦 FROZEN**（Agent 03 提交稿经 ADR-0005 J4 批准；实文件：`desktop/qt-app/src/common/*.h`、`src/domain/DomainModels.h`，查询语义见 `infrastructure/docs/API_USAGE.md` §2/§6）。

## STM32 ↔ ESP8266 [FROZEN]
- UART 115200 8N1，3.3V。
- 帧格式、CRC（参数与验签值 0x4B37）、**错帧重同步规则**、全部消息类型 payload schema 见 UART_PROTOCOL.md v1.2。
- Payload UTF-8 JSON，最大 512 bytes，最大帧 523 bytes。
- 校验顺序：长度 → CRC → version → type → payload；一帧只归因首个失败项。
- STM32 负责采集；ESP8266 负责 MQTT；心跳语义见 UART_PROTOCOL §7 / MQTT_PROTOCOL §9。
- `command_id` 在 MQTT command、UART COMMAND 和 RESPONSE 中保持一致。
- COMMAND 缺失/非法 `command_id`：STM32 丢弃并计 `dropped_frames`，不响应。
- 命令时序：STM32 执行时限 1000 ms；ESP 单次等待 1200 ms / 重发间隔 300 ms / 最多 3 次；最坏 4200 ms < Qt 超时 5000 ms。
- result 枚举（UART RESPONSE）：`success|rejected|error`；错误码来自 DATA_SCHEMA §5。

## ESP8266 ↔ EMQX [FROZEN]
- MQTT 3.1.1，**CleanSession=true**；Topic、QoS/retain 矩阵、envelope 按类型必填矩阵见 MQTT_PROTOCOL.md v1.2。
- QoS 1；仅 status retain。
- event_type/severity 注册表（11 项）与限频规则见 MQTT_PROTOCOL §6。
- Broker 地址和凭据必须配置化；ESP Client ID 唯一。
- ESP 命令处理顺序与错误码：device 闸门 1004（响应发布在网关自身 Topic）→ 白名单 1001 → 参数 1002 → 范围 1003；执行失败 1005；STM32 无响应 → ESP 生成 `timeout/1006`。
- ESP 串行处理命令（同一时刻 1 条），对 command_id 幂等。

## EMQX ↔ Qt [FROZEN]
- Qt 订阅 telemetry/status/event/response，发布 command；CleanSession=true，每次连接后重新订阅。
- 所有消息按 MQTT_PROTOCOL §3.3 的八步顺序校验（Topic → JSON → schema_version → message_id → device_id → type → 时间字段 → data）后才进入业务处理。
- **幂等范围**：telemetry、event、response 按 message_id 幂等；**status 不去重**（最后到达者为准）。
- 设备 `online/offline` 仅由 status 决定；STM32 失联经 `stm32_heartbeat_lost` 事件呈现。
- 核心业务不依赖 EMQX 私有 API。

## Qt 领域模型 [FROZEN 结构 / PENDING 头文件]
```cpp
struct MetricValue {
    QString key;      // DATA_SCHEMA §2 注册表键
    double value;     // 仅有效样本（已注册且在范围内）
    QString unit;
};

struct SensorData {
    QString sensorId;
    QString sensorType;       // "DHT22" | "BH1750" | 其他（UI 按未知类型展示）
    QString status;           // "ok" | "error" | "unavailable"
    int errorCode = 0;        // DATA_SCHEMA §5；status==ok 时恒为 0
    QString errorMessage;
    QList<MetricValue> metrics;  // status!=ok 时为空
    int rejectedMetricCount = 0; // status==ok 时因越界/未注册被拒收的 metric 数
};

struct TelemetryData {
    QString deviceId;
    QString messageId;
    quint32 sequence;                 // payload 业务序列（uint32）
    QDateTime deviceTimestampUtc;     // timestamp_utc_ms=null → 无效 QDateTime（不得 epoch 0）
    qint64 mcuUptimeMs = 0;
    QDateTime receivedAtUtc;
    QList<SensorData> sensors;
};

struct DeviceStatus {
    QString deviceId;
    QString state;                    // "online" | "offline"
    QString firmwareVersion;          // 空 = 未知（遗嘱消息）
    std::optional<qint64> wifiRssiDbm; // -128..0；无值 = 未知（遗嘱消息）
    bool brokerConnected = false;
    QDateTime receivedAtUtc;
};

struct DeviceEvent {
    QString deviceId;
    QString eventType;                // MQTT_PROTOCOL §6.1 ∪ DATABASE_SCHEMA §4.3 注册表
    QString severity;                 // "info" | "warning" | "error"
    QString message;
    QDateTime occurredAtUtc;
};

struct CommandRequest {
    QString deviceId;
    QString commandId;                // DATA_SCHEMA §1 ID 格式，Qt 生成
    QString command;                  // MQTT_PROTOCOL §8 白名单
    QVariantMap parameters;           // 键集必须与白名单完全一致
};

struct CommandResponse {
    QString commandId;
    QString result;                   // "success" | "rejected" | "error" | "timeout"
    int errorCode = 0;                // DATA_SCHEMA §5；result==success 时恒为 0
    QString message;
    QVariantMap applied;              // 仅 set_sampling_interval success
    QVariantMap data;                 // 仅查询类命令 success
};
```
- Infrastructure 在解析阶段完成归一化：`status=ok` 但越界/未注册的 metric 不进入 `metrics`，计入 `rejectedMetricCount`；**`sensor_error` 事件仅在越界时生成（未注册键仅记日志）**——口径与 DATA_SCHEMA §2 / DATABASE_SCHEMA §4.3 一致（ADR-0005 J7）。UI 拿到的 `metrics` 恒为可直接展示/入库的有效样本。
- `timestamp_utc_ms=null` 必须表示为无效 QDateTime，不得转换为 epoch 0。

## Qt Infrastructure → Business API [FROZEN 信号与方法集 / PENDING 实现细节]
```cpp
class MqttService : public QObject {
    Q_OBJECT
public:
    void connectToBroker(const MqttConfig& config);
    void disconnectFromBroker();
    void publishCommand(const QString& deviceId,
                        const CommandRequest& request);
signals:
    void telemetryReceived(const TelemetryData& data);
    void deviceStatusChanged(const DeviceStatus& status);
    void eventReceived(const DeviceEvent& event);
    void commandResponseReceived(const CommandResponse& response);
    void connectionStateChanged(bool connected);
    void errorOccurred(const AppError& error);
};
```
- 方法集与信号集 [FROZEN]；实现细节（内部线程模型、重连参数配置项名）由 Agent 03 提供，公开 API 形状不得变化。
- 所有信号跨线程传递值对象（按值/隐式共享拷贝），接收方不得持有内部指针。

Repository 建议（[PENDING] — Result/Page/AppError 的最终头文件由 Agent 03 提交并经 Agent 00 批准）：
```cpp
class TelemetryRepository {
public:
    Result<void> insertTelemetry(const TelemetryData& data);
    Result<Page<TelemetryData>> queryTelemetry(const TelemetryQuery& query);
};
```
约束：查询必须包含 device_id 与时间范围并强制分页上限；按 sensor_id + metric_key 的曲线查询经 `querySeries`（参数含二者，曲线以 `telemetry_messages` 时间范围驱动、按 `message_id` 连接，DATABASE_SCHEMA §3）；`TelemetryQuery` 的冻结形状以 API_USAGE §2 为权威（不含 sensor/metric 参数，XR-T04-T03-001 F2 对齐）；错误语义见下节。

## 命令生命周期与 UI 状态 [FROZEN]
- 命令状态机：`pending` → `success | rejected | error | timeout`（与 DATABASE_SCHEMA command_history.status 一致）。
- UI 至少呈现 pending/success/rejected/timeout 四态；`error` 可归并为失败展示但必须保留 error_code 细节（tooltip/详情）。
- Qt 命令超时判定默认 5000 ms（可配置），自发布起算；必须大于 ESP 最坏预算 4200 ms。超时后状态置 `timeout`；迟到的 response 仍记录但不再改变 UI 已呈现的终态，UI 可提示"迟到响应"。
- 无法关联任何 pending/历史命令的 response：仅记录，不驱动状态迁移。
- UI 约束（SHOULD）：同一设备存在 pending 命令时禁用发送入口；设备 `offline` 时禁用发送入口并提示。

## 错误语义 [FROZEN]
错误至少包含稳定 error code（DATA_SCHEMA §5 注册表）、人类可读 message、subsystem、是否可重试；不得只返回 bool 丢失诊断信息。AppError 的 error code 命名空间与 DATA_SCHEMA §5 分配范围一致（5xxx 由 Agent 03 使用）。

## UI 边界 [FROZEN]
UI 通过业务层接入；不创建 QMqttClient，不执行 SQL。命令 UI 显示 pending/success/rejected/timeout。单位始终显示；无效样本不得绘制为 0（`rejectedMetricCount>0` 的项显示为"无效"而非数值）。

## 变更记录
| 版本 | 日期 | 变更 |
|---|---|---|
| 1.2.2 | 2026-11-29 | §Repository 约束措辞与冻结权威（API_USAGE §2）对齐：TelemetryQuery 不含 sensor/metric 参数，按指标查询经 querySeries（XR-T04-T03-001 F2，REVIEW_M2-001 R3） |
| 1.2.1 | 2026-11-28 | Result/Page/AppError/DomainModels 头文件与 Repository 方法集转 FROZEN（ADR-0005 J4，提交稿批准）；sensor_error 事件口径措辞对齐（J7）；维护者指派：qt-app 根 CMakeLists=Agent 03、main.cpp=Agent 04（J5） |
| 1.2.0 | 2026-11-27 | 引用基线升 v1.2；DeviceStatus 以 std::optional 表示未知 RSSI（替换 0 哨兵）；SensorData 新增 rejectedMetricCount 与解析期归一化规则；CommandResponse 明确 applied/data 条件；幂等范围明确排除 status；命令超时与 ESP 预算的数值关系、无法关联 response 的处理（Q6）、UI 并发/离线约束；TelemetryQuery 须含 device_id 与连接条件 | ADR-0003 |
| 1.1.0 | 2026-11-27 | M0 冻结规范化 | ADR-0002 |
| 1.0.0 | 2026-11-27 | 初始契约 | — |
