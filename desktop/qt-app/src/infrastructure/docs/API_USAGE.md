# Qt Infrastructure → Business API 使用说明

**版本：** 0.3.1 | **Owner：** Agent 03 | **对应实现：** `desktop/qt-app/src/`（M1 交付；M1 审查后修订）
**头文件状态：** `MqttService` 方法/信号集、`Result/Page/AppError`、`DomainModels.h` 及 Repository 方法集与查询语义（§2/§6）**全部 [FROZEN]**（ADR-0005 J4，INTERFACE_CONTRACTS 升 1.2.1）。错误码 5003/5004/5005 已经 ADR-0005 J3 注册（DATA_SCHEMA v1.2.1 §5）。

## 1. 构建与测试（复现命令）

环境：VS2026 x64 开发提示符（或注入 `D:\BuildRequire\Qt\_src\msvc_env.sh` 所载 INCLUDE/LIB/PATH，工具集 14.52.36725）+ Qt kit `D:/BuildRequire/Qt/6.11.2/msvc2022_64`（已含自构建 Qt6Mqtt，见 O3 记录）。

**配方 A（审查/复现；仓库内全新构建）**——Agent 00 已按此独立复现（configure 7.8 s + build 34.7 s + ctest 7/7）：

```bat
cd /d E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\desktop\qt-app
cmake -G Ninja -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl ^
      -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH=D:/BuildRequire/Qt/6.11.2/msvc2022_64 ^
      -S . -B build
cmake --build build --parallel 8
ctest --output-on-failure          REM 7 个测试（含慢测，总计约 6–12 s）
```

**配方 B（日常增量开发；推荐）**——仓库内增量构建存在已知限制（见坑位④），
经 ASCII junction 规避：

```bat
:: 一次性创建 junction（已存在则跳过）
mklink /J D:\BuildRequire\qtapp_src ^
    "E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统\desktop\qt-app"

:: 全 ASCII 路径下 configure/build（相对或绝对路径均安全，regen 不崩）
cd /d D:\BuildRequire
cmake -G Ninja -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl ^
      -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH=D:/BuildRequire/Qt/6.11.2/msvc2022_64 ^
      -S qtapp_src -B Qt/_src/qtapp-build
cmake --build Qt/_src/qtapp-build --parallel 8

:: ctest：junction 构建必须先设置仓库根环境变量（见坑位⑤）
set SIO_REPO_ROOT=E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统
D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe --output-on-failure ^
    --test-dir D:\BuildRequire\Qt\_src\qtapp-build
```

坑位备忘（必读）：
① 必须**先 cd 再用相对路径**（vcvars 环境 + 中文绝对路径作 cmake `-S/-B` 参数会触发启动崩溃 0xC0000409——Agent 00 独立复现，CR-T03-1 勘误）；
② `-DCMAKE_C/CXX_COMPILER=cl` 必须显式；
③ 工具集必须 14.52；
④ **仓库内增量构建限制**：CMake（重）生成后的 build 目录，一旦 ninja 触发 `--regenerate-during-build`（如 CMakeLists 变更），会以内嵌的中文绝对路径重跑 cmake → 同样崩溃。规避：删除 `build/` 重新全新 configure（配方 A），或改用配方 B；
⑤ **junction 构建跑 ctest 须设 `SIO_REPO_ROOT` 环境变量**：测试以编译期宏推导仓库根（`tests/../../..`），跨 junction 根回溯会失效（且 cmake 的 `get_filename_component(... REALPATH)` 实测不解析 Windows junction）；测试进程运行时优先读该环境变量（`vectorPath()/repoRoot()`），in-repo 构建（配方 A）无需设置。
详见 O3 记录 §3。

> **告警基线（CR-T03-2，2026-11-28）**：产品与测试全量构建 **0 告警**（M1 审查记录的 18 条——C4267×6/C4834×5/C4996×6/C4100×1——已全部清理：qsizetype 显式窄化、[[nodiscard]] 显式弃置、QTimeZone::utc() 替换弃用重载、移除未用参数）。回归基线：新增告警须在合并前清零或在构建文档声明豁免。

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
class CommandRepository   { /* insertPending / completePending / markTimeout / timeoutAllPending / appendLateResponse / find / query / pendingCount；timeoutAllPending 由应用装配层在启动迁移后调用一次（启动恢复，XR-T04-T03-001 F1）*/ };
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
  - **顺序注（XR-T04-T03-001 F3，R4 裁决）**：`publishCommand` 内先做 pending 软上限检查（超限 → 5004，不做参数校验），后做白名单/键集/范围校验（1001/1002/1003）。语义：5004 是"不允许发布"的本地闸门，先于一切命令归因；UI 侧发送闸门（1 条/设备）使该顺序实际不可达。
  - **detail 关联（F4 裁量，已落地）**：上述异步发布类错误（5004/1001/1002/1003）的 `AppError.detail` 附带 `command_id`（及 device_id/command 或 topic），UI 可据此关联命令卡片。
- MQTT 收包校验失败**不产生 AppError**：按 MQTT §3.3 丢弃 + WARNING 日志 + 计数；仅 schema_version 失败额外落一条 `schema_mismatch` 事件（device 取 Topic 段，Topic 亦不合法时仅日志）。

## 5. 数据流与时序（Business 视角）

1. **连接与订阅（CR-T03-8）**：`connectToBroker(cfg)` → `connectionStateChanged(true/false)`；断线按配置指数退避（1s×2 上限 60s）。每次连接成功（CleanSession=true）后重新订阅，**订阅以 SUBACK 为准**：4 个过滤器全部收到 SUBACK（`QMqttSubscription::Subscribed`）才记录 `订阅已完成（4/4 SUBACK 确认）`；5 s 内未全部确认 → WARNING（逐个过滤器打印 `SubscriptionPending/Error` 状态）→ 断开重连并重新订阅，直到确认为止。旧订阅对象在 CONNACK 清表之后、创建新订阅之前同步回收（避免析构时按 topic 误取消新订阅，见 RPT-T03-007）。
2. **遥测**：worker 管线 = 八步校验 → message_id 幂等（telemetry/event/response；**status 不去重**）→ 归一化 → 单事务入库（设备/传感器自动注册 + messages + values + 已限频事件）→ 发 `telemetryReceived`。**信号先落库后发**；落库失败仍发实时信号并另发 `errorOccurred(5002)`。
3. **状态**：`deviceStatusChanged`；设备行 upsert + `device_status_changed` 事件（状态变化时）。
4. **命令**：`publishCommand(deviceId, request)`——deviceId 以参数为准；`commandId` 为空时基础设施生成（32 位十六进制，DATA_SCHEMA §1）；先校验（ID/白名单/键集精确匹配 → 失败经 `errorOccurred` 1001/1002/1003，**不发布**）→ 落 `pending` → QoS1 发布。同设备 pending 超过软上限（默认 16）→ `errorOccurred(5004)` 拒发。
   - 顺序注：pending 软上限（5004）检查先于参数校验（1001/1002/1003）——见 §4 顺序注；两路径的 `errorOccurred.detail` 均附 command_id。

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

- `AppConfig::load(cliPath)`：显式 INI → 标准配置位置（Windows = `%LOCALAPPDATA%\stm32-iot\qt-app\qt-app.ini`）。**找不到 INI 时不再静默回退**：直接报错（`5003`，消息含所查路径与处置），**唯一例外**是四个环境变量 `SIO_BROKER_HOST` / `SIO_BROKER_PORT`（须为 1–65535 整数）/ `SIO_BROKER_USERNAME` / `SIO_BROKER_PASSWORD` **齐全**——此时无需 INI 即可启动（`cfg.iniPath` 记为「(环境变量，无 INI 文件)」）。缺任意一个 → 仍报错，并在消息中点名缺项。INI 存在时环境变量仍覆盖 broker 段。
- 样例：`desktop/qt-app/config/qt-app.ini.example`。**凭据不进 Git**（默认路径在仓库外；密码日志经 `maskSecret` 掩码）。
- 关键默认值与校验：keepAlive 15–120 s；commandTimeoutMs 必须 >4200（默认 5000）；重连 1s×2 上限 60s；clientId 每次启动重新生成（`desktop_<8hex>`）。

## 8. 提交审批项处置结果（ADR-0005 J2–J7，全部关闭）

| 原提交项 | 处置 |
|---|---|
| `common/AppError.h`、`Result.h`、`Page.h` | **转 FROZEN**（ADR-0005 J4） |
| `domain/DomainModels.h` 打包方式（namespace sio + metatype + operator==） | **批准**（ADR-0005 J4） |
| Repository 方法集与查询语义 | **按 §2/§6 冻结**（ADR-0005 J4；INTERFACE_CONTRACTS 升 1.2.1） |
| 错误码 5003/5004/5005 | **已注册**（ADR-0005 J3 → DATA_SCHEMA v1.2.1 §5） |
| `qt-app/CMakeLists.txt` 维护者 | **指派 Agent 03**（ADR-0005 J5） |
| `src/main.cpp` 维护者 | **指派 Agent 04**（接管装配时起，ADR-0005 J5） |
| Qt 6.11.2 替代字面"Qt 6.0"基线 | **追认**（ADR-0005 J2；安全补丁升版走 minor ADR） |
| schema_version 主版本字符串比较 | **追认为裁决**（ADR-0005 J6） |
| sensor_error 事件口径 | **确认现行实现正确**（ADR-0005 J7） |

## 9. 已知限制与风险

- telemetry/event 的 message_id 幂等：telemetry 有库主键持久兜底；event/response 为**会话内内存 LRU**（8192 条）——CleanSession=true 保证不跨会话重投（MQTT §1），跨重启的 event 重复在 V1.0 协议下不可达。
- sensor_error 限频状态为进程内存态：重启后窗口重置（尽力而为的通知语义，不属数据通道）。
- WAL：进程级异常退出恢复已实测（tst_wal_recovery）；OS 崩溃/断电级属 HARDWARE/Soak（R5，NOT_RUN）。
- sequence 跳号仅统计丢失（日志），无插补、无事件（协议规定仅统计）。
## 10. 接收/入库诊断探针（CR-T03-7，2026-12-08）

`infrastructure/diagnostics/IngestStats.h` —— 进程级、线程安全的计数探针，用于区分「没收到 / 收到被丢弃 / 写库失败」三类运行期状态：

```cpp
#include "infrastructure/diagnostics/IngestStats.h"
const sio::IngestStatsSnapshot s = sio::IngestStats::instance().snapshot();
// s.received / s.droppedValidation / s.droppedDuplicate /
// s.ingestedMessages / s.ingestedRows / s.ingestFailed /
// s.consecutiveIngestFailures / last*UtcMs
const bool stalled = sio::IngestStats::instance().ingestStalled(nowMs, 120000);
```

- **线程约束**：任意线程可调用（内部 `std::atomic` 无锁）；`snapshot()` 为逐字段读，并发下允许近似一致，**不得**用于精确对账。
- **语义**：`received` 在 `onMessage` 入口计数（先于校验）；`droppedValidation`/`droppedDuplicate` 分列；`ingestedRows` 为实际写入的行数（遥测按指标行计，status/event/response 各 1）。
- **日志**：MQTT 工作线程每 60 s 写一条 `接收统计：…`（INFO）；`ingestStalled` ≥2 min 或「已连接 ≥3 min 零消息」写 WARNING（节流 120 s）。
- **界面**：主窗口状态栏常驻 `收 N · 丢弃 M · 入库 K 条/R 行 · 失败 F`，停滞时变红提示（presentation 侧，Agent 04 复核中）。
- **配置取证**：启动首行日志含生效 INI 路径；`DatabaseManager` 构造记为最终**绝对**库路径 + 进程工作目录；`AppConfig::load` 把相对 `database.path`/`logging.file` 锚定到 `applicationDirPath()`，未配置日志文件时默认写 `%LOCALAPPDATA%/stm32-iot/qt-app/logs/qt-app.log`（显式 `file=` 空值仍为仅控制台）。

