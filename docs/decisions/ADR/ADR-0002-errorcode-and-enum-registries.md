# ADR-0002：统一错误码注册表与协议枚举冻结（M0 规范化）

- **Status:** Accepted
- **Date:** 2026-11-27
- **Author:** Agent 00
- **Decision Owner:** Agent 00
- **Approvers:** Agent 00（M0 Gate 审查，见 docs/reports/M0_GATE_REVIEW.md §3）
- **Related:** ADR-0001；UART_PROTOCOL.md v1.1；MQTT_PROTOCOL.md v1.1；DATA_SCHEMA.md v1.1；DATABASE_SCHEMA.md v1.1；INTERFACE_CONTRACTS.md v1.1

## 1. Context
M0 Gate 审查发现 v1.0 协议基线存在 22 处歧义（编号 U1–U7、M1–M6、D1–D4、DB1–DB5，见 M0_GATE_REVIEW.md §3），核心问题：
- 错误码被多处引用但无注册表，各 Agent 无法独立实现且必然产生码值冲突；
- `result` 字段在 UART 示例（"accepted"）与 MQTT 示例（"success"）取值不一致；
- DEVICE_INFO/HEARTBEAT/SENSOR_STATUS（UART）与 event（MQTT）的 payload schema 缺失，Agent 01/02/03 无法并行开发；
- 数据库多个状态列无枚举，Qt 存储层无法实现幂等与状态机；
- CRC 算法参数不完整，Agent 01/02/05 各自实现可能互不兼容。

## 2. Problem Statement
协议基线必须在 M0 结束前达到"所有字段和边界无歧义"（AGENT_00 验收标准），使 Agent 01–06 可以零澄清成本并行实现。

## 3. Proposed Decision
1. **DATA_SCHEMA.md 为唯一注册表权威**：ID 格式正则、sensor_type、指标键/单位/范围/精度、状态枚举、错误码分配范围与初始码表、schema_version 判定顺序全部冻结于此，其他文档只引用。
2. **统一错误码**：0=成功唯一；1xxx 命令/协议、2xxx 传感器、3xxx UART、4xxx 网络、5xxx 存储；初始 17 个码（0, 1001–1006, 2001–2003, 3001–3003, 4001–4002, 5001–5002）；新增必须经 ADR。
3. **统一 result 枚举**：设备侧 `success|rejected|error`；MQTT response 额外允许 ESP 生成的 `timeout(1006)`；`error_code=0 ⇔ result=success`。
4. **补齐缺失 schema**：UART DEVICE_INFO/HEARTBEAT（含可选 stats 五计数器）/SENSOR_STATUS payload；MQTT event envelope、event_type 注册表（10 项）与 60 s 限频规则。
5. **心跳与超时机制**：HEARTBEAT 默认 10000 ms；ESP 心跳超时 30000 ms 触发 event，不改 status 在线语义；UART 命令重发 ≤2 次后 ESP 生成 timeout 响应。
6. **CRC 冻结**：CRC-16/MODBUS（poly 0x8005/0xA001 反射、init 0xFFFF、RefIn/RefOut true、XorOut 0）范围 version→payload，LSB 先发，验签值 "123456789"→0x4B37。
7. **数据库冻结**：全部状态列枚举（devices.status、command_history.status 五态、severity 三级）；仅有效样本入 telemetry_values；设备/传感器 UPSERT 自动注册与首条遥测同事务；WAL+NORMAL+foreign_keys+busy_timeout=5000；user_version 初始 1。
8. **领域模型补齐**：TelemetryData/SensorData 增加 errorCode/errorMessage/mcuUptimeMs；新增 DeviceEvent/CommandRequest/CommandResponse；命令 UI 状态机 pending→success|rejected|error|timeout，超时判定默认 5000 ms。

## 4. Alternatives Considered
| 方案 | 优点 | 缺点/风险 | 不采纳原因 |
|---|---|---|---|
| 错误码用字符串 | 可读 | MCU 解析/比较成本高、易拼错 | F103C8T6 资源受限，数值码更省 |
| result 沿用 accepted/success 双值 | 改动小 | 两端口语义无法对齐，Qt 状态机歧义 | 与"无歧义"验收冲突 |
| 事件全走 status Topic 状态扩展 | 少一个 Topic | status retained 语义被污染，历史事件丢失 | 违背 status=快照的设计 |
| WAL 保持"候选"不定 | 不担责 | Agent 03 无法完成 M1 验收 | M0 必须出决策，实测失败再经 ADR 降级 |

## 5. Interface Impact
完整分析见 [IMPACT_ANALYSIS](../IMPACT_ANALYSIS_M0_NORMALIZATION.md)。要点：本 ADR 在任何下游实现开始前批准（M0 内），无存量代码/数据兼容负担；测试向量集以 v1.1 为唯一依据。

## 6. Compatibility
- 无存量数据；SQLite 空库按 v1.1 初始化（migration 001）。
- 协议文档从 1.0.0 升级至 1.1.0；v1.0 的示例值 `result:"accepted"` 废弃。
- schema_version 字符串保持 `"1.0"` 不变（本次是文档规范化，非线上协议升级）。

## 7. Affected Modules & Owners
| 模块/目录 | Owner | 需要的改动 | 是否阻塞 |
|---|---|---|---|
| docs/protocol/** | Agent 00 | 已完成 v1.1 修订 | 否（已完成） |
| firmware/stm32 | Agent 01 | 按 v1.1 实现全部 payload/result/错误码 | 否 |
| firmware/esp8266 | Agent 02 | 按 v1.1 实现 event/超时/timeout 响应 | 否 |
| qt-app infrastructure | Agent 03 | 按 v1.1 实现枚举/UPSERT/WAL/迁移 | 否 |
| qt-app presentation | Agent 04 | 按 v1.1 实现命令五态与迟到响应规则 | 否 |
| tools/simulators, tests | Agent 05 | 测试向量以 v1.1 为准（TV-CRC-001 验签） | 否 |

## 8. Test Plan
- TV-CRC-001：CRC-16/MODBUS("123456789") == 0x4B37（Agent 01/02/05 三方实现均须通过）。
- TV-FRAME-*：五诊断计数器（crc_errors/length_errors/unknown_type/dropped_frames/buffer_overflow）断言。
- TV-MQTT-*：result/error_code 组合矩阵（1001–1006）、event 限频、心跳超时事件。
- TV-DB-*：UPSERT 自动注册、幂等跳过、仅 ok 入库、迁移 001。
- 由 Agent 05 独立执行并出具 SIMULATED 报告；硬件项由 Agent 01/02 HARDWARE 报告。

## 9. Consequences
- 正面：消除 22 处歧义，M1 四路并行无接口澄清依赖；错误码/枚举从此有唯一仲裁来源。
- 负面/风险：event_type 与错误码注册表成为高价值冻结资产，后续扩展成本为"必须走 ADR"（有意为之）；WAL 决策附带实测义务。

## 10. Revisit Trigger
- 实测证明 WAL 在目标文件系统不可靠（→ ADR 降级 DELETE）。
- 事件/错误码语义无法覆盖新场景（→ 新 ADR 扩展注册表，只增不改义）。

## 11. Decision Record
- 决定：Accepted（2026-11-27，Agent 00 于 M0 Gate 审查批准）
- 理由摘要：唯一可行且成本最低的歧义消除路径，且赶在任何实现开工之前。
- 通知：Agent 01–06（本仓库任务书与 M0_GATE_REVIEW.md 均已引用 v1.1，视为已送达）。
