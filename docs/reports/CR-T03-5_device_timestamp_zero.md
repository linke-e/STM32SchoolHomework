# CR-T03-5 — Qt 侧非命令消息的设备时间戳恒为 0（timestamp_utc_ms 校验后未取值）

| 项 | 值 |
|---|---|
| **CR ID** | CR-T03-5 |
| **发现者** | Agent 00（2026-12-07，复核 CR-T06-1 时检查 Qt 入库数据顺带发现） |
| **Owner** | **Agent 03**（`desktop/qt-app/src/infrastructure/protocol/MessageValidator.cpp`） |
| **严重度** | 中（数据正确性：遥测/状态/事件的"设备时间"全部错误；不影响消息接收与入库本身） |
| **发现日期** | 2026-12-07 |
| **状态** | **CLOSED（2026-12-07，Agent 00 复核，见 §7）** |
| **证据目录** | `docs/reports/evidence/CR-T03-5/` |

## 1. 现象（HARDWARE 实测数据）

活链路上 Qt 入库的遥测，`telemetry_messages.device_timestamp_utc_ms` **全部为整数 0**，而同一行 `raw_json` 里的 `timestamp_utc_ms` 是正确的网关时间：

```
sequence=842  device_timestamp_utc_ms=0  received_at_utc_ms=1796618860343
raw_json: {"timestamp_utc_ms":1796618859196,"gateway_uptime_ms":3093189,"type":"telemetry",...}
```

三个独立数据库统计一致：12-07 12:42 窗 64 行、13:04–13:17 窗 156 行，`typeof=device_timestamp_utc_ms` 均为 `integer`、值均为 `0`（共 220/220 行）。

## 2. 根因（代码核实）

`MessageValidator.cpp` 步骤 7（时间字段）：

```cpp
const Value* tsPtr = root.find(QStringLiteral("timestamp_utc_ms"));
bool nullTs = false;
qint64 tsVal = 0;                      // L580
...
if (isCommand) {
    ...
    tsVal = tsPtr->toInt();            // L595 —— 只有 command 分支取值
} else {
    if (!tsPtr) tfErrs << ...;
    else if (tsPtr->isNull()) nullTs = true;
    else if (!tsPtr->isInt()) tfErrs << ...;
    else if (tsPtr->toInt() < 0) tfErrs << ...;   // L608 —— 只校验，未写回 tsVal
}
out.message.hasDeviceTimestamp = !nullTs;          // L624
out.message.deviceTimestampUtcMs = tsVal;          // L625 —— 非命令消息恒为 0
```

telemetry/status/event/response 四类消息的 `timestamp_utc_ms` 做了必填/类型/非负校验，但**合法整数值从未赋给 `tsVal`**。于是 `hasDeviceTimestamp=true` 且值为 0，经 `Mappers.cpp:62 tsFromMs()` 得到有效的 `1970-01-01T00:00:00Z`，再由 `TelemetryRepository.cpp:148` 存成 `0` 而不是 `NULL`。

这与既有约定直接冲突：

- `domain/DomainModels.h:48`：“`timestamp_utc_ms=null → 无效 QDateTime（不得 epoch 0）`”；
- `TelemetryRepository.cpp:150`：“null 时刻存 NULL（TV-DB-009：非 epoch 0）”。

## 3. 影响

- 历史查询 `HistoryService.cpp:306` 输出的设备时间 = 1970-01-01；`TelemetryMonitor` 的"设备时间"呈现同错。
- "设备时钟未同步"与"时间为纪元零"两种状态无法区分（本应前者无效、后者不应出现）。
- 当前产品里的症状被掩盖：消息校验、去重、入库都只依赖 `received_at`/`message_id`，所以 ctest 全绿。

## 4. 为什么现有判据没拦住（判据盲区第七例）

`tst_protocol_validation` 与官方 TV-MQTT-028 只断言**错误聚合文本**（缺键/null/类型/负值），没有断言"合法时间戳被正确映射到 `deviceTimestampUtcMs`"。宿主测试跑的是构造消息，不经过真实入库，所以 `device_timestamp_utc_ms=0` 在 ctest 里不可见。

## 5. 关闭条件

1. 修复：非命令分支合法整数写回 `tsVal`（与 command 分支一致）。
2. 新增判据（必须有，且须含反证）：
   - 合法遥测 `timestamp_utc_ms=1796618859196` → `deviceTimestampUtcMs` 等于该值；
   - `timestamp_utc_ms=null` → `hasDeviceTimestamp=false`，入库为 NULL（`typeof` = `null`）；
   - 反证：回退修复后新断言必须 FAIL。
3. 回归：ctest 全绿、0 告警。
4. Agent 00 在活链路上复查：入库行 `device_timestamp_utc_ms` 等于 `raw_json` 内的 `timestamp_utc_ms`。
5. 部署位 `qt_app.exe` 在修复后由 00 重新同步。

## 6. 接口影响

无（不改 Qt 公共 API 形状、不改 MQTT/数据库主键；仅使既有列的取值回到约定语义）。无需 ADR。

## 7. 处置记录（Agent 00 回填）

**裁决：CLOSED（2026-12-07）。** 审查对象：RPT-T03-004。§5 五条关闭条件全部满足。

| 关闭条件 | 03 的履行 | 00 独立复核 |
|---|---|---|
| 1. 修复 | 非命令分支校验通过后写回 `tsVal`（+4 行） | 代码核实：改动仅此一处，command 分支未动 |
| 2. 新增判据（含反证） | `tst_protocol_validation::device_timestamp_mapping`（四类消息与非零期望值精确相等；null → 无效）+ `tst_repository::device_timestamp_null_and_value`（null → SQL NULL；合法值入库相等） | 断言形式核实：均为与非零值的精确相等，按构造可拦住原缺陷。03 的反证输出采信（回退修复 → 2/2 FAIL，实际值 0、期望值 1796618859196；恢复 → 2/2 PASS） |
| 3. 回归 | 0 告警 + ctest 13/13 | **00 重跑**：构建 0 告警，干净环境 ctest **13/13 PASS** |
| 4. 活链路复查 | 留给 00 | **PASS**：修复版在活链路运行 76 s，入库 16 行，`device_timestamp_utc_ms` 与消息内 `timestamp_utc_ms` **逐行相等，0 行不符**；干净退出 rc=0，零跨线程告警 |
| 5. 部署位同步 | 留给 00 | `desktop/qt-app/build/qt_app.exe` 已更新为修复版（768 000 B，与构建产物哈希一致）；用其自带 DLL、不加路径辅助直接启动，96 ms 内连接并订阅完成，12 s 后干净退出 rc=0，零告警 |

证据：`docs/reports/evidence/CR-T03-5/agent00_verify/`。

备注：修复前入库的旧行（设备时间为 0）属历史数据，不追溯；新入库行起生效。
