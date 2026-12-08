# MQTT Protocol — ESP8266 / EMQX / Qt

**版本：** 1.2.1 | **协议：** MQTT 3.1.1 | **修订日期：** 2026-12-08

> 变更记录见文末 §12。v1.1 → v1.2 依据 ADR-0003。v1.2 → v1.2.1 依据 ADR-0008（网关发布的消息改为 QoS 0）。错误码、ID 格式的唯一权威来源是 DATA_SCHEMA.md。

## 1. 连接约定
- ESP Client ID：`gateway_<device_id>`，全局唯一。
- Qt Client ID：`desktop_<random_suffix>`，随机后缀 ≥6 字符，每次启动重新生成。
- **CleanSession = true（两端，冻结）**：不使用持久会话；Broker 不为离线客户端排队 QoS 1 消息。由此保证：① 离线期间的 command 不会被延迟到重连后执行（由 Qt 超时呈现）；② 接收端不会收到跨会话的乱序重投。代价是客户端每次连接后必须重新订阅。
- Keep Alive：默认 30 秒，可配置范围 15–120 秒。
- ESP LWT：status Topic，payload 为 `state=offline` 的完整 status envelope（§5），QoS 1，retain=true。遗嘱在连接时注册，其 `message_id` 每次连接必须新生成（一次会话内固定）。
- 成功连接后发布 retained `online` status。
- **状态刷新**：ESP 在线期间每 60 秒（可配置 10–3600 秒）发布一次 retained status（`state=online`，携带当前 RSSI）。
- ESP 使用 PC 局域网 IP 连接 Broker；禁止将 localhost/127.0.0.1 当作 PC Broker 地址。

## 2. Topic
根前缀：`iot/v1/devices/{device_id}/`

| Topic | 方向 | QoS / retain | 用途 |
|---|---|---|---|
| `.../telemetry` | ESP→Qt | 0 / 不 retain | 遥测 |
| `.../status` | ESP→Qt | 0 / retain | 在线状态 |
| `.../event` | ESP→Qt | 0 / 不 retain | 网关/链路事件 |
| `.../command` | Qt→ESP | 1 / 不 retain | 命令 |
| `.../response` | ESP→Qt | 0 / 不 retain | 命令响应 |

**QoS 的取值（ADR-0008，2026-12-08）**：网关发布的四类消息（遥测、状态、事件、应答）使用 QoS 0，遗嘱消息和 Qt 下发的命令使用 QoS 1。原设计为全部 QoS 1；网关固件从首次交付起实际按 QoS 0 发布，2026-12-08 核对时发现，经项目负责人确认后修改本表，使协议与实物一致。这样取舍的理由：Broker 在局域网内，9 小时连续运行测试（6484 帧遥测）没有丢帧；网关的资源有限，在发布路径上增加等待确认的流程会带来栈溢出的风险（CR-T02-7）。Qt 端仍按 message_id 去重（§10）。

`device_id` 必须匹配 DATA_SCHEMA §1 的 ID 格式。Qt 可订阅 `iot/v1/devices/+/telemetry` 等通配符，但必须按根前缀过滤收到的 Topic。V1.0 实际只部署一个设备，实现不得硬编码单设备假设。

## 3. 通用 Envelope

### 3.1 字段约束（冻结）
| 字段 | 类型 | 约束 |
|---|---|---|
| schema_version | string | 必须匹配 `^[0-9]+\.[0-9]+$`；当前 `"1.0"`；兼容判定见 DATA_SCHEMA §6 |
| message_id | string | 必须匹配 `^[A-Za-z0-9_-]{1,64}$`；同一 `device_id` 内唯一；同一业务消息重发时保持不变；推荐小写 UUIDv4 |
| device_id | string | 符合 ID 格式；接收方发现与 Topic 内 device_id 不一致必须丢弃该消息并记录 |
| type | string | 枚举：`telemetry` \| `status` \| `event` \| `command` \| `response`；必须与发布 Topic 的末段一致，不匹配必须丢弃并记录 |
| timestamp_utc_ms | int \| null | NTP 同步后的 UTC Unix 毫秒；未同步必须为 `null`，不得伪造 |
| gateway_uptime_ms | uint32 | ESP8266 上电后的单调毫秒数 |
| data | object | 结构由 type 决定，见 §4–§7 |

### 3.2 按类型的必填矩阵（冻结）
v1.1 的"七字段全部必填"与 §7 command/response 示例相互矛盾，v1.2 以本表为准：

| 字段 | telemetry | status | event | response | command |
|---|---|---|---|---|---|
| schema_version / message_id / device_id / type | 必填 | 必填 | 必填 | 必填 | 必填 |
| timestamp_utc_ms | 必填（int \| null） | 必填（int \| null） | 必填（int \| null） | 必填（int \| null） | **必填（int：Qt 生成命令时刻的本机 UTC ms）** |
| gateway_uptime_ms | 必填 | 必填 | 必填 | 必填 | **不得携带**（非网关产生） |
| data | 必填 | 必填 | 必填 | 仅查询类命令的 success 响应必填；其余响应不得携带 | **不得携带**（参数在顶层 `parameters`） |
| 类型专属字段 | — | — | — | `command_id`、`result`、`error_code`、`message` 必填；`applied` 见 §7.2 | `command_id`、`command`、`parameters` 必填 |

- 网关产生的四类消息（telemetry/status/event/response）共用同一 envelope 构造路径，均携带两个时间字段。
- "不得携带"的字段若出现，接收方忽略。

### 3.3 接收校验顺序（冻结）
Qt 与 ESP 对每条收到的消息必须依次完成以下校验，任一步失败即丢弃并记录（Qt 记日志；ESP 记 WARNING 日志与计数），不进入业务处理：

1. Topic 合法（根前缀、device_id 格式、末段为五者之一）；
2. JSON 可解析且顶层为 object；
3. schema_version 缺失 / 格式非法 / 主版本不同 → 拒绝，并记 `schema_mismatch`（error）；
4. message_id 格式；
5. device_id 格式，且与 Topic 段一致；
6. type 属于枚举，且与 Topic 末段一致；
7. 该类型的时间字段（§3.2）；
8. `data` / 类型专属字段校验（§4–§7）。

未知可选字段：envelope 层与 data 层的未知键一律忽略。

## 4. Telemetry
```json
{
  "schema_version":"1.0",
  "message_id":"a6a0c5b8-0000-4000-8000-000000000001",
  "device_id":"stm32_001",
  "timestamp_utc_ms":1795750000000,
  "gateway_uptime_ms":123456,
  "type":"telemetry",
  "data":{
    "sequence":1001,
    "mcu_uptime_ms":1234567,
    "sensors":[
      {"sensor_id":"sensor_001","sensor_type":"DHT22","status":"ok",
       "values":{"temperature_c":25.6,"humidity_rh":62.3}},
      {"sensor_id":"sensor_002","sensor_type":"BH1750","status":"ok",
       "values":{"illuminance_lux":350.5}}
    ]
  }
}
```
`data` = UART TELEMETRY payload 去掉 `device_id`、`uptime_ms` 更名为 `mcu_uptime_ms`，其余原样透传（字段约束见 UART_PROTOCOL §4.1）。

## 5. Status
```json
{"schema_version":"1.0","message_id":"UUID","device_id":"stm32_001",
 "timestamp_utc_ms":null,"gateway_uptime_ms":123456,"type":"status",
 "data":{"state":"online","firmware_version":"1.0.0","wifi_rssi_dbm":-58,"broker_connected":true}}
```

| data 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| state | string | 是 | `online` \| `offline` |
| firmware_version | string \| null | 键必填 | 遗嘱中为 `null` |
| wifi_rssi_dbm | int \| null | 键必填 | 取值范围 −128..0；未知为 `null` |
| broker_connected | bool | 是 | 遗嘱中为 `false` |

**status 处理规则（冻结）**：
- Qt **不得**对 status 做 message_id 去重（遗嘱在一次会话内 message_id 固定；去重会吞掉第二次掉线）。status 以**最后到达者为准**；其处理本身幂等。顺序安全性由 CleanSession=true（§1）保证。
- status 表达"当前在线状态快照"；链路变化过程用 event 表达。
- status、telemetry、response 均可触发设备的 `last_seen_utc_ms` 更新；设备 `online/offline` 仅由 status 决定。

## 6. Event
```json
{
  "schema_version":"1.0",
  "message_id":"UUID",
  "device_id":"stm32_001",
  "timestamp_utc_ms":1795750000000,
  "gateway_uptime_ms":123456,
  "type":"event",
  "data":{
    "event_type":"mqtt_disconnected",
    "severity":"error",
    "message":"broker connection lost"
  }
}
```

| data 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| event_type | string | 是 | §6.1 注册表；未注册值接收方拒绝并记录 |
| severity | string | 是 | `info` \| `warning` \| `error`；**必须等于** §6.1 注册表值 |
| message | string | 是 | 1..256 个字符，人类可读说明 |

事件只描述网关/链路状态，不得携带传感器业务数据。

### 6.1 event_type 注册表（V1.0 冻结；新增必须经 ADR）
| event_type | severity | 触发方 | 触发条件 |
|---|---|---|---|
| gateway_started | info | ESP | 固件启动、MQTT 连接建立完成 |
| wifi_connected | info | ESP | Wi-Fi 关联成功（断开后恢复也发） |
| wifi_disconnected | error | ESP | Wi-Fi 断开 |
| mqtt_connected | info | ESP | Broker 连接成功（断开后恢复也发） |
| mqtt_disconnected | error | ESP | Broker 连接断开 |
| stm32_heartbeat_lost | error | ESP | 超过 `heartbeat_timeout_ms`（默认 30000）未收到合法 HEARTBEAT，见 §9 |
| stm32_heartbeat_recovered | info | ESP | 心跳恢复 |
| uart_error_rate_high | warning | ESP | §6.2：60 秒窗口内 UART 错帧数 ≥10 |
| uart_error_rate_recovered | info | ESP | §6.2：此前处于 high，本窗口错帧数 <10 |
| publish_failed | warning | ESP | 一条消息达到客户端最大重试仍未发布成功 |
| schema_mismatch | error | ESP / Qt | 收到 schema_version 不兼容的消息 |

### 6.2 限频与窗口规则（冻结）
- **限频适用集**：`stm32_heartbeat_lost`、`uart_error_rate_high`、`publish_failed`。同一 event_type 距上次发布**不足 60000 ms** 的新触发被抑制（≥60000 ms 可再次发布）。
- 成对的 `*_recovered` 事件不受限频，并复位对应 lost 类型的限频状态。
- **UART 错帧率**：ESP 每 60 秒评估一次滚动窗口，错帧数取 ESP **自身接收侧**解析器的 `crc_errors + length_errors + unknown_type + dropped_frames` 在窗口内的增量之和（不含 buffer_overflow，定义见 UART_PROTOCOL §6.2）。≥10 → `uart_error_rate_high`；此前处于 high 且本窗口 <10 → `uart_error_rate_recovered`。
- Qt 对 event 按 message_id 幂等入库。

## 7. Command / Response

### 7.1 Command
```json
{"schema_version":"1.0","message_id":"command-message-uuid",
 "timestamp_utc_ms":1795750000000,
 "command_id":"cmd-uuid","device_id":"stm32_001","type":"command",
 "command":"set_sampling_interval","parameters":{"interval_ms":5000}}
```
`command_id` 由 Qt 生成，符合 ID 格式，在 command 与 response 间保持一致；`command_id` 与 `message_id` 相互独立。

### 7.2 Response
```json
{"schema_version":"1.0","message_id":"response-message-uuid",
 "device_id":"stm32_001","timestamp_utc_ms":null,"gateway_uptime_ms":123456,
 "type":"response","command_id":"cmd-uuid","result":"success","error_code":0,
 "message":"ok","applied":{"interval_ms":5000}}
```

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| command_id | string | 是 | 与请求一致 |
| result | string | 是 | `success` \| `rejected` \| `error` \| `timeout` |
| error_code | int | 是 | `=0` 当且仅当 result=success；`rejected` → 1001–1004；`error` → 1005；`timeout` → 1006 |
| message | string | 是 | 1..256 个字符 |
| applied | object | 条件 | 仅 set_sampling_interval 的 success 响应必填（含 `interval_ms`）；其余不得携带 |
| data | object | 条件 | 仅查询类命令的 success 响应必填（§7.3）；其余不得携带 |

情形矩阵（冻结）：

| 情形 | result | error_code | applied | data |
|---|---|---|---|---|
| set_sampling_interval 成功 | success | 0 | `{interval_ms}` | — |
| get_device_info 成功 | success | 0 | — | §7.3 device_info |
| get_sensor_status 成功 | success | 0 | — | §7.3 sensor_status |
| 校验拒绝（ESP 或 STM32） | rejected | 1001 / 1002 / 1003 / 1004 | — | — |
| 执行失败 / 超过执行时限 | error | 1005 | — | — |
| STM32 无响应（重发耗尽） | timeout | 1006 | — | — |

`timeout` 是唯一允许出现在 MQTT response 而不可能出现在 UART RESPONSE 的 result 值，由 ESP 生成。UI 呈现规则见 INTERFACE_CONTRACTS。

### 7.3 查询类命令的响应 data
**get_device_info**（= UART DEVICE_INFO payload 去掉 `device_id` 后平铺）：
```json
{"device_model":"STM32F103C8T6","firmware_version":"1.0.0","protocol_version":"1.0",
 "capabilities":{"sampling_interval_min_ms":2000,"sampling_interval_max_ms":3600000,
                 "sampling_interval_default_ms":5000},
 "sensors":[{"sensor_id":"sensor_001","sensor_type":"DHT22"}]}
```

**get_sensor_status**（= UART SENSOR_STATUS payload 去掉 `device_id`，`uptime_ms` 更名为 `mcu_uptime_ms`）：
```json
{"mcu_uptime_ms":1234567,
 "sensors":[{"sensor_id":"sensor_001","sensor_type":"DHT22","status":"ok","error_code":0}]}
```

接收方必须按上述结构校验查询响应的 `data`。

### 7.4 ESP 命令处理顺序（冻结）
| 步 | 检查 | 失败行为 |
|---|---|---|
| 0 | 通用 envelope 校验（§3.3 第 1–7 步） | 丢弃 + WARNING 日志 + 计数；不响应 |
| 1 | `command_id` 缺失或不符合 ID 格式 | 丢弃 + WARNING 日志；不响应（无法关联响应） |
| 2 | **device 闸门**：`device_id` ≠ 网关自身 | `rejected/1004`；**不转发 UART**；响应发布在**网关自身**的 response Topic（`device_id` = 网关自身，`command_id` 回显）；WARNING 日志 |
| 3 | `command` 不在白名单 | `rejected/1001` |
| 4 | `parameters` 缺失、非 object，或键集与 §8 定义不完全一致 | `rejected/1002` |
| 5 | 参数类型错误 / 越界 | `rejected/1002` / `rejected/1003` |
| 6 | 转发 UART 执行（§11） | — |

- 第 2 步优先于所有内容检查（安全闸门）；第 2–5 步的拒绝均由 ESP 生成 response，`command_id` 回显。
- 多项违例并发时只报告首个命中项。
- 越界参数一律拒绝，不截断。

## 8. 命令白名单（冻结；扩展必须经 ADR）
| command | parameters 键集（必须完全一致） | 约束 |
|---|---|---|
| set_sampling_interval | 恰为 `{interval_ms}` | JSON 整数字面量，2000–3600000 ms（含端点） |
| get_device_info | 恰为 `{}` | 返回 §7.3 device_info |
| get_sensor_status | 恰为 `{}` | 返回 §7.3 sensor_status |

- 键缺失或多余均为 `1002`（无参命令携带参数同样 `1002`）。
- 白名单命令必须幂等（重复执行结果一致）。

## 9. 心跳与在线判定
- STM32 HEARTBEAT 周期见 UART_PROTOCOL §7；ESP 维护 `heartbeat_timeout_ms`，默认 **30000 ms**，可配置。
- 触发条件：距最近一次**合法** HEARTBEAT 已过去的时间**严格大于** `heartbeat_timeout_ms` → 发布 `stm32_heartbeat_lost`（error）；再次收到合法 HEARTBEAT → 发布 `stm32_heartbeat_recovered`（info）。
- 心跳超时**不**改变 status 的 online/offline（在线指 ESP↔Broker 链路）；STM32 侧失联通过 event 呈现。
- 心跳超时不影响 ESP 对命令的转发尝试（失败按 timeout/1006 处理）。

## 10. 幂等、重连和安全
- QoS 1 允许重复。**Qt 按 message_id 幂等的范围：telemetry、event、response；status 不去重**（§5）。遥测可辅助使用 `device_id + data.sequence`。网关发布的消息自 v1.2.1 起为 QoS 0（ADR-0008），Broker 不会重投这些消息；Qt 端的幂等处理继续保留。
- ESP 对 `command_id` 幂等，见 §11。
- ESP LWT 发布 retained offline；连接后发布 retained online。
- 断线后指数退避重连（初始 1 秒，倍增，上限 60 秒），恢复后重新订阅 command。
- 使用 EMQX 专用账号和 ACL；开发默认 1883，跨不可信网络/生产应规划 TLS 8883。
- 核心业务不依赖 EMQX 专有 API。

## 11. ESP 命令处理约束
- **串行**：ESP 同一时刻只处理 1 条命令（自开始校验至 response 发布完成）。处理期间到达的其他 command 直接丢弃并记录 WARNING 日志与计数，不响应（由 Qt 超时呈现）。
- **command_id 幂等**：ESP 记录最近 16 个已处理 command_id。重复到达的 command 若其最终 response 仍在缓存，则重发同一 response（message_id 不变）；否则丢弃并记录。任何情况下不得为同一 command_id 再次转发 UART。
- **时序预算**：STM32 执行时限 1000 ms；ESP 单次尝试等待 1200 ms、重发间隔 300 ms、最多 3 次尝试；最坏情况 4200 ms，必须小于 Qt 命令超时 5000 ms。完整参数见 UART_PROTOCOL §7。
- **查询响应关联**：按 UART_PROTOCOL §9 的规则取首帧同类型 UART 消息作为响应数据。
- 回调中不得等待 MCU 命令完成；MQTT 回调只做轻量校验和入队。

## 12. 变更记录
| 版本 | 日期 | 变更 | 依据 |
|---|---|---|---|
| 1.2.1 | 2026-12-08 | 网关发布的遥测、状态、事件、应答由 QoS 1 改为 QoS 0；命令和遗嘱保持 QoS 1。与网关固件的实际做法对齐，固件不变 | ADR-0008 |
| 1.2.0 | 2026-11-27 | 修正 envelope 矛盾：以按类型必填矩阵取代"七字段全部必填"（command 携带 `timestamp_utc_ms`、不携带网关时间字段与 data；response 携带时间字段）；冻结接收校验顺序；冻结 schema_version 与 message_id 的格式；**status 不做 message_id 去重**（修正遗嘱固定 message_id 与幂等规则冲突导致的二次掉线丢失）；冻结 CleanSession=true；新增 60 秒状态刷新；新增 `uart_error_rate_recovered` 事件与 UART 错帧率评估规则；severity 由"默认"改为"必须等于"；冻结限频边界；冻结 ESP 命令处理顺序（采纳 Q4）、1004 响应路由、参数键集精确匹配（采纳并扩展 Q5）、`applied`/`data` 条件必填；修正查询响应 data 的校验义务与平铺映射；冻结 ESP 串行处理、command_id 幂等与时序预算（采纳 Q6） | ADR-0003 |
| 1.1.0 | 2026-11-27 | M0 冻结前规范化（M1–M6） | ADR-0002 |
| 1.0.0 | 2026-11-27 | 初始冻结基线 | ADR-0001 |
