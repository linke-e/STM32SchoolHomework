# 测试向量集（TV-*）— 格式规范与索引

**向量集版本：** 1.2.0 | **维护者：** Agent 05 | **依据：** TEST_PLAN.md v1.2《测试向量 ID 规范》（向量集与协议基线同号，冻结规则）

## 目录

| 目录 | 域 | 覆盖内容 | 依据 |
|---|---|---|---|
| [TV-CRC/](TV-CRC/) | CRC 算法一致性 | 验签 0x4B37、空输入、字节序、计算范围、双实现等价、最大帧 | UART_PROTOCOL v1.1 §2.2 |
| [TV-FRAME/](TV-FRAME/) | UART 帧层 | 分片/粘连/噪声/坏 SOF/坏 version/长度 0·512·513/坏 CRC/未知类型/缓冲满/字节间超时 100 ms/五诊断计数器 | UART_PROTOCOL v1.1 §2/§6 |
| [TV-PAYLOAD/](TV-PAYLOAD/) | 六类 payload | 必填键/类型/值域/枚举/未知键忽略/NaN 拒绝/BOM/NUL/非 UTF-8 | UART_PROTOCOL v1.1 §4–§5、DATA_SCHEMA v1.1 |
| [TV-MQTT/](TV-MQTT/) | MQTT envelope | 字段约束/type↔Topic/schema_version 三步判定/message_id/event 限频/幂等/LWT/QoS-retain 矩阵 | MQTT_PROTOCOL v1.1 §3/§6/§10 |
| [TV-CMD/](TV-CMD/) | 命令 | 白名单 × result × error_code 矩阵（1001–1006）/越界拒绝不执行/重发/迟到响应/生命周期 | MQTT_PROTOCOL v1.1 §7–§8、INTERFACE_CONTRACTS v1.1 |
| [TV-DB/](TV-DB/) | SQLite | 空库初始化/迁移 001/回滚/message_id 幂等/UPSERT/仅 ok 入库/事务原子性/LIMIT/磁盘满/命令五态 | DATABASE_SCHEMA v1.1 |

## 向量文件格式（机器可读 JSON）

```json
{
  "domain": "TV-CRC",
  "vector_set_version": "1.2.0",
  "created": "2026-11-27",
  "owner": "Agent 05",
  "doc_basis": { "UART_PROTOCOL.md": "1.1.0" },
  "vectors": [
    {
      "id": "TV-CRC-001",
      "title": "标准验签值",
      "basis": "UART_PROTOCOL.md v1.1 §2.2",
      "mode": "SIMULATED",
      "tags": ["crc", "check-value"],
      "input": { "..." : "域特定" },
      "expected": { "..." : "域特定" },
      "notes": "人类可读说明",
      "interpretation": "存在解释性约定时填写，并列入报告未解决问题清单"
    }
  ]
}
```

强制字段：`id`、`title`、`basis`（引用文档+章节）、`mode`、`input`、`expected`。
`mode` 取值：`SIMULATED`（PC/模拟器可执行）、`HARDWARE`（需真实板卡）、`BOTH`。
状态词汇（执行后）仅允许：`NOT_RUN` / `PASS` / `FAIL` / `BLOCKED` / `NOT_APPLICABLE`。

## 输入编码约定

- **TV-FRAME**：`input.chunks[] = {bytes_hex, at_ms}`（字面字节，无歧义）；`bytes_hex`
  可由各实现用自己的编码器重建（向量内附带 payload JSON 与期望 CRC 字面值用于交叉核对）。
  CRC 字面值已用经 TV-CRC-001 验签锚定的参考实现计算。
- **TV-PAYLOAD**：`input.payload_json`（字符串，含 NaN 等非法字面量的原样文本）或
  `input.payload_bytes_hex`（字节层向量：NUL/BOM/非 UTF-8）。
- **TV-MQTT / TV-CMD**：`input.message`（envelope 对象）+ `input.topic`；
  限频/幂等/重试类向量为 `input.sequence[]`（带时间戳的步骤序列）。
- **TV-DB**：`input.steps[]`（领域操作序列），由执行器映射到 fixture SQL 上执行。

## 执行

```bash
python -I -B tests/runners/run_vectors.py                    # 全量
python -I -B tests/runners/run_vectors.py --domain TV-CRC    # 单域
```

执行器：`tools/simulators/protocol/`（参考实现 / test oracle）。
TV-DB 当前对 `tests/db_fixture/migration_001_reference.sql`（Agent 05 维护的
**测试 fixture**，镜像 DATABASE_SCHEMA v1.1 §2–§3）执行；Agent 03 交付正式
迁移脚本后应切换 `--impl product` 复跑同组向量。

## 规则（引自 TEST_PLAN.md v1.2，重申约束力）

- 每条向量记录 ID、输入、预期输出、依据文档版本；协议升级时由 Agent 05 核对受影响向量并升版。
- 向量与实现不符：先判定文档缺陷（ADR/报告 Agent 00）或实现缺陷（缺陷流程）；
  **禁止为通过测试私改向量或协议**。
- 带 `interpretation` 的向量均为 **已裁决回填**（ADR-0003 J1–J7，2026-11-27）：
  历史'待确认'字样已清除（REVIEW_T05-001 CR-05-19）；执行器自动检测残留并
  列入报告。v1.2 升版明细见 REVIEW_T05-001 §6（TV-FRAME-021 起、
  TV-PAYLOAD-034 起、TV-MQTT-027 起、TV-CMD-021 起、TV-DB-015 起）。
