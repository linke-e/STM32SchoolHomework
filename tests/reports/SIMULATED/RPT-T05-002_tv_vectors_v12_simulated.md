# RPT-T05-002 — 协议测试向量集 1.2.0 全量复跑报告（CR-05 整改交付，SIMULATED）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T05-002 |
| **Task ID** | T-05（Agent 05 — QA & Test Engineer）；对应 REVIEW_T05-001 整改清单 CR-05-01～20 |
| **Owner** | Agent 05（tools/simulators/**、tests/**） |
| **Reviewer** | Agent 00（按 REVIEW_T05-001 §7 关闭条件复核；通过后标记 O1 交付 ACCEPTED） |
| **报告日期** | 2026-11-28 |
| **整改依据** | REVIEW_T05-001（REVIEW ID）、ADR-0003、协议/数据库/契约 v1.2.0、TEST_PLAN v1.2 |
| **测试模式** | **SIMULATED**（PC 参考实现 + SQLite fixture；无任何硬件结论） |
| **状态词汇** | 仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE |
| **向量集版本** | **1.2.0**（与协议基线同号；执行器从向量文件读取并断言各域一致，CR-05-08） |

## 1. 结论摘要

| 指标 | 值 |
|---|---|
| 可执行向量 | **152**（TV-CRC 8 / TV-FRAME 24 / TV-PAYLOAD 39 / TV-MQTT 37 / TV-CMD 25 / TV-DB 19） |
| 结果 | **PASS 152 / FAIL 0** |
| 已声明未执行 | 7（NOT_RUN，同 RPT-T05-001：Qt×3、集成×2、HARDWARE×1、Soak×1） |
| TV-CRC-001 验签 | PASS（0x4B37，持续锚定） |
| "待确认"残留 | **0**（执行器自动检测 pending_interpretations=[]，CR-05-19） |
| 判据缺陷 OD-1～12 | **全部修复**（修复清单见 §3；修复后以 REVIEW 附录 B 探针 P1–P10 复验全部转绿） |

原始执行记录（附件）：`tests/reports/latest/report.json`、`tests/reports/latest/report.md`；
已归档为 `tests/reports/SIMULATED/RPT-T05-002_attachment_report.{json,md}`。

## 2. CR-05 整改完成情况（对照 REVIEW_T05-001 §5）

### 5.1 判据修复（OD-1～12）

| CR | 内容 | 状态 | 验证 |
|---|---|---|---|
| CR-05-01 | ID/Topic/message_id 精确整串匹配（fullmatch） | ✅ | TV-PAYLOAD-036、TV-MQTT-030/031 |
| CR-05-02 | telemetry 与 sensor_status 路径对齐（error/0 拒绝、unavailable⇔2003、未注册码告警） | ✅ | TV-PAYLOAD-034/035、探针 P2 |
| CR-05-03 | 查询响应 data 校验（§7.3 双结构 + 无 context 匹配任一结构） | ✅ | TV-MQTT-025/027、探针 P6 |
| CR-05-04 | schema_version 格式 `^[0-9]+\.[0-9]+$` | ✅ | TV-MQTT-029（'01.0' 经主版本字符串比较拒绝） |
| CR-05-05 | message_id `^[A-Za-z0-9_-]{1,64}$` | ✅ | TV-MQTT-030 |
| CR-05-06 | 命令键集精确匹配（多、少均 1002） | ✅ | TV-CMD-021、探针 P8 |
| CR-05-07 | status 键必填 + RSSI −128..0；severity 必须等于注册表值 | ✅ | TV-MQTT-033/034、探针 P9 |
| CR-05-08 | 执行器从向量文件读取 vector_set_version（并断言各域同号） | ✅ | 报告版本字段 = 1.2.0 |
| CR-05-09 | TV-DB-003 真实重放迁移（闸门跳过 + 绕过闸门强制重放必失败的反证）；TV-PAYLOAD-024 引用修正 | ✅ | TV-DB-003 |
| CR-05-10 | build_frame ensure_ascii=True（发送方 ASCII 约束） | ✅ | 探针 OD-11 |
| CR-05-11 | 卫生项：临时 DB 目录整体清理（mkdtemp+rmtree）；mktemp 弃用 API 替换为 mkstemp；environment_info 未定义名兜底（统一的 _module_version）；paho/mqttx loop_stop 增加 wait；执行器与 README 文档化 `python -I -B`（避免向仓库写 `__pycache__`；.gitignore 属根文件，维护者 Agent 00）；stdout 编码重配置（GBK 控制台不影响退出码） | ✅ | 代码审阅 + 运行验证 |

### 5.2 对齐 v1.2 基线

| CR | 内容 | 状态 | 验证 |
|---|---|---|---|
| CR-05-12 | UartFrameParser 实现 §2.3 重同步：完整性未建立 → 从错帧 SOF 之后回扫（`staged_before[2:] + [触发字节]` 重排回队列，有界迭代每轮净移 2 字节 + 迭代上限兜底）；完整性已建立但被拒 → 跳整帧；超时 → 不回扫 | ✅ | **与 Agent 00 原型 A.5 的 8 个场景输出逐项一致**（假 SOF×1/×2、overrun 丢 6 字节、洪泛×40=37 次 length_error/×41=38、坏 CRC+后继帧、噪声+后继帧）；新增 TV-FRAME-021～024 全 PASS；**现有 20 条 TV-FRAME 期望零变化** |
| CR-05-13 | uint32 位宽与整数字面量规则；sensors ≤8；RESPONSE.message 必填（1..128 可打印 ASCII）；unavailable⇔2003；applied 条件必填（含 interval_ms） | ✅ | TV-PAYLOAD-033（翻转）/037/038/039、TV-MQTT-023 等 |
| CR-05-14 | fixture 重建为 DATABASE_SCHEMA v1.2 §8 规范 DDL（原样复制）；FixtureRepo 复合主键注册、telemetry_values.device_id、越界逐 metric 拒收 + sensor_error 事件（60 s 限频）、status 不去重 | ✅ | TV-DB-001/006/007/015/019 |
| CR-05-15 | envelope 按类型必填矩阵（§3.2）；幂等范围排除 status；schema_mismatch 语义；事件注册表 11 项 + uart_error_rate_recovered；限频适用集与边界（59999 抑制/60000 允许） | ✅ | TV-MQTT-028/031/032/033/034/035 |
| CR-05-16 | 命令判据：§7.4 处理顺序（含不响应分支）、1004 响应 Topic=网关自身、键集精确、command_id 幂等缓存（LRU 16）、串行丢弃、时序预算 4200<5000 | ✅ | TV-CMD-021～025 |
| CR-05-17 | 心跳超时看门狗判据模型（>30000 严格大于；恢复事件） | ✅ | TV-MQTT-037 |
| CR-05-18 | TV-DB 新增：status 不做幂等、越界 metric 的 sensor_error 事件、查询计划无 SCAN | ✅ | TV-DB-016/017/018 |
| CR-05-19 | Q1–Q7 裁决回填全部 interpretation；README/deferred 依据版本更新 | ✅ | pending_interpretations=[] |
| CR-05-20 | 提交本报告（向量集 1.2.0 全量复跑） | ✅ | 本报告 |

## 3. 关键复跑数据

- **重同步回扫（CR-05-12）**：TV-FRAME-021（假 SOF×1）→ `['crc_error','frame']` crc=1；022（×2）→ 两次 crc_error 后恢复 crc=2；023（RX overrun 丢 6 字节）→ 后继 HEARTBEAT seq=8 正确解出；024（AA 55×40 洪泛）→ 首喂无 frame、length_errors=**37**（与参考值精确一致）、60 s 后 `['timeout_drop','frame']` dropped=1——已知局限如实断言。
- **查询计划（CR-05-18，TV-DB-016，60000 消息 × 3 值）**：分页与曲线计划均为 `SEARCH m USING idx_telemetry_messages_dev_recv | SEARCH v USING idx_telemetry_values_message`，**无 SCAN**；实测分页 2.3 ms、1 小时曲线 14.2 ms（v1.1 索引集为 7.3 s / 22.8 s；计时仅记录）。
- **复合主键（CR-05-14）**：TV-DB-015 两设备同名 sensor_001 → sensors 两行、读数各归其主（25.0/30.0）；TV-DB-019 归属不一致插入被复合外键拒绝。
- **status 不去重（CR-05-15）**：TV-DB-017 同一 message_id 二次 offline 均生效；TV-MQTT-032 接收端幂等范围排除 status。
- **看门狗（CR-05-17）**：恰 30000 ms 不触发、30001 触发 lost、心跳到达发 recovered。
- **时序预算（CR-05-16）**：3×1200+2×300=4200 < 5000（TV-CMD-024 常量断言）。

## 4. 过程记录（诚实性）

1. 整改过程中发现并修正的自身问题（均在本轮内解决，不影响交付质量）：runner 缺 `Optional` 导入；TV-FRAME 重写时丢失 bad_crc 的 `crc_deliberately_corrupt` 标记（防漂移机制当场拦截）；TV-PAYLOAD-038 的 9 元素 payload（约 620 B）超 UART 512 B 上限——帧层长度校验先于数组上限触发，故该向量改在 MQTT data 层断言（无 512 B 上限，元素规则两路径共用），并在 notes 记录该现象；TV-CMD-023 动作索引与 LRU 断言语义（按 command_id 计转发次数）。
2. 判据与 A.5 原型的一处设计确认：重同步回扫的重排队列必须**包含触发失败的那个字节**（原型勘误提示），实现按此处理并有界。
3. **未发现与 v1.2 协议冲突且需要上报的判据-协议不一致**；未修改任何 faithful 实现来凑期望。

## 5. 未解决问题

无新增。Q1–Q7 已全部裁决（ADR-0003）并回填；OD-1～12 已全部修复。遗留事项均为外部依赖：
- `--impl product`（TV-DB 全组对 Agent 03 产品迁移复跑）——等待 Agent 03 交付；
- MQTT gateway/attack 实测（mqttx sub 输出解析为启发式，启用时需实测）——等待 O2 Broker 部署；
- HARDWARE 项（RX overrun 注入后继帧恢复、二次掉线呈现、查询响应时间）——M3/M4。

## 6. 复核引导（供 Agent 00 按 §7 关闭条件抽检）

1. 重同步 4 条：`run_vectors.py --domain TV-FRAME`（021～024）；
2. 判据缺陷回归：TV-PAYLOAD-033～039、TV-MQTT-025/027～031、TV-CMD-021、TV-DB-003；
3. TV-DB 查询计划：TV-DB-016（detail 含完整 EXPLAIN QUERY PLAN 文本与计时）。

## 7. 变更记录

| 版本 | 日期 | 变更 |
|---|---|---|
| 1.0.0 | 2026-11-28 | 首版：向量集 1.2.0 全量 152 PASS / 0 FAIL（SIMULATED）；CR-05-01～20 全部完成；OD-1～12 修复并经 P1–P10 探针复验；Q1–Q7 回填无残留 |
