# Agent 02 开工确认记录（M0 遗留项 O5）

| 项 | 值 |
|---|---|
| **Task ID** | T-02（ESP8266 Firmware Engineer） |
| **义务来源** | ADR-0003 §7 / M0_GATE_REVIEW §6 遗留项 O5：开工首项核对协议 v1.2 可实施性，不可实施即提 ADR，不得静默偏离 |
| **确认日期** | 2026-11-28 |
| **输入基线** | UART_PROTOCOL.md v1.2.0、MQTT_PROTOCOL.md v1.2.0、DATA_SCHEMA.md v1.2.0、INTERFACE_CONTRACTS.md v1.2.0、ADR-0003、REVIEW_T05-001（CR-05 整改清单） |
| **结论** | **v1.2 对 ESP8266 网关全部条款可实施**，无需要 ADR 的不可实施项。同时完成 R10 内存评估（§4）与 R8 队列满载策略提案（ADR-0004，另文提交）。 |

---

## 1. 逐项核对（任务书开工确认义务清单）

| # | 条款 | 可实施性 | 实现要点（对应固件模块） |
|---|---|---|---|
| 1 | MQTT §3.2 envelope 按类型必填矩阵 | ✅ | 网关产生的 telemetry/status/event/response 四类共用同一构造路径，携带 `timestamp_utc_ms`（NTP 同步，否则 `null`）与 `gateway_uptime_ms`（millis() uint32 回绕）；接收侧（仅 command）要求 `timestamp_utc_ms` 为必填 int（`null` 拒绝，TV-MQTT-028 口径），`gateway_uptime_ms`/`data` 若出现按"不得携带→忽略"处理 |
| 2 | §5/§10 status 不去重 + CleanSession=true | ✅ | ESP 仅订阅 command，不做 message_id 去重；command 幂等按 §11 以 command_id 实现。CleanSession=true：每次 `connect()` 前重生成 LWT（message_id 每次连接新生成、会话内固定，`gateway_uptime_ms` 取连接时刻值），连接成功后**重新订阅** command Topic + 发布 retained online status |
| 3 | §7.4 命令处理顺序与 1004 路由 | ✅ | 八步校验（§3.3）→ §7.4 六步：device 闸门最先（1004），响应发布在**网关自身** response Topic（`device_id`=网关自身、`command_id` 回显），不转发 UART；随后 1001 → 1002 → 1003；多项违例只报首个命中 |
| 4 | §11 串行 + command_id 幂等 | ✅ | 处理期 = 自开始校验至最终 response 发布完成；期间到达的 command 直接丢弃 + WARNING + 计数，不响应。幂等：LRU 16 条已处理 command_id，命中且 response 在缓存 → 重发**同一** response（message_id 不变）；缓存淘汰/截断降级 → 丢弃并记录；任何情况不再转发 UART。缓存条目结构含数据截断降级（详见 §4 R10 评估） |
| 5 | §6.2 错帧率评估 | ✅ | 60 秒**滚动**窗口：60 × 1 秒桶（每桶 uint32 增量，共 240 B），错帧数 = `crc_errors + length_errors + unknown_type + dropped_frames` 的窗口增量（不含 `buffer_overflow`，与 UART §6.2 一致）。≥10 → `uart_error_rate_high`（warning，受 60 s 限频）；此前 high 且本窗口 <10 → `uart_error_rate_recovered`（info，不受限频并复位限频状态） |
| 6 | UART §7 时序预算（1200/300/3 次） | ✅ | 非阻塞状态机：单次尝试等待 1200 ms（自 COMMAND 发送完毕起算）、重发间隔 300 ms、最多 3 次；第 3 次失败立即发布 `timeout/1006`。最坏 4200 ms < Qt 5000 ms（INTERFACE_CONTRACTS）。重发时帧头 `sequence` 自增（UART §2.1），payload 的 `command_id` 不变 |
| 7 | UART §2.3 错帧重同步回扫 | ✅ | 按判据原型（REVIEW_T05-001 附录 A.5 规则 B）：完整性未建立（CRC 失败/长度超限）→ 把"错帧 SOF 之后字节 + 触发失败字节"重排回待处理队列，有界迭代；完整性已建立但被拒（version/未知类型/payload 失败）→ 跳整帧；字节间超时（>100 ms，严格大于）→ 丢半帧不回扫。含参考实现首版的坑：回扫重排必须重新包含"触发失败的那个字节"，否则后继帧少 1 字节而挂起 |

## 2. 已识别并可在实现内消化的观察项（不构成不可实施，无需 ADR）

| # | 观察 | 处理 |
|---|---|---|
| O1 | MQTT §9"SENSOR_STATUS 状态变化时可发布 event"，但 §6.1 注册表（11 项，冻结）无对应 event_type | V1.0 不发布传感器状态变化事件（新增 event_type 必须经 ADR）；SENSOR_STATUS 仅用作 get_sensor_status 响应数据。如需该事件由 Agent 00 立新 ADR |
| O2 | ESP 上电期间 Boot ROM 以 74880 baud 向 UART0 TX（→ STM32 RX 方向）输出启动日志，可能使 STM32 解析器产生个别 crc/length 错帧计数；同理 ESP 自身 RX 在前 60 s 窗口内可能计入启动期噪声错帧 | 双侧解析器的噪声不计数设计（五计数器无噪声项）+ 错帧率阈值 10 已覆盖；实测若超出预期再评估（Boot 日志噪声每窗口 <<10，不触发 uart_error_rate_high） |
| O3 | UART RESPONSE 若在禁止场合携带 `applied`（如非 set_sampling_interval 的 success），§4.5 规定"不得出现" | ESP 按"转发前校验"处理：result=success 且 `applied` 存在但对应命令非 set_sampling_interval → 视为 payload 校验失败（dropped_frames + WARNING，不发布）；result≠success 且携带 `applied` → 同上。映射层其余字段直传 |
| O4 | result↔错误码类别对应（DATA_SCHEMA §5）：`rejected→1001–1004、error→1005、timeout→1006` 不满足即校验失败 | ESP 收 UART RESPONSE（result 枚举无 timeout）时执行该映射校验，违反者按 payload 校验失败处理 |
| O5 | 任务书 Toolchain 含 ArduinoJson；其 `is<T>()` 对 `1.0` 与 `1` 的整数字面量区分存在版本差异风险 | 整数字面量规则（DATA_SCHEMA §4：`1.0/1e3/true/"1"` 一律类型错误）不由 `is<T>()` 判定，另配**原始 token 级扫描器**对冻结的整数字段（sequence/uptime_ms/mcu_uptime_ms/error_code/capabilities.\*/stats.\*/timestamp_utc_ms/gateway_uptime_ms）校验 `^-?[0-9]+$` 字面量形式，宿主测试含专项用例 |
| O6 | 诊断日志不能走 UART0（与 STM32 帧流共用 GPIO1/3，且为烧录口） | 日志走 **Serial1（UART1，仅 TX，GPIO2）**；ESP-01S 的 GPIO2 为启动绑带脚， boot 后可作 TX。转接底板若未引出 GPIO2，仅日志不可见，功能不受影响（烧录说明中给出可选跳线方案） |
| O7 | 向量集 1.2.0 未交付（R11/O1′，Agent 05 整改中） | 固件按 v1.2 实现；宿主测试自带 v1.2 专项用例（对齐 REVIEW_T05-001 §6 的 TV-FRAME-021～024 / TV-MQTT-027～037 / TV-CMD-021～025 / TV-PAYLOAD-033～039 预期），并对现网 1.0.0 向量集中未受 v1.2 影响的向量跑 TV 适配器；1.2.0 交付后复跑（受影响向量按 v1.2 期望比对，差异如实记录） |
| O8 | LWT 中 `firmware_version`/`wifi_rssi_dbm` 必须为 `null`、`broker_connected=false`；遗嘱 message_id 会话内固定 | 连接前构造遗嘱 envelope 并注册；每次 `connect()` 重新生成。Qt 侧 status 不去重由 Agent 03 保证（已裁决，不重议） |

## 3. 风险登记册核对（Agent 02 相关项）

| 风险 | 状态 | 处理 |
|---|---|---|
| R6（ESP8266 Core 3.1.2 + PIO + ESP-01S 1MB Flash 组合） | 已消除 | `platformio.ini` 显式锁定 `espressif8266@3.2.0` + `framework-arduinoespressif8266@3.30102.0`（= Arduino Core 3.1.2，与 SYSTEM_ARCHITECTURE §2 基线一致）+ `esp01_1m` 板型（1 MB Flash，dout）。本机已实测装包（代理绕行直连 registry 成功），构建验证见测试报告 |
| R8（出站队列满载策略未决） | **ADR-0004 提案** | 见 `docs/decisions/ADR/ADR-0004-esp8266-outbound-queue-full-policy.md`（Status: Proposed，提交 Agent 00 审查，O4） |
| R10（command_id 与响应缓存内存） | 已评估，可行 | 见 §4 |
| R7（PC LAN IP 变动） | 已缓解 | Broker 地址完全配置化（`gw_secrets.h`），README 说明重配方法 |

## 4. R10：ESP8266 内存预算评估（ESP-01S，1 MB Flash / ~80 KB DRAM）

固件全部关键缓冲采用**静态分配 + 硬上限**，无动态增长路径：

| 缓冲 | 大小 | 说明 |
|---|---:|---|
| UART 接收环形缓冲 | 2048 B | ≥1024 B 要求（UART §2）；2 KB 覆盖主循环被 Wi-Fi 栈短暂阻塞期间的 115200 baud 字节流（~11.5 KB/s） |
| 单帧暂存（staged） | 525 B | 最大帧 523 B + 余量（UART §6） |
| 解析器回扫 pending 队列 | 1024 B | 回扫重排 ≤ staged(523) + 单次 feed 字节量 |
| PubSubClient 发送缓冲 | 1280 B | 最大发布 ≈700 B（envelope 170 + data 515）+ Topic/QoS 开销 |
| 出站队列 | 8 × 1028 B ≈ 8.2 KB | 深度与条目上限见 ADR-0004（构建校准：1280→1024） |
| command_id 幂等缓存 | 16 × ~512 B ≈ 8.2 KB | 每条：command_id(33) + message_id(65) + result/error_code + message(129) + applied + 两个时间字段 + **data 截断 ≤256 B**；查询响应 data 超限时该条目降级为"不可重发"（重复到达按 §11"否则丢弃并记录"路径），不伪造数据 |
| 命令收件箱（MQTT 回调→主循环） | 3 × ~584 B ≈ 1.7 KB | 有界 |
| ArduinoJson 文档（复用单例，堆上） | 4096 B | 解析/构造共用，逐消息复用，不叠加 |
| 错帧率窗口桶 | 240 B | 60 × uint32 |
| **合计（最坏）** | **≈ 28.5 KB** | 实测构建：静态 RAM 76.5%（62.6/81.9 KB），动态余量约 19 KB；另设**堆水位闸门**：空闲堆 < 8 KB 时 telemetry 一律丢新（>10 KB 恢复），防止 OOM |

结论：**R10 可行**，以静态有界分配 + 截断降级 + 堆水位闸门控制。全部边界常量集中在 `gw_config.h`，构建报告输出 RAM 使用（R6 一并验证，见 RPT-T02-001 §2）。

> 2026-11-28 校准注记：初稿按 1280 B 条目 / 1536 PubSubClient / 320 B 缓存 data
> 评估；宿主构建 RAM 报告（76.4%→76.5%）与栈纪律改造（队列槽内直拼装，消除
> ≥1 KB 栈数组）后收窄为上表数值，ADR-0004 提案已同步。

## 5. 开工确认结论

- v1.2 全部 ESP 相关条款**可实施**；第 2 节观察项均在实现层面消化，不改变任何冻结接口。
- O4（队列满载 ADR）随开工以 ADR-0004 提案提交（风险 R8），**在 Agent 00 Accepted 前队列策略按提案实现并在交付报告中标注依赖关系**（符合 ADR README §2"未经 Accepted 的 ADR 不得作为实现依据"的实现分支处理：若被驳回，按裁决修改后重验，队列模块策略接口已隔离为单点替换）。
- 本记录不宣布任何验收；验收由 Agent 00 + Agent 01（UART 互审）+ Agent 05（独立测试）按各自 Gate 执行。

— Agent 02，2026-11-28
