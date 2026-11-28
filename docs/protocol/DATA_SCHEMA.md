# 统一数据模型与 Schema

**版本：** 1.2.1 | **修订日期：** 2026-11-28

> 本文档是 ID 格式、message_id 格式、sensor_type、指标键、状态枚举、错误码、整数与 schema_version 规则的**唯一权威来源**。UART_PROTOCOL.md、MQTT_PROTOCOL.md、DATABASE_SCHEMA.md 及所有实现引用本注册表；本文档与其他文档冲突时以本文档为准，并向 Agent 00 报告。
> 变更记录见文末。v1.1 → v1.2 依据 ADR-0003。

## 1. 标识与 ID 格式（冻结）
- **device_id**：稳定设备 ID，如 `stm32_001`。
- **sensor_id**：设备内稳定唯一 ID，如 `sensor_001`（唯一性范围是"设备内"；数据库以 (device_id, sensor_id) 为键）。
- **sensor_type**：精确字符串注册表：`DHT22` | `BH1750`（模块全名 BH1750FVI，但协议字符串统一为 `BH1750`；接收方按精确匹配处理，未知 sensor_type 的 sensor 数据仍可透传，但 UI 按"未知类型"展示）。
- **message_id**：MQTT 发布消息 ID，格式见下方。
- **command_id**：命令与响应关联 ID。

**ID 格式规则**（适用于 device_id、sensor_id、command_id）：
- 正则：`^[a-z0-9_][a-z0-9_-]{0,31}$`（ASCII 小写字母/数字/下划线/连字符，长度 1–32，首字符为字母/数字/下划线）。
- **精确整串匹配**：不允许首尾空白或换行（实现须使用整串匹配语义，如 `\A…\z`/fullmatch，不得使用允许尾随换行的行尾锚点）。
- 不符合格式的 ID 必须在入口处拒绝并记录。

**message_id 格式规则**：
- 正则：`^[A-Za-z0-9_-]{1,64}$`（同样精确整串匹配）。
- 同一 `device_id` 内唯一；同一业务消息重发时保持不变；推荐小写 UUIDv4。

## 2. 指标注册表（冻结；新增指标必须经 ADR）
| sensor_type | metric key | unit | 有效范围（含端点） | 数值精度 |
|---|---|---|---|---|
| DHT22 | temperature_c | °C | [-40.0, 80.0] | 0.1 |
| DHT22 | humidity_rh | %RH | [0.0, 100.0] | 0.1 |
| BH1750 | illuminance_lux | lx | [0.0, 54612.5] | 0.1（H-Resolution Mode 测量上限） |

- Sensor 可包含多个 metric，Qt 模型不得假定每个 Sensor 只有一个值。
- 数值为 JSON number（有限值；`25` 与 `25.0` 等价），最多保留 1 位小数（发送方约束，接收方越精度仅告警）。
- **范围判定规则（职责分层）**：
  - 驱动侧（强制）：读数超出有效范围视为无效样本——驱动必须标记该 sensor `status=error, error_code=2002`，不得以原值或 0 进入 `values`。sensor 级 status 对该 sensor 的全部 metric 生效。
  - 传输侧（UART/ESP，只告警不拒绝）：`status=ok` 但 metric 越界的帧透传并告警，不丢帧——避免单传感器异常波及同帧其他传感器的数据。
  - 入库侧（强制）：Qt 对 `status=ok` sensor 的越界 metric **逐 metric 拒收**（不入库、不进入领域模型、不绘制，并生成 `sensor_error` 事件），同 sensor 的其余合法 metric 照常处理。见 DATABASE_SCHEMA §4.2。
- 未注册的 metric key：接收方忽略并告警，不入库。

## 3. 状态枚举（冻结）
- `sensor.status`：`ok` | `error` | `unavailable`（区分大小写）。
  - `ok`：本次读取成功且值在有效范围内（`error_code` 可省略或为 0）。
  - `error`：读取失败或值无效（必须携带非 0 的 error_code，见 §5）。
  - `unavailable`：传感器未配置/未接入（`error_code` 必须为 2003）。
- 不得用 0 或任何占位数值代替无效数值。

## 4. 数值与时间语义
- **整数型字段**（sequence、uptime、timestamp_utc_ms 非 null 时、error_code、capabilities.*、stats.*）：必须以 JSON 整数字面量表示（无小数点、无指数记法）；`true`/`"1"`/`1.0`/`1e3` 一律视为类型错误。
- **位宽**：
  | 字段 | 类型 | 范围 |
  |---|---|---|
  | TELEMETRY `sequence`（MQTT `data.sequence`） | uint32 | 0..4294967295，回绕 |
  | `uptime_ms` / `mcu_uptime_ms` | uint32 | 0..4294967295，回绕（实现须容忍） |
  | `gateway_uptime_ms` | uint32 | 0..4294967295，回绕 |
  | HEARTBEAT `stats.*` | uint32 | 0..4294967295 |
  | `timestamp_utc_ms` | int | ≥0 的 UTC Unix 毫秒；未同步为 `null` |
- `mcu_uptime_ms`：STM32 上电后的单调时间（毫秒）。
- `gateway_uptime_ms`：ESP8266 上电后的单调时间（毫秒）。
- `timestamp_utc_ms`：ESP8266 NTP 同步后的 UTC Unix 毫秒；未同步为 `null`。
- `received_at_utc_ms`：Qt 收到消息时记录的本机 UTC 时间。
- Qt 领域模型中 `timestamp_utc_ms=null` 表示为无效 QDateTime，不得转换为 epoch 0；入库存 NULL。

## 5. 错误码注册表（唯一权威来源；新增必须经 ADR）
分配范围：
| 范围 | 归属 | 主要 Owner |
|---|---|---|
| 0 | 成功（唯一成功码） | — |
| 1–999 | 设备级 | Agent 01 |
| 1000–1999 | 命令/协议层 | Agent 01/02 |
| 2000–2999 | 传感器 | Agent 01 |
| 3000–3999 | UART/帧层 | Agent 01/02 |
| 4000–4999 | Wi-Fi/MQTT/网络 | Agent 02 |
| 5000–5999 | 存储/数据库（Qt 本地） | Agent 03 |

V1.0 初始码表（冻结）：
| code | 名称 | 语义 | 使用位置 |
|---|---|---|---|
| 0 | ok | 成功 | 全部 |
| 1001 | unknown_command | 命令不在白名单 | RESPONSE / response |
| 1002 | invalid_parameters | 参数缺失、类型错误或键集不符 | RESPONSE / response |
| 1003 | parameter_out_of_range | 参数越界 | RESPONSE / response |
| 1004 | device_id_mismatch | command 的 device_id ≠ 网关自身（仅 ESP 生成） | response |
| 1005 | command_execution_failed | 命令执行失败/超过执行时限 | RESPONSE / response |
| 1006 | command_timeout | STM32 无响应（ESP 生成） | response |
| 2001 | sensor_read_failed | 传感器读取失败（时序/校验和/I2C NACK） | sensor.status=error |
| 2002 | value_out_of_range | 读数超出有效范围 | sensor.status=error |
| 2003 | sensor_unavailable | 传感器未配置/未接入 | sensor.status=unavailable |
| 3001 | crc_error | UART CRC 校验失败 | 诊断计数/事件 |
| 3002 | frame_length_error | 帧长非法 | 诊断计数/事件 |
| 3003 | buffer_overflow | 接收缓冲区溢出 | 诊断计数/事件 |
| 4001 | wifi_disconnected | Wi-Fi 断开 | event |
| 4002 | mqtt_disconnected | Broker 连接断开 | event |
| 5001 | db_open_failed | 数据库打开失败 | Qt 错误通道 |
| 5002 | db_write_failed | 数据库写入失败 | Qt 错误通道 |
| 5003 | config_invalid | 本地配置非法/缺失必填项（ADR-0005 J3） | Qt 错误通道 |
| 5004 | mqtt_publish_failed | 本地发布拒绝/未入队（非 Broker 断链）（ADR-0005 J3） | Qt 错误通道 |
| 5005 | migration_failed | 迁移失败（对外事件仍记 5002）（ADR-0005 J3） | Qt 错误通道 |

规则：
- `error_code = 0` 当且仅当对应 `result = "success"` 或 `sensor.status = "ok"`。
- **result 与错误码类别的对应（冻结）**：`rejected` → 1001–1004；`error` → 1005；`timeout` → 1006。不满足对应关系的响应视为校验失败。
- 未在上表的错误码属于未注册码：接收方可记录（日志/事件）但不得据此改变枚举判定。

## 6. schema_version 兼容性规则（冻结）
当前值：`"1.0"`。格式必须匹配 `^[0-9]+\.[0-9]+$`。接收端判定顺序：
1. 缺失或格式非法 → 拒绝消息并记录（记 `schema_mismatch`，error）。
2. 主版本号（点号前部分）相同 → 接受；未知可选字段忽略。
3. 主版本号不同 → 拒绝并记录（`schema_mismatch`, error），不影响其他消息处理。
- 保持 envelope 稳定；新增字段优先可选；删除或改变既有字段语义必须升级 schema_version 并提交 ADR。
- 数值必须有单位、范围与精度定义（§2）。

## 7. 变更记录
| 版本 | 日期 | 变更 | 依据 |
|---|---|---|---|
| 1.2.1 | 2026-11-28 | 错误码注册表增补 5003/5004/5005（ADR-0005 J3 登记；此前为未注册码） |
| 1.2.0 | 2026-11-27 | ID/message_id 精确整串匹配（禁止行尾锚点放行尾随换行）与 message_id 正则；整数型字段字面量规则与各字段位宽（sequence/uptime 为 uint32）；范围判定规则细化为驱动/传输/入库三层职责（采纳并细化 Q2）；`unavailable ⇔ 2003`；1002/1004/1005 语义细化；冻结 result 与错误码类别对应；schema_version 格式 | ADR-0003 |
| 1.1.0 | 2026-11-27 | M0 冻结前规范化（D1–D4） | ADR-0002 |
| 1.0.0 | 2026-11-27 | 初始基线 | ADR-0001 |
