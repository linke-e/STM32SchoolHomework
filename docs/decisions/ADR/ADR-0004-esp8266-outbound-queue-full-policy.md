# ADR-0004：ESP8266 出站队列深度与满载丢弃策略

- **Status:** Accepted（有修正，2026-11-28，见 §11；修正案 A1–A3 为验收条件）
- **Date:** 2026-11-28
- **Author:** Agent 02（ESP8266 Firmware Engineer）
- **Decision Owner:** Agent 00（或授权审查者）
- **Approvers:** 待批准（Accepted 后填写）
- **Related:** SYSTEM_ARCHITECTURE.md §7（"队列满策略由 ADR 明确"的委托条款）；M0_GATE_REVIEW §5 风险 R8、§6 遗留项 O4；MQTT_PROTOCOL.md v1.2 §2（QoS/retain 矩阵）、§6（publish_failed 事件）；UART_PROTOCOL.md v1.2 §7（命令时序）；ADR-0003（基线 v1.2）；AGENT_02_ESP8266.md（任务书 Scope 11）

## 1. Context（背景与约束）

ESP8266 网关的所有 MQTT 发布（telemetry/status/event/response）经由一条出站队列与 Wi-Fi/Broker 解耦。Broker 断连（Wi-Fi 掉线、EMQX 重启、路由器故障）期间消息必须暂存，否则命令响应与链路事件将永久丢失；但 ESP8266 DRAM 仅 ~80 KB（Wi-Fi 栈占用后可用堆 ~40 KB），队列必须**有界**（AGENTS.md 工程质量：缓冲区必须有界）。SYSTEM_ARCHITECTURE §7 明确 V1.0 不承诺无限离线缓存，并把"队列深度、满载丢弃策略、丢弃计数上报"委托本 ADR 决策。

已核实的事实：
- 消息类型存在天然不对称：telemetry 是周期流（默认 5000 ms 一条，可持续产生）；response/event 是低频但语义关键消息；status 是快照（"最后到达者为准"，MQTT §5），且 retain 属性使旧值会被新值覆盖。
- Qt 命令超时 5000 ms（INTERFACE_CONTRACTS）：超过 5 s 才送达的 response 不再改变 UI 终态，仅作迟到记录（INTERFACE_CONTRACTS 命令生命周期）。
- status 表达"当前在线快照"，过期的 queued online status 毫无价值且有害（若在更晚的 offline LWT 之后投递，将把设备错误地翻回 online——虽然 Qt 以最后到达者为准，乱序仍会造成窗口期错误）。
- event 注册表 11 项冻结，`publish_failed` 语义为"一条 QoS 1 消息达到客户端最大重试仍未发布成功"（MQTT §6.1）；status data 字段集冻结（4 键），丢弃计数无处可放，只能走串口诊断输出。
- 内存预算见 T-02 开工确认记录（R10 评估）：队列静态预算 ≤10 KB。

## 2. Problem Statement

为 ESP8266 出站队列确定：队列深度、单条目大小上限、满载时的丢弃规则（按消息类型）、重试与放弃规则、丢弃的计数与上报途径——使断连期间的行为完全确定、内存严格有界、且不损害命令响应与安全事件的送达概率。

**不解决**：离线缓存补传（V1.0 范围外）、QoS 1 的端到端 exactly-once（协议已按 at-least-once + 接收端幂等设计）、EMQX 侧排队（CleanSession=true 已排除）、任何协议字段变更。

## 3. Proposed Decision（提议决策）

### 3.1 队列结构

- 单条 FIFO 出站队列，**深度 8 条**，单条目 payload 预算 **1024 字节**（含 envelope 序列化文本；最大合法消息 ≈ envelope 170 B + data 515 B = 685 B，预算取 1.5× 余量；超预算的消息构造失败即丢弃并计数，不产生残缺发布）。最坏静态占用 8 × 1028 ≈ 8.2 KB，计入 R10 预算。（注：初稿为 1280 B，宿主构建 RAM 报告校准后收窄至 1024 B，见 T-02 交付报告 §构建。）
- 消息分三个处理类：

| 类 | 消息 | 满载行为 | 专属上限 |
|---|---|---|---|
| 快照类 | status（retained） | **合并（coalescing）**：队列中至多 1 条 status，新 status 原地替换旧 status 的 payload（保留旧条目的位置与 message_id？——否：**替换为全新 envelope（新 message_id）**，因 status 语义为"最后到达者为准"且发送方每次发布生成新 message_id） | 1 |
| 关键类 | response、event | **丢新（drop-newest）**：队列满时拒绝入队并计数 | 8（与队列同界）；且 telemetry 最多占 6 槽，**保留 ≥2 槽**给关键类 |
| 流类 | telemetry | **丢旧换新（evict-oldest）**：满且无空槽时，淘汰队列中最旧的 telemetry 条目后入队；若队列中无 telemetry（如被关键类占满），则丢弃本条新 telemetry 并计数 | 6 |

- 状态类 offline 不经队列（离线发布不可达；offline 呈现由 LWT 承担）；online retained status 正常入队。
- LWT 由 Broker 代发，不占用队列。

### 3.2 发布与放弃规则（publish_failed 的定义）

- **已连接**：逐条出队发布（QoS 1，retain 仅 status）。`publish()` 失败（TCP 错误/缓冲不足）→ 条目回队首，同一循环周期不重试；累计失败尝试 ≥3 次或条目年龄 >15 s → 放弃该条：计数 + 触发 `publish_failed` 事件（warning，受 60 s 限频）。
- **未连接**：条目原地等待，不计尝试、不做年龄老化（断连期间无人监听，放弃无意义；重连后按序倾泻）。
- 上述"客户端最大重试 = 3 次/或 15 s 年龄"是对 MQTT §6.1 中"客户端最大重试"在 PubSubClient（无内建 PUBACK 重试）之上的网关侧定义；QoS 1 的 broker 侧重投由接收端幂等消化（telemetry/event/response 按 message_id；status 不去重）。
- 队列倾泻顺序：严格 FIFO（合并后的 status 以其当前位置为准）。重连完成（订阅恢复）后先发布 retained online status，再倾泻队列，最后恢复常规采样发布，保证 Qt 先看到 online。

### 3.3 堆水位闸门（防 OOM）

空闲堆 < 8 KB（`ESP.getFreeHeap()`，启动后每 5 s 采样）→ 进入应急态：telemetry 入队一律按丢新处理（不再淘汰旧条目），直至堆恢复 >10 KB。应急丢弃计数入 `tx_dropped_telemetry`。（注：初稿为 10/12 KB，宿主构建 RAM 报告（静态 ~62.5 KB / 81.9 KB，动态余量按 Wi-Fi 栈占用估计）校准后调整为 8/10 KB。）

### 3.4 丢弃与失败计数（uint32，回绕不报错；经串口诊断输出上报）

| 计数器 | 触发 |
|---|---|
| tx_dropped_telemetry | 流类丢旧换新的被淘汰数 + 满载丢新数 + 应急态丢新数 |
| tx_dropped_event | 关键类 event 满载丢新数 |
| tx_dropped_response | 关键类 response 满载丢新数 |
| tx_dropped_status_replaced | 快照类被替换的旧 status 数（非丢失：被新值取代） |
| tx_dropped_oversize | 构造超 1280 B 预算的消息数 |
| tx_publish_failed_attempts | 达到放弃条件的消息数（触发 publish_failed 事件的同一批） |

上报途径：Serial1（GPIO2）诊断行 + 每次重连完成后的诊断汇总行。**不**加入 MQTT status data（其字段集冻结，4 键）；若未来需要经 MQTT 上报，须按 ADR 扩展注册表（telemetry/status data 或新 event_type）。

## 4. Alternatives Considered（备选方案）

| 方案 | 优点 | 缺点/风险 | 不采纳原因 |
|---|---|---|---|
| A. 统一丢旧（所有类型 evict-oldest） | 实现最简单；数据新鲜度同流类 | 重连后旧 response（Qt 已超时）成串倾泻，占用带宽并产生大量"迟到响应"记录；旧 status 可能在新 status/LWT 之后乱序到达造成状态回跳 | 伤害关键类语义，违反 status 快照性质 |
| B. 统一丢新（所有类型 drop-newest） | 关键类永不淘汰；实现简单 | 持续断连期间每条新 telemetry 都被丢，重连瞬间倾泻的是断连前的旧数据快照，最新样本反而缺失 | 监控场景下"要最新数据"，与用例相反 |
| C. 深队列/无界队列（如 64 条） | 断连几十秒内近乎无损 | 最坏 64 × 1280 ≈ 80 KB，直接超出 ESP8266 DRAM；违反 AGENTS.md 有界缓冲强制项 | 内存不可行 |
| D. 不设队列（publish 即丢弃） | 零内存成本 | 秒级抖动（EMQX 重启、Wi-Fi 漫游）即丢响应与事件；M3 联调断线恢复场景频繁出现假性丢响应 | 削弱可验收性；事件丢失不可接受 |
| E. 仅 telemetry 丢旧、其余丢新、无预留槽 | 规则更少 | 关键类可被 8 条 telemetry 完全挤出（断连期间 40 s 即填满），response/event 无保障 | 预留 2 槽的代价仅是 telemetry 缓冲从 8 降到 6（断连期 30 s 覆盖 → 24 s），换来关键类确定性 |

## 5. Interface Impact（接口影响）

**无冻结接口变更**：不涉及 UART 帧格式、MQTT Topic/QoS/retain/JSON 字段、错误码注册表、数据库结构、Qt 公共 API。策略完全位于网关固件内部（队列是实现细节，其对外行为——QoS 1、retain、消息顺序约束由现有协议约束）。按 ADR-TEMPLATE §5 的说明，无需附 IMPACT_ANALYSIS。与现有协议条目的相容性：
- MQTT §5 status"最后到达者为准"：合并策略使状态不产生中间抖动，相容。
- MQTT §6.1 publish_failed：3.2 给出网关侧"最大重试"的定义，语义一致。
- SYSTEM_ARCHITECTURE §7"队列有界、满策略由 ADR 明确"：本 ADR 即该委托条款的落点。

## 6. Compatibility（兼容性）

- 无存量实现、无存量数据；策略为固件内部行为，外部不可观测（除丢弃造成的消息缺失本身）。
- 若策略日后调整（如队列深度），仅改本 ADR + `gw_config.h` 常量，无协议/向量影响。
- Agent 05 的 TV-MQTT/TV-CMD 判据不依赖队列行为（单消息粒度）；集成测试的断连场景将以计数器串口输出作核对点。

## 7. Affected Modules & Owners（受影响模块与 Owner）

| 模块/目录 | Owner | 需要的改动 | 是否阻塞 |
|---|---|---|---|
| firmware/esp8266/src/core/outbound_queue.* | Agent 02 | 按本 ADR 实现（深度/类别/合并/淘汰/计数） | 否（Accepted 前按提案实现，Rejected 则按裁决修改——策略逻辑隔离在单一模块内，替换成本被有意最小化） |
| firmware/esp8266/src/main.cpp、src/platform/mqtt_manager.* | Agent 02 | 接入闸门与计数上报 | 否 |
| docs/reports（风险登记册 R8 状态） | Agent 00 | 本 ADR Accepted 后回填 OPEN → CLOSED | 否 |

## 8. Test Plan（测试计划）

| 级别 | 场景 | 判定 | 执行 |
|---|---|---|---|
| Unit（宿主，SIMULATED） | telemetry 连续灌满 → 丢旧换新计数；status 二连发 → 合并为 1 条且 message_id 更新；response 满载 → 丢新计数；telemetry 6 槽上限 + 2 槽预留；oversize 拒绝；FIFO 倾泻顺序；堆水位闸门开/关 | 宿主断言全 PASS | Agent 02 宿主测试（tests/host），报告附命令与输出 |
| Component（SIMULATED） | 断连 60 s（模拟器侧停止 broker）→ 期间遥测丢弃计数单调、重连后 retained online 先行、队列倾泻顺序正确 | 行为断言 | Agent 05 独立验证（M1–M2） |
| HARDWARE（M3） | 真实 ESP-01S：Wi-Fi 断电 60 s 再恢复；EMQX 重启；期间发命令 | 丢弃计数与串口日志一致；命令在断连期超时（Qt 呈现 timeout）、恢复后无残留响应错序；retained status 最终为 online | Agent 05/06（M3 联调，NOT_RUN 待硬件） |

## 9. Consequences（后果）

- 正面：断连行为完全确定；关键消息（response/event）有确定性送达保障；status 永不乱序过期；内存严格有界且计入 R10 预算；丢弃可观测（计数器 + 串口诊断）。
- 负面：持续断连期间 telemetry 历史出现缺口（即"不承诺离线缓存"的代价，Qt 侧以收到的序列检测丢失）；丢弃计数不经 MQTT 可见（status 字段集冻结）；PubSubClient 无 PUBACK 超时重发，TCP 层静默丢失的已发出消息不重发（本地 EMQX + 接收端幂等下风险可接受，如实记录）。
- 新风险登记：**R12**——Wi-Fi 栈长时间阻塞主循环（>170 ms）可致 UART 环缓冲溢出（2048 B @115200 baud），触发 buffer_overflow 计数与错帧率上升；缓解：MQTT/网络操作全部非阻塞化 + 环缓冲 2 KB + 回扫恢复，硬件测试含长阻塞观测。

## 10. Revisit Trigger（重新评估触发条件）

- 实测堆水位闸门频繁触发（遥测正常速率下即 <10 KB 空闲堆）→ 重新评估队列深度/条目预算（新 ADR）。
- M3 硬件联调发现断连期 response 丢失影响验收 → 评估提高预留槽或 response 独立小队列（新 ADR）。
- V1.x 若支持离线补传需求 → 本 ADR 由新 ADR Superseded。

## 11. Decision Record（裁决记录）— 由 Decision Owner（Agent 00）于 2026-11-28 填写

- **决定：Accepted（有修正）**。分类策略（快照合并 / 关键类保 2 槽丢新 / 流类丢旧换新 6 槽上限）、发布放弃规则（3 次或 15 s → publish_failed）、堆水位闸门机制均获批准；Agent 00 已对 `outbound_queue.cpp` 与提案的一致性抽查核对（策略核心一致，见 REVIEW_M1-001 §3）。裁决记录见 `docs/reports/REVIEW_M1-001_t01_t02_t03.md`。
- **修正案（实现义务，随 T-02 验收条件执行）**：
  - **A1 成对恢复事件保护**：`*_recovered` 事件入队时，若其成对 `*_lost` 事件正在队列中，允许以 recovered **置换**该 lost 条目（同类置换、不计丢失、新增计数器 `tx_recovered_replaces_lost`）；不在队列时按现行丢新。理由：丢新可能拆散 lost/recovered 对，使 Qt 事件流滞留"心跳丢失"到下一周期。落点 `outbound_queue.*`（单点，Agent 02）。
  - **A2 status 满载丢弃的计数语义**：队列满且无既有 status 条目时，新 status 被丢弃，现行实现计入 `tx_dropped_status_replaced`，与 §3.4"被替换（非丢失）"定义矛盾——增设 `tx_dropped_status`（真实丢失）并与 A1 一并修正；本文 §3.4 残留的"1280 B"更正为 1024 B（勘误随 A1/A2 提交，正文不重写）。
  - **A3 水位闸门实测门**：8/10 KB 阈值存在"常态落入应急区"风险（构建静态 RAM 已达 76.5%，Wi-Fi 栈运行期堆占用未实测）；M3 硬件 H-12 必须实测正常连接态空闲堆，若 <12 KB 经 minor ADR 重调阈值，禁止未实测即调参。
- 日期：2026-11-28
- 理由摘要：R8 的最小可行解；修正不改变核心决策，仅补齐事件对保护、计数语义与实测门。
- 通知：Agent 02（本 §11 + REVIEW_M1-001 CR-T02-4）；Agent 05（M3 断连场景以丢弃计数器串口输出为核对点）；风险登记册 R8 已随之关闭（M0_GATE_REVIEW §5）。
