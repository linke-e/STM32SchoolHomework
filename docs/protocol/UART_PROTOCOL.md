# UART Protocol — STM32 ↔ ESP8266

**版本：** 1.2.1 | **状态：** Frozen Baseline | **修订日期：** 2026-12-03

> 变更记录见文末 §12。v1.1 → v1.2 依据 ADR-0003（对 Agent 05 O1 交付的审查裁决）。错误码、ID 格式、指标注册表的唯一权威来源是 DATA_SCHEMA.md。

## 1. 物理参数
115200 baud、8 data bits、no parity、1 stop bit、no flow control、3.3V logic。建议 USART1 PA9/PA10，允许经 ADR 调整。

## 2. 帧格式
所有多字节整数 little-endian。

| 字段 | 长度 | 说明 |
|---|---:|---|
| SOF | 2 | 固定 `0xAA 0x55` |
| version | 1 | 当前 `0x01`；不等于 `0x01` 的帧丢弃并计 `dropped_frames` |
| message_type | 1 | 类型，见 §3 |
| flags | 1 | V1.0 保留，发送 `0x00`；接收方忽略其取值 |
| sequence | 2 | uint16，**传输层**帧计数器，见 §2.1 |
| payload_length | 2 | uint16，等于 payload 字节数 N，`0 ≤ N ≤ 512` |
| payload | N | UTF-8 JSON，不含 NUL |
| crc16 | 2 | CRC-16/MODBUS，见 §2.2 |

`payload_length > 512` 的帧必须拒绝（计 `length_errors` 并按 §2.3 重新同步），接收方不得为其缓冲 payload。最大完整帧长度 = 2+1+1+1+2+2+512+2 = **523 bytes**；接收端必须使用 ≥1024 字节的有界环形缓冲区。

```text
+------+---------+------+-------+-------+---------------+---------+
| SOF  | version | type | flags | seq   | payload_len   | Payload |
| 2 B  | 1 B     | 1 B  | 1 B   | 2 B   | 2 B           | N B     |
+------+---------+------+-------+-------+---------------+---------+
| CRC16 2 B                                                       |
+-----------------------------------------------------------------+
```

### 2.1 两层 sequence 语义
- **帧头 `sequence`**：传输层计数器，uint16。发送方每发送一帧自增 1（uint16 回绕）；接收方仅用于观察/丢帧统计，**不**用于业务去重，不得因"回退"丢帧。重发同一命令时帧头 sequence 仍然自增（每帧一个新值）。
- **payload 内 `sequence`**：业务层采样计数器，**uint32**（0..4294967295，回绕），仅 TELEMETRY 携带；由 STM32 每完成一次采样自增。Qt 以 `device_id + sequence` 辅助遥测去重与丢失检测。
- 两个计数器彼此独立，无推导关系。任何实现不得假设二者相等或存在固定偏移。

### 2.2 CRC 算法（冻结）
CRC-16/MODBUS，参数如下（接收方和发送方必须逐字节一致）：

| 参数 | 值 |
|---|---|
| 名称 | CRC-16/MODBUS |
| 宽度 | 16 |
| 多项式 | 0x8005（反射形式 0xA001） |
| 初值 | 0xFFFF |
| 输入反射 | true |
| 输出反射 | true |
| 输出异或 | 0x0000 |

- **计算范围**：`version` 首字节至 Payload 最后字节（含两端），不含 SOF，不含 CRC 字段本身。
- **发送顺序**：CRC 低字节（LSB）在前。
- **标准验签值**：对 ASCII 字符串 `"123456789"`（9 字节）计算结果为 `0x4B37`。任何实现必须先通过该验签值自测（对应测试向量 `TV-CRC-001`）。

### 2.3 错帧重同步规则（冻结）
"重新寻找 SOF"的起点按错帧类别确定，不得由实现自选：

| 类别 | 触发条件 | 重同步起点 |
|---|---|---|
| **完整性未建立** | CRC 校验失败；`payload_length > 512` | 从**该错帧 SOF 之后的第一个字节**重新扫描，即允许在错帧已接收的字节内部重新发现 SOF |
| **完整性已建立但被拒** | version 错误；未知 message_type；payload 校验失败 | 跳过整帧，从该帧 CRC 字段之后继续扫描 |
| **字节间超时** | 帧内字节间隔超过 100 ms | 丢弃已暂存字节，从后续字节继续扫描（不回扫） |

依据：CRC 失败/长度超限时长度字段本身不可信，错帧可能吞掉了后继真实帧的帧头（RX overrun 丢字节的典型形态）；回扫使后继帧可被恢复。合法 payload 仅含 JSON 文本（§5 的 ASCII 约束），不会出现 `AA 55`（帧头 sequence 字节偶现 `AA 55` 时只会引出一次有界的失败尝试）。回扫必须是有界的迭代过程（不得使用无界递归）。

**已知局限（裁决记录 ADR-0003）**：回扫与"跳整帧"互不占优——在"`AA 55` 周期性洪泛紧邻真实帧"的输入下，洪泛尾部形成的假帧头会吞掉该真实帧，须由 100 ms 字节间超时恢复（多丢 1 帧，下一帧正常）。本系统选择回扫，依据是现实发生概率：RX overrun（ESP8266 在 Wi-Fi/Flash 操作期间关中断）常见，而周期性 `AA 55` 洪泛几乎不可能出现。对照数据见 REVIEW_T05-001 附录 A。

## 3. 消息类型
| 类型 | ID | 方向 | 说明 |
|---|---:|---|---|
| TELEMETRY | 0x01 | STM32→ESP | 传感器遥测 |
| DEVICE_INFO | 0x02 | STM32→ESP | 设备信息（启动后主动发送一次；收到 get_device_info 时发送） |
| HEARTBEAT | 0x03 | STM32→ESP | MCU 心跳 |
| COMMAND | 0x10 | ESP→STM32 | 控制命令 |
| RESPONSE | 0x11 | STM32→ESP | 命令响应 |
| SENSOR_STATUS | 0x12 | STM32→ESP | 传感器状态（启动后主动发送一次；传感器状态变化时发送；收到 get_sensor_status 时发送） |

未知 `message_type`：整帧丢弃、计数（`unknown_type`）、继续同步。未知 `flags` 位：忽略。

## 4. Payload Schema（所有类型冻结）

通则：R = 必填，O = 可选。"整数"字段的类型约束见 §5。各 payload 的 `device_id` 必须符合 DATA_SCHEMA §1 的 ID 格式。

### 4.1 TELEMETRY (0x01)
```json
{
  "device_id": "stm32_001",
  "sequence": 1001,
  "uptime_ms": 1234567,
  "sensors": [
    {"sensor_id":"sensor_001","sensor_type":"DHT22","status":"ok",
     "values":{"temperature_c":25.6,"humidity_rh":62.3}},
    {"sensor_id":"sensor_002","sensor_type":"BH1750","status":"ok",
     "values":{"illuminance_lux":350.5}}
  ]
}
```

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| device_id | string | R | ID 格式 |
| sequence | uint32 | R | 业务采样计数 |
| uptime_ms | uint32 | R | MCU 上电单调毫秒 |
| sensors | array | R | 元素数 0..8；元素结构见下表 |

`sensors[]` 元素：

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| sensor_id | string | R | ID 格式 |
| sensor_type | string | R | 1..16 个可打印 ASCII；注册值 `DHT22`/`BH1750`；其他值接收方透传并告警 |
| status | string | R | `ok` \| `error` \| `unavailable`（区分大小写） |
| error_code | int | status≠ok 时 R；status=ok 时 O | `=0` 当且仅当 status=ok；status=unavailable 时必须为 2003；取值见 DATA_SCHEMA §5 |
| error_message | string | O | ≤64 个可打印 ASCII |
| values | object | R | 可为 `{}`；仅 status=ok 的传感器可携带指标；键为 metric key，值为 number |

- status≠ok 的传感器不得输出伪造数值：`values` 必须为 `{}` 或仅含本次有效读取的指标；无论何种情况，status≠ok 的传感器其数值不入库（DATABASE_SCHEMA §4.2）。
- **sensor 级 status 对该传感器全部 metric 生效**（判定责任在驱动侧：任一 metric 无效 → 驱动必须置 status=error）。
- status=ok 但某 metric 越界的帧：UART/ESP 层**不拒绝、只告警**（透传），强制点在驱动侧（标 2002）与 Qt 入库侧（逐 metric 拒收，见 DATABASE_SCHEMA §4.2）。
- 未注册的 metric key：接收方忽略并告警，不入库。

### 4.2 DEVICE_INFO (0x02)
```json
{
  "device_id": "stm32_001",
  "device_model": "STM32F103C8T6",
  "firmware_version": "1.0.0",
  "protocol_version": "1.0",
  "capabilities": {
    "sampling_interval_min_ms": 2000,
    "sampling_interval_max_ms": 3600000,
    "sampling_interval_default_ms": 5000
  },
  "sensors": [
    {"sensor_id":"sensor_001","sensor_type":"DHT22"},
    {"sensor_id":"sensor_002","sensor_type":"BH1750"}
  ]
}
```

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| device_id | string | R | ID 格式 |
| device_model | string | R | 1..32 个可打印 ASCII |
| firmware_version | string | R | 1..32 个可打印 ASCII |
| protocol_version | string | R | V1.0 固定 `"1.0"`（对应帧 version=0x01 的线协议标识，不随文档修订号变化） |
| capabilities | object | R | 三个键均必填、均为 uint32、min ≤ max；V1.0 固定值 2000 / 3600000 / 5000（变更须 ADR） |
| sensors | array | R | 元素数 1..8；元素仅含 `sensor_id`(R)、`sensor_type`(R，同 §4.1) |

### 4.3 HEARTBEAT (0x03)
```json
{"device_id":"stm32_001","uptime_ms":1234567}
```

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| device_id | string | R | ID 格式 |
| uptime_ms | uint32 | R | MCU 上电单调毫秒 |
| stats | object | O | **全有或全无**：一旦出现，五个键必须齐全，均为 uint32 |

```json
{"crc_errors":0,"length_errors":0,"unknown_type":0,"dropped_frames":0,"buffer_overflow":0}
```
诊断计数器名称为冻结枚举，语义见 §6.2。

### 4.4 COMMAND (0x10)
```json
{"command_id":"cmd-uuid","command":"set_sampling_interval","parameters":{"interval_ms":5000}}
```

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| command_id | string | R | ID 格式；与 MQTT command/response 保持一致 |
| command | string | R | 命令白名单名称（MQTT_PROTOCOL §8，UART 层不得扩展） |
| parameters | object | R | 无参命令为 `{}`；键集必须与白名单定义完全一致 |

COMMAND payload **不含** device_id：device 闸门在 ESP 转发前完成（MQTT_PROTOCOL §7.4）。

### 4.5 RESPONSE (0x11)
```json
{"command_id":"cmd-uuid","result":"success","error_code":0,
 "message":"sampling interval updated","applied":{"interval_ms":5000}}
```

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| command_id | string | R | ID 格式；必须与请求一致 |
| result | string | R | `success` \| `rejected` \| `error`（`accepted` 已废弃；`timeout` 不允许出现在 UART 层） |
| error_code | int | R | `=0` 当且仅当 result=success；`rejected` → 1xxx；`error` → 1005 |
| message | string | R | 1..128 个可打印 ASCII，人类可读说明 |
| applied | object | O | 仅 set_sampling_interval 的 success 响应必填，含 `interval_ms`（实际生效值）；其余情况不得出现 |

result 语义：
- `success`：命令已执行完成。
- `rejected`：校验拒绝、未执行（未知命令 1001 / 参数非法 1002 / 参数越界 1003）。
- `error`：已尝试执行但失败，或执行超过 §7 的时限（1005）。

**STM32 对 COMMAND 的处理规则**：
- `command_id` 缺失或不符合 ID 格式、或 `command` 字段缺失/非字符串 → 无法关联响应：**丢弃并计 `dropped_frames`**，不发送 RESPONSE。
- `command_id` 合法但其他内容非法（未知命令、parameters 缺失/类型错误/键集不符/越界）→ 发送 `rejected` RESPONSE（1001/1002/1003）。
- STM32 对重复的 command_id **无需去重**（白名单命令均幂等）：每次收到都执行并响应。

### 4.6 SENSOR_STATUS (0x12)
```json
{
  "device_id":"stm32_001",
  "uptime_ms":1234567,
  "sensors":[
    {"sensor_id":"sensor_001","sensor_type":"DHT22","status":"ok","error_code":0},
    {"sensor_id":"sensor_002","sensor_type":"BH1750","status":"error","error_code":2001,"error_message":"i2c nack"}
  ]
}
```

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| device_id | string | R | ID 格式 |
| uptime_ms | uint32 | R | MCU 上电单调毫秒 |
| sensors | array | R | 元素数 0..8 |

`sensors[]` 元素：`sensor_id`(R)、`sensor_type`(R，同 §4.1)、`status`(R，枚举同 §4.1)、`error_code`(**R**，`=0` 当且仅当 status=ok；unavailable 时必须为 2003)、`error_message`(O，≤64)。本消息不携带 `values`。

## 5. JSON 编解码约束
- UTF-8，无 BOM，不含 NUL；顶层必须是 JSON object；键名区分大小写，精确匹配本文档。
- **发送方字符串约束（MUST）**：所有字符串值仅含可打印 ASCII（0x20–0x7E）；其他字符必须以 `\uXXXX` 转义。由此合法帧的 payload 字节 ∈ {0x09, 0x0A, 0x0D, 0x20–0x7E}，不会出现 `AA 55`（§2.3 回扫的安全前提）。接收方仍按 UTF-8 解码：非法 UTF-8 → 整帧处理失败。
- **整数字段的字面量（MUST）**：uint32/int 字段必须以 JSON 整数字面量表示（无小数点、无指数记法）；接收方遇 `1.0`、`1e3`、`true`、`"1"` 一律按类型错误处理。metric 数值不受此限（`25` 与 `25.0` 等价）。
- 数值不得输出 `NaN`/`Infinity` 字面量；接收方遇到即整帧处理失败。
- 未知键：接收方忽略。重复键：发送方不得产生；接收方行为不作规定、不在测试范围。
- 字符串长度上限见 §4 各表；超长即校验失败。
- STM32 侧序列化必须有界（固定缓冲区 + 截断保护，截断发生时不得发送残缺帧）；禁止在 ISR 中做 JSON 编解码。
- ESP 侧解析：必填键缺失/类型不符/超界按整帧处理失败计数（`dropped_frames`），不发布对应 MQTT 消息。

## 6. 解析器要求
- 增量状态机；不能假设一次 UART read 就是一整帧。
- 支持半帧、粘连帧、噪声、坏长度、坏 CRC；重同步起点严格按 §2.3。
- ISR/DMA 回调只搬运数据或更新索引，不做 JSON 解析。
- 所有缓冲区有界（接收环形缓冲 ≥1024 字节；单帧暂存 ≤525 字节）。
- 字节间超时：帧内相邻字节间隔**超过** 100 ms（严格大于；恰为 100 ms 不触发）视为帧超时，丢弃半帧、复位状态机并计入 `dropped_frames`（超时值可经 ADR 调整）。

### 6.1 校验顺序（冻结）
对每个完整帧依次判定，**一帧只归因首个失败项**（不叠加计数）：

`payload_length ≤ 512` → `CRC` → `version == 0x01` → `message_type 已知` → `payload JSON/schema 校验`

### 6.2 诊断计数器（冻结，均为 uint32，回绕不报错）
| 计数器 | 计数单位 | 触发 |
|---|---|---|
| crc_errors | 每帧 | CRC 校验失败 |
| length_errors | 每帧 | payload_length > 512 |
| unknown_type | 每帧 | CRC 有效但 message_type 未知 |
| dropped_frames | 每帧/每半帧 | version 错误；payload 校验失败（含无法关联的 COMMAND）；字节间超时丢弃的半帧 |
| buffer_overflow | 每次溢出事件 | 接收环形缓冲无法接纳新字节导致字节丢弃：每次"丢弃发生 → 解析器消费恢复"周期计 1 |

- 未形成 SOF 的噪声字节不计数（五计数器无对应项）。
- `uart_error_rate_high` 事件的"错帧数" = 上述前四个计数器在统计窗口内的增量之和（不含 buffer_overflow），见 MQTT_PROTOCOL §6.2。
- HEARTBEAT `stats` 上报的五个值必须与 STM32 自身接收侧（COMMAND 方向）解析器的内部计数一致。

## 7. 采样、心跳与命令时序
| 参数 | 值 | 说明 |
|---|---|---|
| 默认采样周期 | 5000 ms | 可远程修改，范围 2000–3600000 ms；DHT22 实际读取间隔必须 ≥2000 ms |
| HEARTBEAT 周期 | 默认 10000 ms | 可配置范围 1000–60000 ms |
| STM32 上电序列 | DEVICE_INFO → SENSOR_STATUS → 常规采样 | 固定顺序 |
| STM32 命令执行时限 | 1000 ms | 自收完整 COMMAND 帧起算；超时必须响应 `error/1005`，不得静默 |
| ESP 单次尝试等待 | 1200 ms | 自 COMMAND 发送完毕起算 |
| ESP 重发间隔 | 300 ms | 上一次等待超时后到重发之间 |
| ESP 最大尝试次数 | 3 | 同一 command_id 最多重发 2 次 |
| ESP 超时发布 | 第 3 次失败后立即 | 向 MQTT 发布 `result=timeout, error_code=1006` |

- ESP 最坏情况预算：3×1200 + 2×300 = **4200 ms**（自首次发送至 timeout 发布），必须小于 Qt 命令超时 5000 ms（INTERFACE_CONTRACTS）。
- 命令使用 `command_id` 关联响应；ESP 同一时刻最多 1 条未完成命令（串行），见 MQTT_PROTOCOL §11。
- 禁止无限重试。

## 8. 错误码引用
本协议所有 `error_code` 字段取值必须来自 DATA_SCHEMA.md §5 注册表；该注册表是错误码唯一权威来源。协议新增错误码必须经 ADR 注册。

## 9. 与 MQTT 协议的映射责任
| UART | MQTT | 转换方 |
|---|---|---|
| TELEMETRY payload | envelope(type=telemetry).data（`uptime_ms` 更名为 `mcu_uptime_ms`，其余原样） | ESP8266 |
| DEVICE_INFO payload | get_device_info 的 success response.data（去掉 device_id 后**平铺**，不嵌套） | ESP8266 |
| HEARTBEAT | 不发布（仅用于在线判定与事件触发） | ESP8266 |
| COMMAND | envelope(type=command) 逆向解包（command_id/command/parameters） | ESP8266 |
| RESPONSE payload | envelope(type=response)：result/error_code/message/applied 直传 | ESP8266 |
| SENSOR_STATUS payload | get_sensor_status 的 success response.data（`uptime_ms` 更名为 `mcu_uptime_ms`，sensors 原样）；状态变化时可发布 event | ESP8266 |

- DEVICE_INFO / SENSOR_STATUS payload 不含 command_id。ESP 关联规则：命令发出后，在单次尝试等待窗口内收到的**第一帧同类型帧**即作为该命令的响应数据（get_device_info ↔ DEVICE_INFO；get_sensor_status ↔ SENSOR_STATUS）。二者均为状态快照，与主动上报帧语义相同，误关联无副作用。
- ESP 为查询类 success 响应生成 `result=success, error_code=0, message="ok"`。
- `timestamp_utc_ms`、`gateway_uptime_ms`、`message_id` 由 ESP8266 在转换时填充，STM32 不感知。

## 10. 兼容性规则
- `version != 0x01` 的帧：丢弃并计数，不发 MQTT。
- 新增消息类型或新增 payload 字段必须升级本文档版本并提交 ADR；未知可选字段接收方忽略。
- 本文档、MQTT_PROTOCOL.md、DATABASE_SCHEMA.md 的枚举/取值冲突时，以 DATA_SCHEMA.md 注册表为准，并向 Agent 00 报告。

## 11. 实现提示（非规范性）
- 推荐结构：ISR/DMA 仅写环形缓冲并更新写索引；解析器在主循环中以**读索引**消费。完整性未建立的错帧只需把读索引回退到 SOF 之后即可实现 §2.3 回扫，无需二次拷贝。
- 115200 baud 下字节间隔约 87 µs。DHT22 位时序读取期间若关中断超过约 50 µs，USART RX 可能溢出丢字节——这正是 §2.3 回扫所针对的场景；Agent 01 应保证 UART RX ISR 极短，或采用定时器输入捕获读取 DHT22。
- 出站条目完整性（M3 实证教训，ADR-0007）：TELEMETRY（§4.1）与 SENSOR_STATUS（§4.6）序列化前，发送方应对每个条目自检——id/type 等于注册常量（身份取自 flash 常量表，不信任可被 RAM 破坏的运行期句柄）、status 枚举合法、(status=ok) ⇔ (error_code=0)、unavailable ⇒ 2003；违规条目就地改写为规范归属（注册身份 + error/2001）后输出，**保帧优先**（单条目损坏不得牺牲同帧其他传感器的有效数据，与 §6.2/DATA_SCHEMA §2 传输侧分层哲学同源）。占位条目 `sensor_corrupt` 仅许作为最后防线（见 ADR-0007 语义声明）。本条为非规范性实现提示，帧格式零变更。

## 12. 变更记录
| 版本 | 日期 | 变更 | 依据 |
|---|---|---|---|
| 1.2.1 | 2026-12-03 | §11 增补"出站条目完整性自检"非规范性实现提示（规范归属 + 保帧优先 + 占位条目最后防线语义）；帧格式/语义零变更 | ADR-0007 |
| 1.2.0 | 2026-11-27 | 冻结错帧重同步起点规则（完整性未建立 → SOF 后回扫；已建立 → 跳整帧；超时 → 不回扫）；冻结校验顺序与一帧一归因；冻结五计数器计数单位与归因（采纳 Q1/Q7）；payload `sequence` 定为 uint32 且仅 TELEMETRY 携带，`uptime_ms` 定为 uint32；冻结字符串 ASCII 约束与各字段长度上限、数组上限 8；冻结整数字面量规则；RESPONSE `message` 改为必填（Q3）、`applied` 对 set_sampling_interval success 必填；修正 COMMAND 缺 command_id 的自相矛盾规定（改为丢弃计数）；补齐 DEVICE_INFO/SENSOR_STATUS 与查询命令的关联规则与平铺映射；重排命令时序预算（ESP 单次 1200 ms / 间隔 300 ms / 最坏 4200 ms < Qt 5000 ms） | ADR-0003 |
| 1.1.0 | 2026-11-27 | M0 冻结前规范化（U1–U7） | ADR-0002 |
| 1.0.0 | 2026-11-27 | 初始冻结基线 | ADR-0001 |
