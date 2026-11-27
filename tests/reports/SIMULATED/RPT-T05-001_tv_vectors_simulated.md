# RPT-T05-001 — 协议测试向量集与模拟器骨架验证报告（SIMULATED）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T05-001 |
| **Task ID** | T-05（Agent 05 — QA & Test Engineer） |
| **Owner** | Agent 05（tools/simulators/**、tests/**） |
| **Reviewer** | Agent 00（向量覆盖协议 v1.1 + Gate O1 复核）；各模块 Owner（缺陷确认） |
| **Dependencies** | T-00 M0 协议 v1.1 冻结（已 PASS）；上游模块开发期接受注入测试 |
| **报告日期** | 2026-11-27 |
| **测试模式** | **SIMULATED**（PC 参考实现 + SQLite fixture；无任何硬件结论） |
| **状态词汇** | 仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE |
| **Gate 对应** | M0 遗留项 **O1**：向量集 + 模拟器骨架；TV-CRC-001 验签通过（SIMULATED）✅ |

## 1. 结论摘要

| 指标 | 值 |
|---|---|
| 测试向量总数 | **128**（可执行向量 121 + 已声明未执行 7） |
| 可执行向量结果 | **PASS 121 / FAIL 0** |
| TV-CRC-001 验签 | **PASS**（"123456789" → 0x4B37，逐位法+查表法双实现一致，200 随机缓冲交叉验证） |
| TEST_PLAN v1.1 TV 组覆盖 | **6/6 全覆盖**（TV-CRC / TV-FRAME / TV-PAYLOAD / TV-MQTT / TV-CMD / TV-DB） |
| 模拟器骨架 | UART 4 模式可用；MQTT validate 可用，gateway/attack 待 Broker（O2） |
| 核心业务逻辑覆盖率 | **NOT_APPLICABLE（M0）**——无产品代码；统计范围声明见 §6 |

原始执行记录（附件）：`tests/reports/latest/report.json`（机器可读）、
`tests/reports/latest/report.md`（人类可读）、`tests/reports/deferred_tests.json`。

## 2. 环境与命令

| 项 | 值 |
|---|---|
| Python | 3.11.15（Windows 10.0.19045，`python -I` 隔离模式） |
| SQLite | sqlite3 3.x（Python 内置；fixture 经 PRAGMA/max_page_count 模拟磁盘满） |
| pyserial | 3.5（UART 串口模式可用；本次验证使用文件/stdout 路径） |
| paho-mqtt | 未安装（pip 代理不可用）→ MQTT gateway/attack 判 **BLOCKED**（快速失败，非静默） |
| MQTTX CLI | 1.13.2 可用（mqttx-cli 传输备选；实测其 pub 对连接失败返回码 0，工具内已用 socket 预检规避） |

复现命令：

```bash
# 全量向量（121 可执行 + 7 声明 NOT_RUN → report）
python tests/runners/run_vectors.py --out tests/reports/latest

# 单域
python tests/runners/run_vectors.py --domain TV-CRC

# TV-CRC-001 单项验签自测
python -m tools.simulators.protocol.crc        # 或 python -I tools/simulators/protocol/crc.py

# 模拟器冒烟（本次已执行的命令见 §4）
python tools/simulators/uart_simulator.py decode --hex "..."
python tools/simulators/mqtt_simulator.py validate --topic ... --message ...
```

## 3. 交付物清单（本次任务 Outputs）

| 交付物 | 路径 | 状态 |
|---|---|---|
| 测试向量集（机器可读 + 人类可读） | `tests/vectors/TV-{CRC,FRAME,PAYLOAD,MQTT,CMD,DB}/`（tv-*.json + README.md，格式规范见 vectors/README.md） | PASS（可执行性经 runner 验证） |
| 参考实现（测试判据 / test oracle） | `tools/simulators/protocol/{crc,frame,payloads,mqtt,commands}.py` | PASS（含双 CRC 实现互验） |
| UART Simulator | `tools/simulators/uart_simulator.py`（decode/send/attack/respond） | PASS（离线路径实测；串口路径待硬件联调复测） |
| MQTT Simulator | `tools/simulators/mqtt_simulator.py`（validate/gateway/attack；paho 与 mqttx-cli 双传输） | validate PASS；gateway/attack **BLOCKED**（O2 Broker 未部署，preflight 快速失败） |
| 向量执行器（JSON+MD 双报告） | `tests/runners/run_vectors.py` | PASS |
| DB 测试 fixture | `tests/db_fixture/migration_001_reference.sql`（镜像 DATABASE_SCHEMA v1.1 §2–§3，非产品代码） | PASS（fixture 语义经 TV-DB-001~014 验证） |
| Qt 测试骨架 | `tests/qt/README.md`（7 个规划目标 + 激活条件） | NOT_RUN（被测代码未交付） |
| 集成场景脚本 | `tests/scripts/integration_mqtt.py`（5 场景） | NOT_RUN/BLOCKED（O2） |
| 报告模板与实际报告 | 本报告 + `tests/reports/latest/*` | 完成 |

## 4. 向量组覆盖明细（TEST_PLAN v1.1 对照）

### TV-CRC（8 条，全 PASS）
| ID | 断言 | 结果 |
|---|---|---|
| TV-CRC-001 | 验签 "123456789"→0x4B37（Gate O1 关键判据） | PASS |
| 002–004 | 空输入 0xFFFF / 单字节 0x40BF / 0x807E | PASS |
| TV-CRC-005 | 计算范围 version..payload（含 SOF→0x45AF、含 CRC 字段→0x0000 均失配） | PASS |
| TV-CRC-006 | LSB 在前字节序 | PASS |
| TV-CRC-007 | 逐位法≡查表法（512B LCG 确定性序列） | PASS |
| TV-CRC-008 | 512B payload 满载帧 523B 端到端 | PASS |

### TV-FRAME（20 条，全 PASS）——分片 002/020、粘连 003、噪声 004、坏 SOF 005、坏 version 006、长度 0×2（008 帧层/009 全栈）、长度 512 010、超限 513→011、坏 CRC 007、未知类型 012、字节间超时 013/014/015（>100ms 触发；=100ms 不触发）、环缓冲满 016、五计数器组合 017（crc=1/len=1/unknown=1/dropped=2/overflow=0 精确断言）、seq 回绕 018、flags 忽略 019。

### TV-PAYLOAD（33 条，全 PASS）——六类消息 × 必填键/类型/枚举/未知键忽略/NaN 拒绝/BOM/NUL/非 UTF-8/ID 格式/越界告警（职责切分见 §5-Q2）。

### TV-MQTT（26 条，全 PASS）——envelope 双形态（全量 vs command/response 轻量形态 §7.1/7.2）、type↔Topic、device_id↔Topic、schema_version 三步判定（缺失/主版本异→拒 + schema_mismatch 义务；次版本高→接受）、message_id 约束、LWT offline、QoS/retain 矩阵、event 限频（60s 窗口 + recovered 复位）、message_id 幂等（device 作用域）、KeepAlive/重连参数。

### TV-CMD（20 条，全 PASS）——白名单 × result × error_code 矩阵 1001–1006 完备（TV-CMD-020）、边界 2000/3600000 接受、1999/3600001 拒绝不截断、类型/缺失 1002、未知命令 1001、device 不匹配 1004 不转发、重发 3 次策略 + ESP timeout/1006 生成、生命周期 pending→四终态、迟到响应保持终态、UI 映射。

### TV-DB（14 条，全 PASS 对 fixture）——空库初始化 user_version=1 六表四索引、PRAGMA 冻结值、迁移幂等、坏迁移回滚无残留、message_id 幂等跳过、UPSERT 自动注册同事务、仅 ok 入库 + raw_json 留痕、越界不入库、null 时间戳存 NULL、事务原子性（强制失败→整条回滚）、LIMIT 默认 1000、磁盘满模拟（写失败→无半写→解除后可用）、命令五态 + completed_at、事件 severity 闭枚举。

### 已声明未执行（7 条，全部 NOT_RUN）
T-QT-001/002/003（Qt 测试：被测代码未交付）、T-INT-001/002（Broker 场景：O2 未完成）、T-INT-003（Wi-Fi/LWT 硬件场景）、T-SOAK-001（24h Soak，M4）。
明细与激活条件见 `tests/reports/deferred_tests.json`、`tests/qt/README.md`。

## 5. 未解决问题（解释性约定 → 提交 Agent 00 裁决）

v1.1 协议以下细节未完全冻结，本向量集采用下述**显式解释**使其可执行。
裁决后回填向量并升版；在裁决前，上游实现与这些解释不一致的，先按
"接口议题"上报而非直接判缺陷。

| Q# | 问题 | 本判据的约定 | 影响向量 |
|---|---|---|---|
| Q1 | version 错帧与 payload 失败帧计入哪个计数器？（v1.1 仅说"丢弃并计数"） | 均计 `dropped_frames`；一次错帧只归因一个计数器（坏 CRC 不叠加 dropped） | TV-FRAME-006/009/017 |
| Q2 | 指标越界在 UART/ESP 透传层是否拒绝？ | 不拒绝、告警；强制点在驱动侧（标 2002）与 Qt 入库（拒写） | TV-PAYLOAD-012/029 ↔ TV-DB-008 |
| Q3 | UART RESPONSE `message` 必填性未标注 | 按可选处理（若确认为必填，TV-PAYLOAD-033 翻转并升版） | TV-PAYLOAD-033 |
| Q4 | 命令多违例并发时的判定顺序 | 1004（device 不匹配，安全闸门）最先，内容不再判定 | TV-CMD-010 |
| Q5 | 无参命令（get_device_info）携带多余 parameters | 按 1002 严格拒绝（宽松解读为忽略） | TV-CMD-013 |
| Q6 | response 的 command_id 无法关联任何 pending 命令 | 仅记录，不驱动状态迁移；UART 层对应"无法关联按 rejected 处理并计数" | TV-CMD-018 |
| Q7 | HEARTBEAT stats 对象缺一个冻结键 | stats 出现即五键必须齐全（名称冻结枚举）；帧层噪声字节不计数（五计数器无对应项）；溢出计数记在承载缓冲（RX ring） | TV-PAYLOAD-017、TV-FRAME-004/016 |

## 6. 覆盖率声明（ACCEPTANCE_CRITERIA：核心业务逻辑 ≥80%）

- **当前状态：NOT_APPLICABLE（M0）。** 核心业务逻辑（Qt business/infrastructure）尚无一行产品代码，无法统计。
- **统计范围声明（供 M2 验收引用）**：`desktop/qt-app/src/business/**` + `desktop/qt-app/src/infrastructure/**`，剔除 UI 壳代码、生成代码与第三方库；工具选 gcov/lcov 或 OpenCppCoverage（待 Agent 03 G11 完成、Qt 工具链确定后选定并在测试报告中记录）。
- **等价性说明**：M0 阶段的"逻辑验证强度"由 121 条可执行向量承载——协议一致性、解析器行为、命令矩阵、幂等/限频、DB 写入规则均已行为级断言；但这**不能折算**为产品覆盖率，产品覆盖率目标仍在 M2 逐项核验。

## 7. 边界与诚实声明

1. 全部结果 **SIMULATED**：对 Agent 05 参考实现与 fixture 执行，**不构成**对 Agent 01/02/03 任何模块的验收（AGENTS.md：验收由指定 Reviewer + Agent 00 标记）。
2. TV-DB 当前对 **fixture** 执行（Agent 05 维护）；Agent 03 交付后必须以 `--impl product` 复跑同一向量组——届时 fixture 结果作废，产品结果才计入其验收。
3. 向量字面值（CRC/长度）由经验签值锚定的参考实现计算并**在执行器中二次校验**（构造 CRC ≠ 声明值即报"向量文件缺陷"），防向量漂移；编写过程中参考实现与手写字面值的两次不一致均由该机制当场暴露（一次为编码笔误，一次为 length 字段误置——正是此机制的价值）。
4. 本机 paho-mqtt 因代理不可用未安装：gateway/attack 以 socket preflight **快速失败并明确标注 BLOCKED**，不存在"伪通过"。
5. 未经批准未修改任何协议文档与产品代码；所有权严格限定 tools/simulators/** 与 tests/**。

## 8. 风险

| # | 风险 | 等级 | 缓解 |
|---|---|---|---|
| R-T05-1 | paho-mqtt 安装受阻（pip 代理 127.0.0.1:7897 拒绝连接） | 中 | gateway/attack 已支持 mqttx-cli 备选传输；待网络恢复安装 paho（推荐路径）；不阻塞 O1 |
| R-T05-2 | mqttx-cli 返回码不可靠（连接失败返回 0） | 低 | mqtt_simulator 已加 TCP preflight + 输出文件检查；paho 为主路径 |
| R-T05-3 | fixture 与 Agent 03 产品迁移语义漂移 | 中 | TV-DB 向量切换 --impl product 强制复跑；不一致按 TEST_PLAN 判文档/实现缺陷，禁私改向量 |
| R-T05-4 | Q1–Q7 裁决晚于上游实现开工 → 实现按不同解释编码 | 中 | 本报告随 O1 提交，请求 Agent 00 在 M1 放行前裁决；未裁决期间相关向量结果标"依赖 Q#" |
| R-T05-5 | Windows 串口（COMx）真实波特率时序与向量注入时间戳偏差 | 低 | 超时类向量已在 runner 用注入时间戳确定性执行；硬件复测时按实际波特率间隔近似，容差记录在案 |

## 9. 变更记录

| 版本 | 日期 | 变更 |
|---|---|---|
| 1.0.0 | 2026-11-27 | 首版：121 可执行向量全 PASS（SIMULATED）+ 7 条声明 NOT_RUN；O1 关键判据 TV-CRC-001 验签 PASS；Q1–Q7 解释性约定提交 Agent 00 |
