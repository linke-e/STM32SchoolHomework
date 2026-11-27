# ADR-0003：O1 审查裁决与协议基线 v1.2（判据缺陷与 v1.1 自身缺陷修正）

- **Status:** Accepted
- **Date:** 2026-11-27
- **Author:** Agent 00
- **Decision Owner:** Agent 00
- **Approvers:** Agent 00（对 Agent 05 O1 交付的审查）；议题由 Agent 05 经 RPT-T05-001 提出（Q1–Q7）。**Agents 01/02/03/04 尚未开工、未参与审查**——其开工首项义务为核对 v1.2 可实施性，不可实施即提新 ADR（见 §7）。
- **Related:** ADR-0001、ADR-0002；RPT-T05-001（`tests/reports/SIMULATED/`）；REVIEW_T05-001（`docs/reports/REVIEW_T05-001_o1.md`，含实证附录）；UART/MQTT/DATA_SCHEMA/DATABASE_SCHEMA/INTERFACE_CONTRACTS v1.2.0

## 1. Context
Agent 05 交付 M0 遗留项 O1（协议测试向量集 + 模拟器骨架，121 条可执行向量全 PASS，SIMULATED）。Agent 00 按"独立验证、不以实现者自测替代"原则复核：独立复跑结果一致（128 = PASS 121 / FAIL 0 / NOT_RUN 7），所有权无越界，帧/MQTT/命令域断言为真实的"向量字面期望 vs 实际"比对。

但复核同时发现两类问题：

1. **Agent 05 提请裁决的 7 项解释性约定（Q1–Q7）**——v1.1 对这些细节未完全冻结。
2. **v1.1 基线自身的缺陷**——Agent 00 在对照判据精读协议时发现，其中多项经探针实证：
   - 遗嘱（LWT）message_id 在一次会话内固定，而 v1.1 要求 Qt 对所有消息按 message_id 幂等 → **第二次掉线被当作重复丢弃，设备永久显示在线**。
   - `sensors` 以 sensor_id 单列作主键，而 sensor_id 仅"设备内唯一" → 两台设备的 `sensor_001` 相互覆盖，**读数归属错乱**。
   - 冻结索引 `telemetry_values(sensor_id, metric_key)` 且缺外键子键索引 → 6 万条消息（约 3.5 天）数据量下历史分页 **约 7.3 s**、单指标 1 小时曲线 **约 22.8 s**（全表扫描）。
   - envelope"七字段全部必填"与 command/response 示例互相矛盾；错帧重同步起点、ESP 单次等待时长、CleanSession、整数位宽、若干字段必填性/格式均未冻结。
3. **判据（test oracle）本身的缺陷**（见 REVIEW_T05-001 §3）：行尾锚点放行尾随换行、telemetry 路径放行 `status=error`+`error_code=0`、查询响应 `data` 完全未校验等。

M0_GATE_REVIEW 对 G4（数据库接口冻结）在 v1.1 时的 PASS 判定**是错误的**，本 ADR 予以更正。

## 2. Problem Statement
在 M1 实现开工前，使协议/数据模型/数据库达到"所有字段和边界无歧义"且**内部一致、可实测**，并使判据与协议逐条对齐。不解决：各模块的实现方案选择、Agent 06 的部署事项、ESP 出站队列满载策略（另案，风险 R8）。

## 3. Proposed Decision

### 3.1 裁决 Agent 05 的解释性约定
| 编号 | 议题 | 裁决 | 落点 |
|---|---|---|---|
| J1 (Q1) | version 错帧、payload 失败帧计入哪个计数器 | 均计 `dropped_frames`；冻结校验顺序（长度→CRC→version→type→payload），**一帧只归因首个失败项**，不叠加计数 | UART §6.1/§6.2 |
| J2 (Q2) | 指标越界在传输层是否拒绝 | **不拒绝、只告警**（透传）；职责分层：驱动侧强制标 error/2002，Qt 入库侧**逐 metric 拒收**并生成 `sensor_error` 事件 | DATA_SCHEMA §2、DB §4.2 |
| J3 (Q3) | UART RESPONSE `message` 必填性 | **必填**，1..128 可打印 ASCII | UART §4.5 |
| J4 (Q4) | 多项违例并发的判定顺序 | **1004 最先**（安全闸门）；随后白名单 1001 → 参数 1002 → 范围 1003；1004 响应发布在**网关自身** Topic | MQTT §7.4 |
| J5 (Q5) | 无参命令携带参数 | **严格拒绝 1002**，并推广到全部命令：parameters 键集必须与定义**完全一致**（多、少均为 1002） | MQTT §8 |
| J6 (Q6) | response 的 command_id 无法关联 | Qt 侧仅记录、不驱动状态迁移；修正 UART §4.5 自相矛盾规定：STM32 对缺失/非法 command_id 的 COMMAND **丢弃并计数、不响应** | IC 命令生命周期、UART §4.5 |
| J7 (Q7) | stats 缺键、噪声字节、溢出计数 | `stats` 全有或全无；噪声字节不计数；`buffer_overflow` 按"溢出事件"在接收环形缓冲上计数 | UART §4.3/§6.2 |

### 3.2 修正 v1.1 缺陷
| 编号 | 缺陷 | 决策 |
|---|---|---|
| J8 | envelope 必填性矛盾 | 以**按类型必填矩阵**取代"七字段全部必填"：网关产生的四类消息携带两个时间字段；command 携带 `timestamp_utc_ms`（Qt 生成时刻），不携带 `gateway_uptime_ms` 与 `data`；`data` 仅查询类 success 响应必填 |
| J9 | 遗嘱固定 message_id × 幂等 | **status 不做 message_id 去重**，最后到达者为准；幂等范围限 telemetry/event/response；遗嘱 message_id 每次连接新生成 |
| J10 | CleanSession 未规定 | **两端 CleanSession=true**：不排队离线命令，杜绝跨会话乱序重投（status"最后到达者为准"的安全前提） |
| J11 | 无周期状态刷新 | ESP 在线期间每 60 s 发布 retained status（携带当前 RSSI） |
| J12 | UART 错帧率无定义、无恢复事件 | 冻结错帧数公式（ESP 自身接收侧四个帧级计数器的窗口增量）；新增 `uart_error_rate_recovered`（注册表 10 → 11 项） |
| J13 | 错帧重同步起点未规定 | **完整性未建立**（CRC 失败/长度超限）→ 从错帧 SOF 之后回扫；**完整性已建立但被拒** → 跳整帧；字节间超时 → 不回扫 |
| J14 | 整数位宽未规定 | `sequence`/`uptime_ms`/`gateway_uptime_ms`/`stats.*` 为 uint32；整数型字段必须为 JSON 整数字面量 |
| J15 | sensors 全局主键 | 主键改为 **(device_id, sensor_id)**；`telemetry_values` 新增 `device_id` 与复合外键 |
| J16 | 索引集导致秒级查询 | 废止有害的 `telemetry_values(sensor_id, metric_key)`，新增外键子键索引 `idx_telemetry_values_message`（分页约 7.3 s → 约 1.6 ms，1 小时曲线约 22.8 s → 约 1.7 ms）；评估并否决 4 列查询索引（更慢且写入成本 +27%） |
| J17 | ESP 单次等待未规定、预算与 Qt 超时不协调 | STM32 执行时限 1000 ms；ESP 单次 1200 ms / 间隔 300 ms / 最多 3 次；最坏 4200 ms < Qt 5000 ms |
| J18 | 格式与上限不精确 | `schema_version` `^[0-9]+\.[0-9]+$`；`message_id` `^[A-Za-z0-9_-]{1,64}$`；ID 精确整串匹配；severity **必须等于**注册表值；字符串/数组上限（sensors ≤8 等）；发送方字符串仅可打印 ASCII；`unavailable ⇔ 2003`；result↔错误码类别对应 |
| J19 | 查询响应 data 未要求校验、映射表述不一致 | 接收方必须按 §7.3 结构校验；`data` = UART payload 去 device_id 后**平铺**；ESP 以"命令后首帧同类型消息"关联查询响应 |
| J20 | ESP 命令并发/重复未规定 | ESP **串行**处理（同一时刻 1 条，处理期间到达者丢弃+日志）；对 command_id 幂等（最近 16 条，重发缓存响应，不再转发 UART） |

### 3.3 判据整改
Agent 05 须按 REVIEW_T05-001 §5 的整改清单（CR-05-01 起）修正判据并把向量集升版至 v1.2，复跑后提交 RPT-T05-002。

## 4. Alternatives Considered
| 议题 | 备选 | 不采纳原因 |
|---|---|---|
| J9 遗嘱×幂等 | 保留全量去重，要求 ESP 每次连接生成新遗嘱 id | 可行但不充分：协议无法约束实现选择，且历史遗嘱重投仍会被吞；必须在接收端免除 status 去重才稳健。二者并用（见决策） |
| J9 | 用 gateway_uptime_ms 做单调序守卫，丢弃过期 status | **不可行**：遗嘱中的 gateway_uptime_ms 是连接时刻的固定值，必然早于其后的 online → 会把真实的 offline 判为过期 |
| J13 重同步 | 维持判据现行为（跳过整个错帧） | 两种策略互不占优（附录对照）：跳整帧在"假 SOF 紧邻真实帧"与"RX overrun 丢字节"两种场景下丢失后继真实帧，回扫均恢复；回扫在"`AA 55` 周期洪泛紧邻真实帧"下会吞掉该帧（由 100 ms 超时恢复）。按现实发生概率（overrun 常见、周期洪泛罕见）选择回扫。其余回归场景两者结果一致 |
| J13 | 增加"PAYLOAD 态内遇 SOF 即中止当前帧"的提前重同步 | 对 overrun 场景有效，但对假 SOF 紧邻场景无效，且引入第二条需实现的规则；100 ms 超时已兜底 |
| J15 sensors 主键 | 维持 sensor_id 单列主键，约定多设备时 sensor_id 全局唯一 | 与 DATA_SCHEMA"设备内唯一"的定义冲突，且把约束推给未来部署；复合主键代价极低且已实证 |
| J16 索引 | 维持 v1.1，靠分页/缓存规避 | 约 22.8 s 的单指标查询无法靠分页缓解（规划器选择按 sensor/metric 索引扫描全历史）；仅补外键子键索引即降至约 1.7 ms |
| J16 索引 | 另加 `telemetry_values(device_id, sensor_id, metric_key, message_id)` | 实测无收益：时间范围总在 messages 侧，规划器以 m 驱动最优；该索引被选用时反而更慢（7 天曲线约 414–423 vs 约 346–356 ms），写入成本 +24–27% |
| J8 envelope | 把 command/response 的专属字段统一收进 `data` | 结构更整齐，但需重写 46 条向量与判据，收益仅为一致性；保留 v1.0 以来的顶层字段形态，仅补齐必填矩阵 |
| J3 message | 按可选处理（零返工） | 与项目"错误必须携带人类可读 message"的错误语义不一致；MCU 侧常量字符串成本为零 |
| J17 时序 | 缩短 STM32 执行时限至 500 ms 换取更大余量 | 1000 ms 已冻结且对早期固件更宽容；调整 ESP 参数即可获得约 800 ms 余量 |

## 5. Interface Impact
完整分析见 [IMPACT_ANALYSIS_ADR-0003](../IMPACT_ANALYSIS_ADR-0003.md)。本 ADR 修改了 UART 帧处理语义、MQTT JSON 字段必填性、数据库主键与索引、事件注册表——均属 AGENTS.md 定义的接口变更红线，故以 ADR 留档。时点仍在任何下游实现开工之前。

## 6. Compatibility
- 无存量实现代码、无存量数据；SQLite 空库按 v1.2 迁移 001 初始化。
- 线协议标识不变：帧 `version=0x01`、`schema_version="1.0"`、`protocol_version="1.0"`。
- 文档版本 1.1.0 → 1.2.0。v1.1 的以下内容作废：七字段全必填、全量 message_id 去重、RESPONSE.message 可选的隐含解释、`telemetry_values(sensor_id, metric_key)`、sensors 单列主键、"无法关联的 COMMAND 按 rejected 处理"。
- Agent 05 向量集 1.0.0 对 v1.2 **不再完全有效**，须升版（§3.3）。

## 7. Affected Modules & Owners
| 模块/目录 | Owner | 需要的改动 | 开工确认义务 |
|---|---|---|---|
| docs/protocol、docs/database、docs/agents/INTERFACE_CONTRACTS | Agent 00 | 已完成 v1.2 | — |
| tools/simulators/protocol、tests/vectors、tests/runners、tests/db_fixture | Agent 05 | 判据缺陷修复 + 向量集升版 1.2.0 + fixture 按 v1.2 DDL（REVIEW_T05-001 §5） | 已参与（议题提出方） |
| firmware/stm32 | Agent 01 | 输入基线改为 v1.2：重同步回扫、计数器归因、uint32、RESPONSE.message、ASCII、COMMAND 关联规则、1000 ms 执行时限 | **开工首项**核对可实施性；UART 回扫与 DHT22 时序共存须重点评估（UART §11） |
| firmware/esp8266 | Agent 02 | 输入基线改为 v1.2：envelope 必填矩阵、CleanSession、status 刷新、命令处理顺序/串行/幂等、时序预算、错帧率评估 | **开工首项**核对可实施性；内存（最近 16 条 command_id 与响应缓存）须评估 |
| qt-app infrastructure | Agent 03 | v1.2 DDL（复合主键/索引/规范 DDL）、status 不去重、解析期归一化、八步校验 | **开工首项**核对可实施性 |
| qt-app presentation/business | Agent 04 | DeviceStatus optional 字段、rejectedMetricCount、UI 并发/离线约束 | **开工首项**核对可实施性 |
| deploy/emqx | Agent 06 | ACL 无变化；CleanSession 不涉及 Broker 配置 | 无 |

## 8. Test Plan
- **判据自检（Agent 00 复核用）**：本 ADR 的 J13/J15/J16 均有可复现实证脚本与输出，收录于 REVIEW_T05-001 附录 A。
- **Agent 05**：按 REVIEW_T05-001 §5 新增/修订向量（TV-FRAME-021 起、TV-PAYLOAD-034 起、TV-MQTT-027 起、TV-CMD-021 起、TV-DB-015 起），全量复跑，提交 RPT-T05-002；Agent 00 复核。
- **Agent 01/02（M1）**：TV-CRC-001 验签；解析器通过 TV-FRAME 全组（含回扫向量）；坏 CRC 帧不得发布遥测。
- **Agent 03（M1）**：`--impl product` 复跑 TV-DB 全组；EXPLAIN QUERY PLAN 无 `SCAN`（曲线/分页查询）。
- 硬件项（HARDWARE，M3/M4）：RX overrun 注入后的后继帧恢复；第二次掉线的 offline 呈现；历史查询响应时间。

## 9. Consequences
- 正面：消除 v1.1 的 20 项缺陷与 7 项未决约定；三个严重缺陷（二次掉线丢失、跨设备数据污染、秒级查询）在实现前被拦截；判据与协议逐条对齐。
- 负面：协议基线在 M0 内二次升版，Agent 05 产生一轮返工；回扫规则使解析器实现复杂度略增（推荐读索引回退，见 UART §11）；**回扫在周期性 `AA 55` 洪泛后会多丢 1 帧**（已知局限，靠字节间超时恢复）；ESP 新增串行/幂等/状态刷新职责。
- 风险登记：DHT22 位时序与 UART RX 中断共存（R9）、ESP command_id 缓存内存（R10），见 M0_GATE_REVIEW §5。

## 10. Revisit Trigger
- 实测表明回扫规则在目标 MCU 上引入不可接受的 CPU 抖动（→ 新 ADR）。
- 实测 WAL/索引在目标环境的性能或可靠性不达预期（→ 新 ADR）。
- Agent 01/02/03/04 开工确认时发现任一条款不可实施（→ 新 ADR，不得静默偏离）。

## 11. Decision Record
- 决定：Accepted（2026-11-27，Agent 00）
- 理由摘要：全部条款均有实证或明确的工程依据，且处于零实现成本时点。
- 审查参与：Agent 05（提出 Q1–Q7，经 RPT-T05-001）；Agent 00（裁决）。
- 通知：Agent 01–04 尚未开工，其任务书 Inputs 已指向 v1.2 并载明开工确认义务；Agent 05 经 REVIEW_T05-001 整改清单通知；Agent 06 无影响。Project Owner 可推翻本 ADR 的任何条款。
