# Qt Infrastructure → Business API 使用说明

**版本：** 0.3.0 | **Owner：** Agent 03 | **对应实现：** `desktop/qt-app/src/`（M1 交付）
**头文件状态：** `MqttService` 方法/信号集与领域模型结构 [FROZEN]（INTERFACE_CONTRACTS v1.2）；`Result/Page/AppError` 头文件与下述 PENDING 约定为 Agent 03 提交稿，**待 Agent 00 批准转 FROZEN**。

## 1. 构建与测试（复现命令）

环境：VS2026 x64 开发提示符（或注入 `D:\BuildRequire\Qt\_src\msvc_env.sh` 所载 INCLUDE/LIB/PATH，工具集 14.52.36725）+ Qt kit `D:/BuildRequire/Qt/6.11.2/msvc2022_64`（已含自构建 Qt6Mqtt，见 O3 记录）。

```bat
cd /d E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\desktop\qt-app
cmake -G Ninja -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl ^
      -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH=D:/BuildRequire/Qt/6.11.2/msvc2022_64 ^
      -S . -B build
cmake --build build --parallel 8
ctest --output-on-failure          REM 7 个测试（含慢测，总计约 12 s）
```

坑位备忘（必读）：① 必须**先 cd 再用相对路径** `-S . -B build`（vcvars 环境 + 中文绝对路径参数会触发 cmake 启动崩溃）；② `-DCMAKE_C/CXX_COMPILER=cl` 必须显式；③ 工具集必须 14.52。详见 O3 记录 §3。

## 2. 公共 API 一览（Business/Presentation 只允许使用这些入口）

```cpp
namespace sio {

class MqttService : public QObject {          // [FROZEN 形状]
public:
    MqttService(DatabaseManager& db, QObject* parent = nullptr);
    void connectToBroker(const MqttConfig& config);
    void disconnectFromBroker();
    void publishCommand(const QString& deviceId, const CommandRequest& request);
signals:
    void telemetryReceived(const TelemetryData&);
    void deviceStatusChanged(const DeviceStatus&);
    void eventReceived(const DeviceEvent&);
    void commandResponseReceived(const CommandResponse&);
    void connectionStateChanged(bool connected);
    void errorOccurred(const AppError&);
};

// 同步查询/写入入口（Repository；PENDING 头文件，形状如代码）
class TelemetryRepository { /* insertTelemetry / queryTelemetry / querySeries / queryValueRows */ };
class DeviceRepository    { /* touchFromGateway / registerIfMissing / applyStatus / listDevices / sensorsOf / find */ };
class EventRepository     { /* insert / insertMqttEvent / query */ };
class CommandRepository   { /* insertPending / completePending / markTimeout / timeoutAllPending / appendLateResponse / find / query / pendingCount */ };
class DatabaseManager     { /* connection(purpose) / openStandalone / checkpointOnExit / setBackupDir */ };
class MigrationRunner     { /* runToLatest */ };
class AppConfig           { /* load(explicitIniPath) → Result<AppConfig> */ };
class Logger              { /* init(Options) / log(level, subsystem, msg) */ };
}
```

## 3. 线程约束（强制）

1. **MqttService** 在其构造线程上调用全部公共方法（通常主线程）。内部实现运行于独立工作线程；六类信号均为值语义跨线程投递（queued），**接收方不得持有内部指针**。
2. **QSqlDatabase 不跨线程共享**（AGENTS.md）：每线程通过 `DatabaseManager::connection(purpose)` 获取本线程专属连接（内部按线程缓存连接名）；连接在其创建线程退出时自动清理。
3. Repository 是轻对象（可每处现建），实际线程亲和性由 `connection()` 决定；UI 线程只允许带 LIMIT 的短查询，历史大查询/CSV 导出放到工作线程（DATABASE_SCHEMA §7）。
4. 领域类型已 `qRegisterMetaType`（MqttService 构造时幂等注册），queued 投递无需 Business 再注册。

## 4. 错误语义

- 同步入口统一返回 `Result<T>`：`isOk()` / `value()` / `error()`；`Result<void>` 同形。**不得以 bool 丢失诊断**。
- `AppError{ code, message, subsystem, retryable, detail }`：
  - code 取 DATA_SCHEMA §5 注册码：`1001/1002/1003`（命令校验拒绝）、`4002`（MQTT 连接类错误，具体 ClientError 进 detail）、`5001`（打开失败）、`5002`（写入失败/迁移失败）。
  - 本地新增未注册码（5xxx 段，Agent 03，**待 ADR 登记**）：`5003` config_invalid、`5004` mqtt_publish_failed、`5005` migration_failed（对外事件仍按 §6 记 db_write_failed）。接收方按 DATA_SCHEMA §5 规则处理未注册码（记录、不改变枚举判定）。
- 异步错误经 `errorOccurred(AppError)` 上报；错误同时进分级日志（subsystem 前缀 `infra.*`）。
- MQTT 收包校验失败**不产生 AppError**：按 MQTT §3.3 丢弃 + WARNING 日志 + 计数；仅 schema_version 失败额外落一条 `schema_mismatch` 事件（device 取 Topic 段，Topic 亦不合法时仅日志）。

## 5. 数据流与时序（Business 视角）

1. **连接**：`connectToBroker(cfg)` → `connectionStateChanged(true/false)`；断线按配置指数退避（1s×2 上限 60s）；每次连接成功后自动重新订阅（CleanSession=true）。
2. **遥测**：worker 管线 = 八步校验 → message_id 幂等（telemetry/event/response；**status 不去重**）→ 归一化 → 单事务入库（设备/传感器自动注册 + messages + values + 已限频事件）→ 发 `telemetryReceived`。**信号先落库后发**；落库失败仍发实时信号并另发 `errorOccurred(5002)`。
3. **状态**：`deviceStatusChanged`；设备行 upsert + `device_status_changed` 事件（状态变化时）。
4. **命令**：`publishCommand(deviceId, request)`——deviceId 以参数为准；`commandId` 为空时基础设施生成（32 位十六进制，DATA_SCHEMA §1）；先校验（ID/白名单/键集精确匹配 → 失败经 `errorOccurred` 1001/1002/1003，**不发布**）→ 落 `pending` → QoS1 发布。同设备 pending 超过软上限（默认 16）→ `errorOccurred(5004)` 拒发。
5. **命令状态机**（UI 呈现契约）：
   - response 到达且可关联 → `commandResponseReceived(result=success|rejected|error)` + 库内终态迁移；
   - 本地超时（默认 5000 ms，自发布起算，配置必须 >4200）→ 合成 `commandResponseReceived(result=timeout, error_code=1006)` + 库内置 timeout；
   - 迟到 response → 库内 `response_json` 追加 + **仍发** `commandResponseReceived`（UI 可提示"迟到响应"，不得改变已呈现终态）；
   - 无法关联的 response → 仅日志，不发信号、不入库。
6. **应用退出**：主线程 `db.checkpointOnExit()`（WAL 收尾），MqttService 析构自动停线程。

## 6. 查询 API 语义

- 所有查询**必须**提供 device_id + 时间范围（from/to，毫秒 UTC）；`limit` 缺省 1000、钳制上限 10000（`sio::kDefaultPageLimit/kMaxPageLimit`）。
- 分页为**游标式**（DESC：新→旧）：下一页传 `cursorUtcMs = page.nextCursorUtcMs` 与 `cursorMessageId/Num = page.nextCursor*`；`hasMore` = 本页取满 limit。
- `queryTelemetry` 返回重建的 `TelemetryData`（经 raw_json 重放校验+归一化，与入库 values 一致；越界 metric 不在 metrics 中）；`querySeries` 为曲线点流（时间驱动 + message_id 连接，索引路径已实测无 SCAN）；`queryValueRows` 供 CSV 批量导出（每批 ≤ limit）。
- 事件查询支持 typeFilter；命令查询支持 statusFilter。

## 7. 配置与凭据

- `AppConfig::load(cliPath)`：显式 INI → `%APPDATA%/stm32-iot/qt-app.ini` → 内置默认；broker 段可被环境变量 `SIO_BROKER_HOST/PORT/USERNAME/PASSWORD` 覆盖。
- 样例：`desktop/qt-app/config/qt-app.ini.example`。**凭据不进 Git**（默认路径在仓库外；密码日志经 `maskSecret` 掩码）。
- 关键默认值与校验：keepAlive 15–120 s；commandTimeoutMs 必须 >4200（默认 5000）；重连 1s×2 上限 60s；clientId 每次启动重新生成（`desktop_<8hex>`）。

## 8. PENDING 项清单（随本包提交 Agent 00 批准）

| 项 | 现状 | 批准后动作 |
|---|---|---|
| `common/AppError.h`、`common/Result.h`、`common/Page.h` | PENDING（结构见代码；错误码/游标分页/钳制常量如本文档） | 转 FROZEN |
| `domain/DomainModels.h`（struct 形状 FROZEN） | 外加 namespace `sio`、metatype 声明、相等比较 | 确认打包方式 |
| Repository 方法集与查询语义 | PENDING（§6） | 转 FROZEN |
| 错误码 5003/5004/5005 | 未注册（按 DATA_SCHEMA §5 未注册码规则使用） | 经新 ADR 正式登记（编号顺延，ADR-0004 已被占用） |
| `src/main.cpp`（最小引导）与 `desktop/qt-app/CMakeLists.txt`（qt-app 根构建文件） | Agent 03 临时创建 | 请 Agent 00 指派正式维护者 |
| Qt 6.11.2 替代字面"Qt 6.0"基线 | O3 记录 §1 | 请 Agent 00 确认/ADR 追认 |

## 9. 已知限制与风险

- telemetry/event 的 message_id 幂等：telemetry 有库主键持久兜底；event/response 为**会话内内存 LRU**（8192 条）——CleanSession=true 保证不跨会话重投（MQTT §1），跨重启的 event 重复在 V1.0 协议下不可达。
- sensor_error 限频状态为进程内存态：重启后窗口重置（尽力而为的通知语义，不属数据通道）。
- WAL：进程级异常退出恢复已实测（tst_wal_recovery）；OS 崩溃/断电级属 HARDWARE/Soak（R5，NOT_RUN）。
- sequence 跳号仅统计丢失（日志），无插补、无事件（协议规定仅统计）。
