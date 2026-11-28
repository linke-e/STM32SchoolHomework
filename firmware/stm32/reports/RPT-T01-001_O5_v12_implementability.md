# RPT-T01-001 — Agent 01 开工确认：UART/DATA_SCHEMA v1.2 可实施性核对（M0 遗留项 O5）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T01-001 |
| **Owner** | Agent 01（STM32 Firmware Engineer） |
| **依据** | ADR-0003 §7/§8；M0_GATE_REVIEW §6 遗留项 O5；任务书 AGENT_01_STM32.md「开工确认义务」 |
| **核对对象** | UART_PROTOCOL.md v1.2.0、DATA_SCHEMA.md v1.2.0、MQTT_PROTOCOL.md v1.2.0（§8/§11）、INTERFACE_CONTRACTS.md v1.2.0、DATABASE_SCHEMA.md v1.2.0（仅引用面） |
| **日期** | 2026-11-28 |
| **结论** | **v1.2 全部条款在 STM32F103C8T6（64 KB Flash / 20 KB RAM）+ Keil MDK-Lite 上可实施，无需 ADR，开工。** 32 KB 代码上限为估算，首个 CubeMX 工程将实测（R2 验证义务，见 §7） |
| **状态词汇** | PASS / NOT_RUN（仅本报告内使用） |

---

## 1. 逐条核对结论

### 1.1 UART §2.3 错帧重同步回扫 — PASS
- v1.2 规则：完整性未建立（CRC 失败 / `payload_length > 512`）→ 从错帧 SOF 之后（首字节为 version）重新扫描；完整性已建立但被拒 → 跳整帧；字节间超时 → 丢弃不回扫。
- 实现路径（与 UART §11 推荐一致）：接收环形缓冲 + 解析器**读索引回退**。错帧时把读索引回退到 `frame_start + 2` 并复位状态机重新消费，无二次拷贝、无递归，为有界迭代（每次回扫最多重放 ≤523+2 字节）。语义与 REVIEW_T05-001 附录 A.5 参考原型（`staged_before[2:] + [trigger byte]` 重排回队列）逐字节等价：环形缓冲采用**满则丢弃新字节**策略（§6.2「无法接纳新字节」），写索引永不越过读索引，因此 `frame_start..wr` 区间数据在回扫时始终完整有效。
- 已知局限（ADR-0003 已裁决）：`AA 55` 周期洪泛紧邻真实帧时洪泛尾部假帧头会吞掉该真实帧，由 100 ms 字节间超时恢复（多丢 1 帧）。接受，无实现侧缓解动作。
- 结论：可实施。

### 1.2 UART §6.1 校验顺序 / §6.2 计数归因 — PASS
- 顺序 `payload_length ≤ 512 → CRC → version == 0x01 → message_type 已知 → payload JSON/schema`，一帧只归因首个失败项：解析器为单遍状态机，判定点天然有序（长度判定于帧头完成时、CRC 于整帧完成时、version/type 于 CRC 通过后、payload 最后）。
- `payload_length > 512` 在帧头读取完成时即拒绝，**不缓冲 payload**（§2 明文），回扫从 SOF+2 重放已接收的帧头字节——与 A.5 原型语义一致。
- 五计数器 uint32 回绕不报错；`buffer_overflow` 按「溢出发生→解析器消费恢复」周期计 1：ISR 侧置溢出活跃标志，解析器排空后清零并 +1。噪声字节（未形成 SOF）不计数。
- 结论：可实施。

### 1.3 UART §4.5 RESPONSE.message 必填 — PASS
- 所有 RESPONSE 由固定 ASCII 常量字符串构造（如 `"sampling interval updated"`、`"unknown command"`），长度 1..128，零运行时成本。`applied` 仅 set_sampling_interval success 响应携带，其余情形不输出。
- 结论：可实施。

### 1.4 DATA_SCHEMA/UART §5 ASCII 与整数字面量 — PASS
- **发送方**：本固件序列化输出仅含 ASCII 常量（device_id/sensor_id/sensor_type/status/message/error_message）与整数（uint32 计数字段）及 0.1 精度定点数（指标值以 ×10 整数表示，格式化为 `d.d` 整数.一位小数，恒为合法 JSON number，不产生 NaN/Infinity）。不存在任何运行时用户输入进入字符串字段，`AA 55` 不可能出现在 payload（§2.3 回扫安全前提自动满足）。
- **接收方**：自研 json_lite 解析器强制：整数型字段必须为 `^-?[0-9]+$` 字面量（`1.0`/`1e3`/`true`/`"1"` 一律类型错误）；payload 先经 UTF-8 校验，非法即整帧失败（计 `dropped_frames`）；NaN/Infinity token 即整帧失败。
- 结论：可实施。

### 1.5 UART §7 命令执行时限 1000 ms — PASS
- COMMAND 帧在主循环中由解析器交付后立即同步处理：JSON 解析 + 校验 + 应用 + 响应构造全程非阻塞、无网络/传感器等待，预计 <1 ms。实现中仍保留期限守卫：自帧交付起计时，超 1000 ms 则改发 `error/1005`（防御性路径，预期永不触发）。
- 结论：可实施。

### 1.6 风险 R9：DHT22 位时序与 UART RX 共存 — PASS（方案已定）
- 数据：115200 baud 字节间隔约 87 µs；DHT22 一次读取约 4–6 ms、84 个边沿。若以「关中断轮询 GPIO」读取，UART RX 必然 overrun（§11 明示）。
- **方案：EXTI 双边沿中断 + TIM4 自由运行 1 µs 计数器捕获时间戳**。EXTI0 ISR 仅将 `TIM4->CNT` 存入有界边沿缓冲（约 2 µs），解码在主循环完成；USART1 RX ISR 仅向环形缓冲写入 1 字节并更新时间戳（约 1–2 µs）。全系统无超过数 µs 的临界区，UART RX 无阻塞窗口。
- NVIC 优先级：USART1 = 1 > EXTI0 = 2 > DMA TX / I2C = 3–4，SysTick = 0。RX 字节最多被 EXTI ISR 延迟约 2 µs « 87 µs 字节窗口。
- 硬件验证义务（M1/M3，HARDWARE）：UART RX overrun 注入（帧中段丢字节）后后继帧恢复——对应 TEST_PLAN v1.2 Hardware 新增场景。无板卡前标记 BLOCKED。
- 结论：可实施。

### 1.7 其余核对面 — PASS
- 命令白名单（MQTT §8）仅 3 条：`set_sampling_interval`（恰 `{interval_ms}`，2000–3600000 ms）、`get_device_info`/`get_sensor_status`（恰 `{}`）。键集完全一致、缺/多键均 1002，实现为查表校验，无歧义。
- COMMAND 缺失/非法 `command_id` → 丢弃并计 `dropped_frames`、不响应（J6）：帧层交付后校验 ID 正则 `^[a-z0-9_][a-z0-9_-]{0,31}$` 整串匹配，实现无歧义。
- 心跳 10000 ms（范围 1000–60000，V1.0 编译期配置）；上电序列 DEVICE_INFO → SENSOR_STATUS → 采样（§7 固定）；采样周期命令运行时范围 2000–3600000 ms、默认 5000 ms；capabilities 三个键为 uint32 固定值。
- 两层 sequence（帧头 u16 传输层自增 / payload u32 业务层采样计数）独立实现，无推导。
- `error_code` 0/1001/1002/1003/1005/2001/2002/2003 全部来自 DATA_SCHEMA §5 注册表；`unavailable ⇔ 2003`；驱动侧越界 → `2002` 且 `values={}`（不得伪造数值）。
- 遥测 `sensors` 元素数 ≤8（本固件 2 个）；status≠ok 的 sensor `values={}`。

## 2. 已知的实现层解释决定（非协议偏离，报告备查）

| # | 决定 | 依据/说明 |
|---|---|---|
| D-1 | STM32 收到「协议注册但方向错误」的消息类型（如 ESP 误发 TELEMETRY）时计 `dropped_frames`，不按 `unknown_type` 计数 | §3 表格为全局注册表；§6.2 `unknown_type` 语义为「CRC 有效但 message_type 未知」。方向错误类型 CRC 已通过、类型已知，但 payload 无法在 STM32 侧合法处理，归入「payload 校验失败 → dropped_frames」。注：ESP 按契约不会向 STM32 发送此类帧，此路径仅为健壮性 |
| D-2 | 重复键：取首个出现值（§5 明文「接收方行为不作规定」） | — |
| D-3 | V1.0 不做采样周期掉电保存，重启回默认 5000 ms | UART/MQTT 协议无持久化要求；如需持久化为范围外扩展（须 ADR） |
| D-4 | set_sampling_interval 应用后下一采样周期从「应用时刻 + 新周期」起算 | 幂等（白名单命令要求重复执行结果一致） |

## 3. 向量集可用性（R11 窗口期处理）

- 向量集当前 1.0.0（对齐协议 v1.1），向量集 1.2.0 由 Agent 05 CR-05 整改交付中（M0_GATE_REVIEW O1′，R11 已登记此窗口期）。M1 Gate 复核前置为向量集 1.2.0 ACCEPTED，**不阻塞 M1 开工**（M0_GATE_REVIEW §6）。
- 处置：Agent 01 自建主机侧 SIMULATED 测试台——现向量集 1.0.0 中 TV-FRAME 期望经 REVIEW_T05-001 §6 确认「011 修改注释、007/012/013/017 期望不变」等回归兼容，全组可先行跑通；对 v1.2 新冻结语义（TV-FRAME-021~024 回扫场景，REVIEW_T05-001 §6 已给出逐条期望），自建等效本地向量先行验证。**向量集 1.2.0 交付 ACCEPTED 后立即全量复跑并出补充报告。**

## 4. 资源预算（估算，实测见 §7）

| 资源 | 分配 | 估算 |
|---|---|---|
| RAM（20 KB） | RX 环形缓冲 1024 B；TX 帧队列 4 槽 × 540 B；RX payload 线性暂存 512 B；TX payload 构造缓冲 512 B；DHT22 边沿缓冲 96×2 B；HAL 句柄与全局 | ≈5 KB（含栈 1 KB，堆 0：全程无动态分配） |
| Flash（64 KB，MDK-Lite 上限 32 KB） | HAL（UART/I2C/GPIO/DMA/EXTI/TIM/RCC）+ 应用（CRC 表、帧编解码、json_lite、消息构造、命令处理、调度） | ≈20–26 KB @ -O1/Oz，上限验证为首个 Clean Build 必测项（R2） |

## 5. 开工决议

- 核对结论：v1.2 无「不可实施」条款，不提 ADR（ADR-0003 §10 复核触发条件未触发）。
- 依据 O5 义务，本记录存于 `firmware/stm32/reports/`（Agent 01 所有权目录，遵循 AGENT_ROLES v1.0.1 报告归属澄清）。
- 实施基线：UART_PROTOCOL v1.2.0、DATA_SCHEMA v1.2.0、MQTT_PROTOCOL v1.2.0（§8/§11）、INTERFACE_CONTRACTS v1.2.0、任务书 T-01。基线 v1.2 已裁决事项不重议。

## 6. 测试状态登记

| 测试 | 状态 |
|---|---|
| 本核对（文档级，SIMULATED 前置分析） | PASS（结论级；工程验证随后续构建/测试） |
| TV-CRC / TV-FRAME / TV-PAYLOAD 全组 | NOT_RUN（随实现交付后执行） |
| HARDWARE 全部项 | NOT_RUN（无板卡；获得后执行，届时逐项标注 HARDWARE） |
