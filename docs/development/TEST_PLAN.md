# 测试计划

**版本：** 1.2.0 | **修订日期：** 2026-11-27

## 测试向量 ID 规范（冻结）
所有测试向量（测试用例的最小可执行单元）使用统一 ID：`TV-<域>-<三位序号>`，全库唯一、不复用：

| 域 | 覆盖内容 | 首要依据 |
|---|---|---|
| TV-CRC | CRC 算法一致性 | UART_PROTOCOL v1.2 §2.2（**TV-CRC-001 = 验签值 "123456789"→0x4B37**，Agent 01/02/05 三方实现必测） |
| TV-FRAME | 分片/粘连/噪声前缀/坏 SOF/坏 version/长度 0-最大-超限/坏 CRC/未知类型/缓冲满/字节间超时 100 ms/五诊断计数器归因/**错帧重同步回扫（假 SOF 紧邻、RX overrun 丢字节、洪泛后超时恢复）** | UART_PROTOCOL v1.2 §2/§6 |
| TV-PAYLOAD | 六类 payload 必填键/类型/值域/未知键忽略/NaN 拒绝/**位宽与整数字面量/字符串与数组上限/ID 精确整串匹配/RESPONSE.message 必填** | UART_PROTOCOL v1.2 §4–§5、DATA_SCHEMA v1.2 |
| TV-MQTT | envelope **按类型必填矩阵**/八步校验顺序/type↔Topic/schema_version 格式与三步判定/message_id 格式/**查询响应 data 结构**/event 注册表 11 项与限频边界/**status 不去重**/幂等范围/LWT/**心跳超时看门狗**/连接策略 | MQTT_PROTOCOL v1.2 §3/§5–§7/§9–§10 |
| TV-CMD | 白名单 × result × error_code 矩阵（1001–1006）/**result↔码类别对应**/**ESP 处理顺序与"不响应"分支**/**1004 响应 Topic 路由**/**键集精确匹配**/**command_id 幂等与串行**/**时序预算 4200 < 5000**/越界拒绝不执行/迟到响应 | MQTT_PROTOCOL v1.2 §7–§8/§11、INTERFACE_CONTRACTS v1.2 |
| TV-DB | 空库初始化/迁移 001 重放与回滚/**v1.2 结构（sensors 复合主键、telemetry_values.device_id、索引集）**/message_id 幂等跳过/UPSERT 自动注册/**多设备同名传感器**/**逐 metric 拒收**/**status 不做幂等**/事务原子性/LIMIT/**查询计划无 SCAN**/磁盘满 | DATABASE_SCHEMA v1.2 |

**向量集与协议版本的对应（冻结）**：向量集版本号与其 `doc_basis` 所引协议文档的主.次版本**同号**（修订号自增），由 Agent 00 复核后方可作为实现方（Agent 01/02/03/04）的验收判据。历史对应：协议 v1.1 ↔ 向量集 1.0.0（RPT-T05-001，编号规则确立前）；当前：协议 v1.2 ↔ 向量集 **1.2.0**（整改中，见 REVIEW_T05-001 §6，M1 Gate 前置）。

规则：
- 每条向量必须记录：ID、输入（字节序列或 JSON）、预期输出、依据文档版本；协议文档升级版本时，Agent 05 负责核对受影响向量并升级向量集版本。
- 向量与实现不符时，先判定是文档缺陷（走 ADR/报告 Agent 00）还是实现缺陷（走缺陷流程）；禁止为通过测试私改向量或协议。
- 向量文件由 Agent 05 组织在 `tests/vectors/<域>/`，机器可读格式（JSON/YAML）+ 人类可读说明。

## 测试层级
| 层级 | 内容 | 负责人 |
|---|---|---|
| Unit | 驱动、解析器、CRC、模型、Repository | 模块 Owner |
| Component | UART、MQTT、SQLite 组件组合 | Agent 05 |
| Integration | MCU↔ESP、ESP↔EMQX、EMQX↔Qt | Agent 05/06 |
| System | 完整硬件链路、UI、数据库 | Agent 06 |
| Soak | 24h 稳定性 | Agent 05/06 |

## UART 场景
合法帧、分片、粘连、噪声前缀、错误 SOF、长度 0/最大/超限、CRC 错误、未知类型、接收缓冲区满。

## MQTT 场景
正常连接、认证失败、Broker 重启、QoS 1 重复、非法 JSON/缺字段/类型错误、未知 schema、device_id 不匹配、参数越界、LWT offline/online、Qt 重启重新订阅。

## SQLite 场景
空库初始化、迁移成功/失败回滚、message_id 重复、遥测事务原子性、大范围查询、只读/磁盘满错误模拟。

## Hardware 场景
DHT22 断开、BH1750 I2C NACK、Wi-Fi 断开恢复、EMQX 重启、Qt 关闭重启、长时间运行。
v1.2 新增：UART RX overrun 注入（帧中段丢字节）后后继帧恢复；网关两次掉线后 offline 均正确呈现；历史分页与单指标曲线查询响应时间（目标：局域网 PC 上 <1 s）。

## 判据质量要求（v1.2 新增）
- 测试判据（参考实现）是实现方的裁决依据，自身须经 Agent 00 对照协议复核；判据与协议不一致时以协议为准，先判文档缺陷还是判据缺陷。
- 判据不得放宽协议约束（如行尾锚点放行尾随换行、必填项按可选处理）；向量标题须与其实际断言一致。
- 协议升版后，判据与向量集须同步升版（见"向量集与协议版本的对应"）。

## 报告字段
Test ID、版本、环境、SIMULATED/HARDWARE、前置条件、步骤、预期、实际、状态、日志/附件引用。

## 报告存放归属（v1.1 新增）
- `docs/reports/**`：Agent 00 架构/Gate 审查报告（如 M0_GATE_REVIEW.md）。
- `release/reports/**`：Agent 06 集成/系统/稳定性测试报告。
- 模块 SIMULATED/HARDWARE 报告随各 Agent 交付物存放于其所有权目录。

## 变更记录
| 版本 | 日期 | 变更 | 依据 |
|---|---|---|---|
| 1.2.0 | 2026-11-27 | TV 各域覆盖内容对齐协议 v1.2（重同步回扫、位宽、envelope 必填矩阵、查询响应 data、status 不去重、命令处理顺序与时序预算、v1.2 数据库结构与查询计划）；新增"向量集与协议版本的对应"与"判据质量要求"；Hardware 场景新增 overrun 注入、二次掉线、查询响应时间 | ADR-0003、REVIEW_T05-001 |
| 1.1.0 | 2026-11-27 | 新增 TV-* 测试向量 ID 规范（TV-CRC-001 验签绑定）、报告存放归属 | ADR-0002 |
