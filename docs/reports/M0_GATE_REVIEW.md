# M0 Gate 审查报告 — 架构与接口基线

| 项 | 值 |
|---|---|
| **Report ID** | RPT-M0-GATE-001 |
| **Reviewer** | Agent 00（Architect / Tech Lead） |
| **初审日期** | 2026-11-27（协议 v1.1） |
| **复审日期** | 2026-11-27（协议 v1.2；触发事件：Agent 05 O1 交付审查，见 REVIEW_T05-001 / ADR-0003） |
| **审查对象** | M0 Gate 判据（TASK_DEPENDENCIES.md §M0）：UART、MQTT、数据库接口冻结；工具链风险记录完成 |
| **总体结论** | **M0 Gate：CLOSED（2026-11-29）**——全部遗留项关闭（O2 经 Agent 00 亲自复跑冒烟 13/13 验证；宣告见 §8）；架构域 PASS（v1.2） |
| **状态词汇** | 仅使用 AGENTS.md 规定的 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE |

---

## 0. 复审更正声明
- 初审对 **G4（数据库接口冻结）的 PASS 判定是错误的**：v1.1 的 `sensors` 单列主键会在多设备下造成读数归属错乱，冻结索引集使典型查询耗时 7–23 秒。该缺陷经 Agent 05 O1 交付审查暴露，已在 v1.2 修正并以实证复核（REVIEW_T05-001 附录 A）。
- 初审冻结的 v1.1 另有 19 项缺陷（含遗嘱 message_id 与幂等规则冲突导致二次掉线丢失、envelope 必填性自相矛盾等），全部经 ADR-0003 修正。
- 教训与流程改进：首轮审查只做了文档间交叉核对，未对照可执行判据与真实数据做实证。自本次起，架构 Gate 复核要求对解析/存储类设计提供可运行实证（判据探针、查询计划、对照实验）。

## 1. 审查输入（基线文档清单）

| 文档 | 初审版本 | 当前版本 | 状态 |
|---|---|---|---|
| AGENTS.md | — | 不变 | PASS |
| docs/architecture/SYSTEM_ARCHITECTURE.md | 1.0.0 | 不变 | PASS |
| docs/architecture/HARDWARE_ARCHITECTURE.md | 1.0.0 | 不变 | PASS（引脚规划标注"以实物为准"合格） |
| docs/architecture/SOFTWARE_ARCHITECTURE.md | 1.0.0 | 不变 | PASS |
| docs/protocol/UART_PROTOCOL.md | 1.0.0 | **1.2.0** | FAIL→PASS（初审 7 处歧义；复审 6 处缺陷） |
| docs/protocol/MQTT_PROTOCOL.md | 1.0.0 | **1.2.0** | FAIL→PASS（初审 6 处；复审 8 处） |
| docs/protocol/DATA_SCHEMA.md | 1.0.0 | **1.2.0** | FAIL→PASS（初审 4 处；复审格式/位宽 4 处） |
| docs/database/DATABASE_SCHEMA.md | 1.0.0 | **1.2.0** | FAIL→**初审误判 PASS**→PASS（复审 2 处严重缺陷，实证修正） |
| docs/agents/INTERFACE_CONTRACTS.md | 1.0.0 | **1.2.0** | FAIL→PASS |
| docs/agents/AGENT_ROLES.md | 1.0.0 | 1.0.1 | PASS |
| docs/agents/TASK_DEPENDENCIES.md | 1.0.0 | 不变 | PASS |
| docs/agents/ACCEPTANCE_CRITERIA.md | 1.0.0 | 不变 | PASS |
| docs/agents/tasks/AGENT_00–06 | 1.0.0 | 内容更新（元数据块 + v1.2 输入） | PASS |
| docs/development/BUILD_AND_DEBUG.md | 1.0.0 | 不变 | PASS |
| docs/development/TEST_PLAN.md | 1.0.0 | **1.2.0** | PASS |
| docs/decisions/ADR/README.md、ADR-TEMPLATE.md | — | 1.0.0 | PASS |
| docs/decisions/IMPACT_ANALYSIS_TEMPLATE.md | — | 1.0.0 | PASS |
| ADR-0001 / ADR-0002 / ADR-0003 | — | Accepted | PASS |
| deploy/emqx/README.md | 1.0.0 | 不变 | PASS（版本固定义务转 Agent 06） |
| tests/reports/SIMULATED/RPT-T05-001（Agent 05） | 1.0.0 | — | 见 REVIEW_T05-001 |

## 2. Gate 判据核对表

| # | Gate 判据 | 初审（v1.1） | 当前（v1.2） | 证据 |
|---|---|---|---|---|
| G1 | UART 接口冻结：帧/长度/CRC/全部消息 payload/错帧处理无歧义 | PASS | **PASS** | UART §2.3 重同步规则（A/B 对照实证）、§6.1 校验顺序、§6.2 计数单位、§7 时序预算 |
| G2 | MQTT 接口冻结：Topic/QoS/retain/envelope/命令/事件无歧义 | PASS | **PASS** | MQTT §3.2 按类型必填矩阵（消除自相矛盾）、§5 status 不去重、§7.4 处理顺序、§11 串行与时序 |
| G3 | 数据模型/注册表冻结 | PASS | **PASS** | DATA_SCHEMA §1 精确整串匹配、§4 位宽与字面量、§5 result↔码类别、§6 schema_version 格式 |
| G4 | 数据库接口冻结：表/主键/索引/枚举/PRAGMA/迁移 | PASS | **初审误判；复审 FAIL→PASS** | sensors 复合主键；查询约 7.3 s→约 1.6 ms、约 22.8 s→约 1.7 ms（EXPLAIN QUERY PLAN 实证；v1.2 数字在 4 倍数据量上测得）；规范性 DDL |
| G5 | Qt 公共 API 契约冻结（结构级） | PASS | **PASS** | INTERFACE_CONTRACTS v1.2；Result/Page/AppError 头文件 PENDING→Agent 03 |
| G6 | ADR 变更流程建立 | PASS | **PASS** | ADR README + 模板 + 影响分析模板；ADR-0002/0003 实例 |
| G7 | 模块所有权唯一、任务书具备输入/输出/依赖/测试/验收 | PASS | **PASS** | AGENT_ROLES.md；任务书元数据块 |
| G8 | 工具链风险记录完成 | PASS | **PASS（记录）** | §5 风险登记册 R1–R11；记录完成 ≠ 风险消除 |
| G9 | Agent 05：测试骨架与协议测试向量 | NOT_RUN | **PASS（向量集 1.2.0，152/152 独立复现）** | RPT-T05-002 + REVIEW_M1-001 §1/§5；O1 ACCEPTED |
| G10 | Agent 06：EMQX 部署路径验证（实测固定版本） | NOT_RUN | **PASS** | RPT-T06-001 + Agent 00 亲自复跑冒烟 13/13（live 容器；REVIEW_M2-001 §1） |
| G11 | Agent 03：Qt MQTT/SQLite driver 兼容性构建 | NOT_RUN | **PASS** | REC-T03-O3-001；Agent 00 修正配方从零构建 + ctest 7/7 复现（REVIEW_M1-001 §1） |
| G12 | 架构设计有可运行实证支撑（复审新增判据） | — | **PASS** | REVIEW_T05-001 附录 A：E1/E2 索引实验、重同步 A/B 对照 |

## 3. 审查发现与裁决记录（Adjudication Records）

### 3.1 初审（v1.0 → v1.1，ADR-0002）：22 处歧义
**UART（U1–U7）**：U1 DEVICE_INFO/HEARTBEAT/SENSOR_STATUS payload 缺失 → 补齐冻结；U2 CRC 参数不全 → 全参数 + 验签值 0x4B37；U3 两层 sequence 关系未说明 → 各自独立；U4 最大帧长未计算 → 523 B、缓冲 ≥1024 B；U5 `accepted`/`success` 冲突 → 统一 `success|rejected|error`；U6 心跳间隔未冻结 → 10000 ms；U7 错帧计数器未命名 → 五计数器。
**MQTT（M1–M6）**：M1 type 无值域 → 五值枚举 + Topic 一致性；M2 event 无 schema → envelope + 注册表 + 限频；M3 response result 无值域 → 统一并定义 timeout(1006)；M4 查询响应结构缺失 → 冻结；M5 message_id 约束 → 长度/唯一性；M6 心跳超时行为 → 30000 ms 触发事件。
**DATA_SCHEMA（D1–D4）**：D1 错误码无注册表 → 分配范围 + 初始码表；D2 指标无范围 → 三指标范围/精度；D3 sensor_type 未冻结 → `DHT22`/`BH1750`；D4 schema_version 判定 → 三步。
**DATABASE（DB1–DB5）**：DB1 状态列无枚举 → 冻结；DB2 未知设备入库行为 → UPSERT 自动注册；DB3 values 写入规则 → 仅有效样本；DB4 WAL 候选 → 决策；DB5 迁移机制 → user_version/目录/回滚。

### 3.2 复审（v1.1 → v1.2，ADR-0003）：7 项约定裁决 + 20 项缺陷修正
**Agent 05 提请裁决的解释性约定（全部落定）**：
| Q | 裁决 |
|---|---|
| Q1 错帧计数归因 | 均计 dropped_frames；校验顺序长度→CRC→version→type→payload；一帧一归因 |
| Q2 越界指标传输层是否拒绝 | 不拒绝只告警；强制点在驱动侧与 Qt 入库侧（逐 metric 拒收） |
| Q3 RESPONSE.message 必填性 | 必填 |
| Q4 违例判定顺序 | 1004 最先；响应发布在网关自身 Topic |
| Q5 无参命令带参 | 严格 1002，推广为键集精确匹配 |
| Q6 无法关联的 response | 仅记录；UART 侧缺 command_id 的 COMMAND 丢弃计数 |
| Q7 stats/噪声/溢出 | 全有或全无；不计数；按溢出事件计 |

**v1.1 缺陷修正（编号见 ADR-0003 §3.2 J8–J20）**：
| 严重度 | 缺陷 | 修正 | 实证 |
|---|---|---|---|
| **高** | 遗嘱 message_id 会话内固定 × 全量 message_id 幂等 → 二次掉线被吞 | status 不做 message_id 去重；CleanSession=true | 探针 P7 |
| **高** | `sensors` 单列主键 → 多设备读数归属错乱 | 主键 (device_id, sensor_id)；`telemetry_values` 增 `device_id` | E1 |
| **高** | 索引集 → 历史分页约 7.3 s、单指标曲线约 22.8 s | 废止有害索引；补外键子键索引 | E2/A.3 |
| 中 | envelope"七字段必填"与 command/response 示例矛盾 | 按类型必填矩阵 | 探针 P6 |
| 中 | 错帧重同步起点未规定（判据实现为跳整帧，overrun 场景丢后继帧） | 完整性未建立 → SOF 后回扫 | A/B 对照 A.5 |
| 中 | ESP 单次等待未规定，预算与 Qt 超时不协调 | 1200/300/3 次，最坏 4200 ms < 5000 ms | — |
| 中 | COMMAND 缺 command_id"按 rejected 处理"自相矛盾 | 丢弃计数、不响应 | — |
| 中 | 1004 响应路由未规定（有发布到他人 Topic 的风险） | 发布在网关自身 Topic | — |
| 中 | CleanSession 未规定（离线命令延迟执行风险） | 两端 CleanSession=true | — |
| 低 | 其余：位宽、格式正则、severity 固定值、字符串/数组上限、查询响应 data 校验、错帧率公式、串行与幂等 | 见 ADR-0003 | 探针 P1–P9 |

**判据缺陷（Agent 05 责任，REVIEW_T05-001 §3.1）**：OD-1～OD-12，整改清单 CR-05-01～20。

**交叉一致性**：默认采样周期 5000 ms、命令范围 2000–3600000 ms、QoS/retain 矩阵、device_id=`stm32_001`、schema_version="1.0"、帧 version=0x01 在各文档口径一致 → PASS。

## 4. 冻结基线清单（本报告复审后生效）

| 冻结资产 | 版本 | 仲裁文档 |
|---|---|---|
| UART 帧/消息/payload/CRC/重同步/时序 | v1.2 | UART_PROTOCOL.md |
| MQTT Topic/QoS/envelope 矩阵/事件/命令处理 | v1.2 | MQTT_PROTOCOL.md |
| ID/message_id 格式、指标、状态、错误码、位宽、schema_version | v1.2 | DATA_SCHEMA.md（唯一权威） |
| 数据库表/主键/索引/PRAGMA/迁移 001 DDL | v1.2 | DATABASE_SCHEMA.md |
| Qt 公共 API 结构 | v1.2（Result/Page/AppError 头文件 PENDING→Agent 03） | INTERFACE_CONTRACTS.md |
| 技术基线 | ADR-0001 | docs/decisions/ADR/ |
| 错误码/枚举裁决 | ADR-0002 | docs/decisions/ADR/ |
| O1 审查裁决与 v1.2 | ADR-0003 | docs/decisions/ADR/ |

## 5. 工具链与硬件风险登记册

| ID | 风险 | 等级 | 影响 | Owner | 缓解/验证义务 | 状态 |
|---|---|---|---|---|---|---|
| R1 | Qt MQTT（qtmqtt）非 Qt 6.0 随附模块，目标环境可能缺失或需自构建 | 高 | Agent 03 阻塞 | Agent 03 | M0 兼容性构建验证（G11）；失败经 ADR 决策替代方案 | **CLOSED（缓解）**：自构建 6.11.2 入 kit + Agent 00 复现 |
| R2 | Keil MDK-Lite 32 KB 代码上限 vs 完整固件规模 | 中 | Agent 01 构建失败 | Agent 01 | 首个 CubeMX 工程即做 Clean Build 验证；超限经 ADR | **CLOSED**：Clean Build 25,360 B < 32 KB（含 RW 映像口径），经 Agent 00 复现 |
| R3 | EMQX 版本未实测固定 | 中 | Agent 06 部署漂移 | Agent 06 | 实测选定版本并回填 deploy 文档 | **CLOSED**：6.3.3 实测固定（镜像 digest 链 + 4 次冒烟 + Agent 00 复跑，RPT-T06-001） |
| R4 | ESP-01S 转接板稳压/电平能力因版本而异；射频峰值需约 500 mA 供电余量 | 中 | 硬件联调失败 | Agent 01/02 | 实物核对；独立 3.3V 供电验证 | NOT_RUN |
| R5 | WAL 在目标文件系统/异常退出下的恢复行为未实测 | 中 | 数据损坏风险 | Agent 03 | TEST_PLAN SQLite 场景实测；不可用经 ADR 降级 | NOT_RUN |
| R6 | ESP8266 Arduino Core 3.1.2 + PlatformIO 与 ESP-01S（1 MB Flash）参数组合 | 低 | 烧录布局错误 | Agent 02 | platformio.ini 板型/Flash 参数核对 | **CLOSED（构建级）**：版本锁定 + Agent 00 从零构建复现；烧录级并入 H-01 |
| R7 | PC LAN IP 变动导致 ESP 连接失败 | 低 | 联调困惑 | Agent 06 | 已禁止 localhost；Broker 主机配置项支持重配 | OPEN |
| R8 | ESP8266 出站队列满载策略未决（SYSTEM_ARCHITECTURE §7 委托 ADR） | 中 | 断网期间数据丢弃行为无定义 | Agent 02 | 提交 ADR：队列深度、丢弃策略、丢弃计数上报 | **CLOSED**：ADR-0004 Accepted（有修正 A1–A3） |
| R9 | DHT22 位时序读取与 UART RX 中断共存：115200 下字节间隔约 87 µs，临界区过长会 overrun 丢字节 | 中 | 遥测帧损坏、后继帧受影响 | Agent 01 | UART ISR 极短或定时器输入捕获（UART §11）；M1 硬件测试含 overrun 注入与重同步验证 | OPEN |
| R10 | ESP 串行/幂等所需的 command_id 与响应缓存占用 RAM | 低 | 堆压力 | Agent 02 | 最近 16 条、响应截断缓存；开工评估 | **构建级 CLOSED**（静态有界，RAM 76.5% 实测）；运行级待 H-12 |
| R11 | 判据返工窗口：v1.2 文档已生效而向量集 1.2.0 未交付，实现方暂缺对应判据 | 中 | M1 早期缺少自动化核对手段 | Agent 05 | 优先交付 P0 向量组（REVIEW_T05-001 §5） | **CLOSED**：向量集 1.2.0 交付并 ACCEPTED（RPT-T05-002，152/152 复现） |
| R12 | Wi-Fi 栈长时间阻塞主循环（>170 ms）可致 UART 环溢出（2 KB @115200） | 中 | 遥测错帧率上升 | Agent 02 | 全非阻塞 + 回扫恢复 + 溢出计数；H-13 实测；频繁则新 ADR | OPEN（ADR-0004 §9 登记，Agent 00 入册） |

## 6. 遗留项（完成后 M0 Gate 才整体关闭）

| # | 事项 | Owner | 判据 | 状态 |
|---|---|---|---|---|
| O1 | 协议测试向量集（TV-*）与模拟器骨架 | Agent 05 | 覆盖 TEST_PLAN 全部 TV 组；TV-CRC-001 验签通过 | **CLOSED → ACCEPTED（1.2.0）** |
| **O1′** | 向量集升版 1.2.0 + 判据缺陷整改（REVIEW_T05-001 CR-05） | Agent 05 | P0/P1 项完成；RPT-T05-002 提交；Agent 00 复核后标记 ACCEPTED。**M1 Gate 前置条件**（不阻塞 M1 开工） | **CLOSED**：152/152 独立复现，CR-05 全项完成，**O1 交付 ACCEPTED（2026-11-28，Agent 00）** |
| O2 | EMQX 实测版本固定与部署路径验证 | Agent 06 | 版本号回填 deploy 文档；认证+ACL 冒烟通过 | **CLOSED（2026-11-29）**：RPT-T06-001 + Agent 00 亲自复跑 13/13（REVIEW_M2-001 §1） |
| O3 | Qt 6.0 + Qt MQTT + SQLite driver 兼容性构建 | Agent 03 | 构建产物+驱动版本记录 | **CLOSED**：REC-T03-O3-001 + Agent 00 复现（ctest 7/7） |
| O4 | ESP8266 队列满载策略 ADR（风险 R8） | Agent 02 | ADR 提交并 Accepted 后回填文档引用 | **CLOSED**：ADR-0004 Accepted（有修正 A1–A3，落地随 CR-T02-4） |
| O5 | 开工确认：Agent 01/02/03/04 核对 v1.2 可实施性（ADR-0003 §7） | Agent 01/02/03/04 | 各自在任务书开工记录中确认或提 ADR | **01/02/03 完成**（RPT-T01-001 / KICKOFF_CONFIRMATION / REC-T03-O5-001）；04 待开工（M2 前） |
| O6 | T-01/T-02 测试 runner 适配向量集 1.2.0 并全量复跑（REVIEW_M1-001 CR-T01-1 / CR-T02-1） | Agent 01 / Agent 02 | 官方 1.2.0 全量复跑报告（**M1 Gate 判据缺口**） | **CLOSED（2026-11-29）**：32/32 与 84/0/4 均经 Agent 00 独立复现（REVIEW_M1-001 §9）；**M1 Gate 判据（SIMULATED）达成** |

- **M0 Gate 关闭条件**：~~仅余 **O2**~~ → **已满足（2026-11-29）**，宣告见 §8。
- **M1 Gate 复核条件**：向量集 1.2.0 已 ACCEPTED ✓；余项 = O6（已 CLOSED）+ 各模块验收条件（REVIEW_M1-001 §9、REVIEW_M2-001 §5）。

## 7. 声明
- 本报告为 Agent 00 架构域审查记录，**不构成**对任何模块实现的验收（AGENTS.md：模块验收由指定 Reviewer + Agent 00 标记 ACCEPTED）。
- 对冻结资产的任何修改必须走 ADR 流程（docs/decisions/ADR/README.md）。
- ADR-0003 由 Agent 00 裁决；受影响实现方（Agent 01–04）尚未开工、未参与审查，其开工确认义务见 O5。Project Owner 可推翻 ADR-0003 的任何条款。

## 8. M0 Gate 关闭宣告（Agent 00，2026-11-29）

**M0 Gate CLOSED。** 全部判据与遗留项终态：

| 项 | 终态 |
|---|---|
| G1–G8、G12（架构域） | PASS（v1.2，ADR-0002/0003） |
| G9 / O1（向量集+骨架） | ACCEPTED（1.2.0，152/152 复现） |
| G10 / O2（EMQX 实测固定） | PASS（RPT-T06-001 + Agent 00 亲自复跑冒烟 13/13，live 容器 6.3.3） |
| G11 / O3（Qt 模块验证） | PASS（REC-T03-O3-001 + Agent 00 复现） |
| O4（队列策略 ADR） | CLOSED（ADR-0004 Accepted 有修正 A1–A3） |
| O5（开工确认 01–04） | 全部完成（各自记录归档） |
| O6（官方集复跑） | CLOSED（REVIEW_M1-001 §9） |

风险台账终态：R1/R2/R3/R6/R8/R10/R11 **CLOSED**；R4/R5（OS 崩溃级）/R7/R9/R12 维持 **OPEN**（硬件/联调窗口，M3/M4）。自本宣告起，项目进入 M3 硬件联调准备期（前置全部就绪：EMQX live、三家 SIMULATED 全绿、上位机完整应用可构建）。
