# REVIEW_T05-001 — Agent 05 O1 交付审查报告与整改清单

| 项 | 值 |
|---|---|
| **Review ID** | REVIEW_T05-001 |
| **Reviewer** | Agent 00（Architect / Tech Lead） |
| **Reviewee** | Agent 05（QA & Test Engineer） |
| **审查对象** | RPT-T05-001（M0 遗留项 O1：协议测试向量集 + 模拟器骨架，SIMULATED） |
| **审查日期** | 2026-11-27 |
| **裁决依据** | ADR-0003；协议/数据库/接口契约 v1.2.0 |
| **状态词汇** | 仅使用 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE |

---

## 1. 结论

| 项 | 结论 |
|---|---|
| **Gate 判据 O1**（覆盖 TEST_PLAN 全部 TV 组；TV-CRC-001 验签通过） | **PASS**（判据字面满足，针对 v1.1 范围） |
| 独立复跑 | 128 = PASS 121 / FAIL 0 / NOT_RUN 7，与报告一致 |
| 所有权边界 | 干净：`tests/**`、`tools/simulators/**` 之外无任何文件改动 |
| 报告诚实性 | 良好：SIMULATED 标注、fixture 与产品的区分、解释性约定主动上报、BLOCKED 快速失败均属实 |
| **模块交付验收** | **尚未标记 ACCEPTED**：判据存在 12 项缺陷（§3.1），且向量集须对齐 v1.2（§5）。整改完成并经 Agent 00 复核后标记 |
| 对 M1 的影响 | 不阻塞 Agent 01/02/03 开工（以 v1.2 文档为准）；**阻塞 M1 Gate 复核**（届时须以向量集 1.2.0 为判据） |

**总体评价**：交付物工程质量高——帧/MQTT/命令域是真实的"向量字面期望 vs 实际"断言，CRC 双实现互验、向量自检（构造 CRC ≠ 声明值即报缺陷）是有价值的设计。本次返工量主要来自 Agent 00 自身 v1.1 基线的缺陷（§3.2），而非 Agent 05 的过失。

## 2. 复核方法
1. **独立复跑**：`python -I tests/runners/run_vectors.py --out <临时目录>`（输出到仓库外，未触碰 Agent 05 目录）。
2. **精读判据**：`tools/simulators/protocol/{crc,frame,payloads,mqtt,commands}.py`、`tests/runners/run_vectors.py`、全部 121 条向量的标题/依据/解释性约定、DB fixture、两个模拟器 CLI。
3. **探针实证**：对判据做只读探测（附录 B），对疑似的 v1.1 设计缺陷构造实验取证（附录 A）。
4. **原型验证**：对拟冻结的重同步规则做原型并做 A/B 对照，确认可实现、不破坏现有向量期望。

## 3. 发现汇总

### 3.1 判据缺陷（相对 v1.1 即为缺陷，Agent 05 须修复）
| # | 位置 | 缺陷 | 实证（附录 B） | 等级 |
|---|---|---|---|---|
| OD-1 | `payloads.ID_RE`、`mqtt.TOPIC_RE`、message_id 校验 | 行尾锚点 `$` 放行尾随换行：`"stm32_001\n"`、`"c1\n"`、Topic 尾随 `\n` 均通过 | P1 | 高 |
| OD-2 | `payloads._check_sensor_entry`（telemetry 路径） | `status=error` + `error_code=0` 被判合法，违反"error_code=0 当且仅当 ok"；telemetry 路径对未注册码、`unavailable≠2003` 无任何提示，与 SENSOR_STATUS 路径不一致 | P2 | 高 |
| OD-3 | `mqtt.validate_mqtt_message`（response 分支） | 查询响应 `data` 完全未校验（`data={"garbage":true}` 判合法）；TV-MQTT-025 标题声称校验 §7.3 结构，实际仅断言 envelope 合法 | P6 | 高 |
| OD-4 | `mqtt.schema_version_ok` | `'1'`、`'1.x'` 被接受 | P6 | 中 |
| OD-5 | `_check_envelope_common` message_id | 仅校验 ASCII 与长度：空格、`/`、`#`、尾随换行均通过 | P6 | 中 |
| OD-6 | `commands.validate_command_content` | `set_sampling_interval` 携带多余键被接受，与无参命令的严格口径（Q5）不一致 | P8 | 中 |
| OD-7 | status 分支 | `firmware_version` 键缺失被接受（v1.1 允许的是值为 null）；`wifi_rssi_dbm` 无范围 | P9 | 低 |
| OD-8 | event 分支 | severity 与注册表不一致仅告警 | P9 | 低 |
| OD-9 | `run_vectors.py` main | `vector_set_version` 硬编码 `"1.0.0"`，未读取向量文件——升版后报告会静默错报版本 | 代码审阅 | 低 |
| OD-10 | TV-DB-003、TV-PAYLOAD-024 | TV-DB-003 标题"迁移幂等"但仅读取 `user_version`，未重放迁移（近乎空断言）；TV-PAYLOAD-024 notes 引用"TV-MQTT-026"应为 TV-MQTT-023 | 代码审阅 | 低 |
| OD-11 | `frame.build_frame` | `ensure_ascii=False` 输出原始非 ASCII 字节，与 v1.2 发送方 ASCII 约束不符 | P5 | 低 |
| OD-12 | 执行器 / `mqtt_simulator.py` | 临时 DB 不清理；执行器运行会在 `tools/simulators/protocol/` 生成 `__pycache__/`（建议文档化 `python -I -B` 运行，并在 .gitignore 增加 `__pycache__/`——根文件，维护者由 Agent 00 指定）；`tempfile.mktemp` 已弃用；`environment_info` 中 `paho_mqtt` 未定义、靠异常兜底；`loop_stop()` 仅 terminate 未 wait | 代码审阅 | 低 |

### 3.2 v1.1 基线缺陷（Agent 00 责任，已在 v1.2 修正）
审查判据的过程暴露了 v1.1 的 20 项缺陷，全部经 ADR-0003 修正。其中 3 项严重：

| 缺陷 | 后果 | 实证 |
|---|---|---|
| 遗嘱 message_id 会话内固定 × "全部消息按 message_id 幂等" | 第二次掉线被当作重复丢弃，设备永久显示在线 | P7 |
| `sensors` 以 sensor_id 单列作主键（而 sensor_id 仅设备内唯一） | 多设备同名传感器相互覆盖，读数归属错乱 | E1 |
| 冻结索引缺外键子键索引、含有害的 `(sensor_id, metric_key)` | 6 万条消息（约 3.5 天）数据量下历史分页约 7.3 s、单指标 1 小时曲线约 22.8 s | E2 |

其余：envelope 必填性自相矛盾、错帧重同步起点未规定、ESP 单次等待未规定、CleanSession 未规定、整数位宽未规定、COMMAND 缺 command_id 的规定自相矛盾、1004 响应路由未规定等——见 ADR-0003 §1/§3.2。

### 3.3 观察项（不要求整改，供参考）
- TV-DB-005～010 由 Agent 05 自写的 `FixtureRepo` 执行，属"自证"性质；报告已如实标注 fixture 与产品的区别，`--impl product` 复跑义务保留。
- 历史曲线在 5 秒采样下受 LIMIT 1000 约束（约 83 分钟/页）；更长范围需降采样聚合（V1.0 范围外，M2 评审确认）。
- MQTT gateway/attack 路径未执行（BLOCKED，待 O2）；其中 mqttx `sub` 的输出解析为启发式，启用时需实测。

## 4. Q1–Q7 裁决回填

| Q | 议题 | 裁决 | 落点 |
|---|---|---|---|
| Q1 | version 错帧 / payload 失败帧的计数归因 | **采纳**：均计 `dropped_frames`；一次错帧只归因一个计数器。补冻结校验顺序：长度 → CRC → version → type → payload | UART §6.1/§6.2 |
| Q2 | 指标越界在传输层是否拒绝 | **采纳**：不拒绝、只告警；强制点在驱动侧（2002）与 Qt 入库侧。补明确：Qt **逐 metric 拒收**（同 sensor 其余合法 metric 照常）并生成 `sensor_error` 事件 | DATA_SCHEMA §2、DB §4.2 |
| Q3 | UART RESPONSE `message` 必填性 | **改为必填**（1..128 可打印 ASCII）。TV-PAYLOAD-033 翻转为"拒绝"；TV-CMD-020 的合法组合须补 message | UART §4.5 |
| Q4 | 多项违例的判定顺序 | **采纳**：1004 最先。补明确：1004 响应发布在**网关自身** response Topic（`device_id`=网关自身，`command_id` 回显），不得发布到他人 Topic | MQTT §7.4 |
| Q5 | 无参命令携带参数 | **采纳严格口径并推广**：所有命令的 parameters 键集必须与定义完全一致，多、少均为 1002 | MQTT §8 |
| Q6 | response 的 command_id 无法关联 | **采纳**：仅记录、不驱动状态迁移。同时修正 UART §4.5 的自相矛盾：STM32 对缺失/非法 command_id 的 COMMAND 丢弃并计数、不响应 | UART §4.5、IC 命令生命周期 |
| Q7 | stats 缺键 / 噪声字节 / 溢出计数 | **采纳**：`stats` 全有或全无；噪声字节不计数；`buffer_overflow` 按"溢出事件"在接收环形缓冲上计数。补明确各计数器的计数单位 | UART §4.3/§6.2 |

各向量 `interpretation` 字段中的"待 Agent 00 确认"字样请在升版时回填为裁决结果。

## 5. 整改清单（CR-05，Agent 00 → Agent 05）

优先级：**P0** = M1 Gate 复核所必需；**P1** = M1 Gate 前完成；**P2** = 可延至 M2 前。

### 5.1 判据修复（对应 §3.1）
| CR | 优先级 | 内容 | 验收 |
|---|---|---|---|
| CR-05-01 | P0 | OD-1：ID/Topic/message_id 改为精确整串匹配（`\Z` 或 `fullmatch`） | §6 新增向量通过 |
| CR-05-02 | P0 | OD-2：telemetry 路径与 SENSOR_STATUS 路径对齐——`error_code=0 ⇔ status=ok` 为硬错误；`unavailable` 且码≠2003 为硬错误；未注册码告警 | TV-PAYLOAD-034/035 |
| CR-05-03 | P0 | OD-3：新增查询响应 `data` 校验（device_info / sensor_status 两套结构）；TV-MQTT-025 改为真实结构断言 | TV-MQTT-025 修订、TV-MQTT-027 |
| CR-05-04 | P1 | OD-4：schema_version 格式 `^[0-9]+\.[0-9]+$` | TV-MQTT-029 |
| CR-05-05 | P1 | OD-5：message_id `^[A-Za-z0-9_-]{1,64}$` | TV-MQTT-030 |
| CR-05-06 | P1 | OD-6：所有命令键集精确匹配 | TV-CMD-021 |
| CR-05-07 | P1 | OD-7/8：status 键必填、RSSI 范围；severity 必须等于注册表值 | TV-MQTT-033/034 |
| CR-05-08 | P1 | OD-9：执行器从向量文件读取 `vector_set_version` | 报告版本字段 = 1.2.0 |
| CR-05-09 | P2 | OD-10：TV-DB-003 实际重放迁移并断言闸门；修正 TV-PAYLOAD-024 引用 | — |
| CR-05-10 | P2 | OD-11：`build_frame` 改 `ensure_ascii=True` | — |
| CR-05-11 | P2 | OD-12：卫生项（临时文件清理、弃用 API、未定义名兜底、`wait()`） | — |

### 5.2 对齐 v1.2 基线（因 ADR-0003 升版产生的返工，非 Agent 05 过失）

| CR | 优先级 | 内容 | 验收 |
|---|---|---|---|
| CR-05-12 | **P0** | `UartFrameParser` 实现 v1.2 重同步规则：CRC 失败/长度超限 → 从错帧 SOF 之后回扫（必须有界迭代）；version 错误/未知类型/payload 失败 → 跳整帧；超时 → 不回扫。参考实现思路见附录 A.5 | TV-FRAME-021～024；现有 TV-FRAME 期望不变 |
| CR-05-13 | P0 | 整数字段位宽（uint32）与整数字面量规则；字符串/数组上限（sensors ≤8）；RESPONSE `message` 必填；`unavailable ⇔ 2003` | TV-PAYLOAD-033～039 |
| CR-05-14 | P0 | fixture 重建为 DATABASE_SCHEMA v1.2 §8 的规范 DDL（sensors 复合主键、`telemetry_values.device_id`、索引集）；`FixtureRepo` 相应调整 | TV-DB-001/006/007 修订、TV-DB-015/016/019 |
| CR-05-15 | P1 | MQTT 判据：envelope 按类型必填矩阵；幂等范围排除 status；`schema_mismatch` 语义；事件注册表 11 项与 `uart_error_rate_recovered`；限频边界 | TV-MQTT-028/031/032/035/036 |
| CR-05-16 | P1 | 命令判据：ESP 处理顺序（含"不响应"分支）、1004 响应 Topic、键集精确匹配、command_id 幂等缓存、串行丢弃、时序预算 | TV-CMD-021～025 |
| CR-05-17 | P1 | 新增判据模型：心跳超时看门狗（>30000 ms） | TV-MQTT-037 |
| CR-05-18 | P1 | TV-DB 新增：status 不做幂等、越界 metric 的 `sensor_error` 事件、查询计划无 `SCAN` | TV-DB-016～018 |
| CR-05-19 | P1 | 回填 Q1–Q7 裁决到各向量 `interpretation`；更新 `tests/vectors/README.md`、`tests/reports/deferred_tests.json` 的依据版本 | 无"待确认"残留 |
| CR-05-20 | P1 | 提交 RPT-T05-002（向量集 1.2.0 全量复跑，SIMULATED）；如实报告任何与参考期望不一致之处——**不得为凑期望而修改 faithful 实现** | Agent 00 复核 |

## 6. 向量集 1.2.0 修订与新增明细

### TV-FRAME
| ID | 场景 | 期望（依据 v1.2 §2.3；原型输出见附录 A.5） |
|---|---|---|
| 021（新） | 假 SOF ×1 紧邻真实帧（`AA 55` + HEARTBEAT seq=7） | `events=['crc_error','frame']`；解出真实帧；`crc_errors=1` 其余 0 |
| 022（新） | 假 SOF ×2 紧邻真实帧 | `events=['crc_error','crc_error','frame']`；`crc_errors=2` |
| 023（新） | RX overrun 模拟：TELEMETRY 中段丢 6 字节后紧接 HEARTBEAT | `events=['crc_error','frame']`；后继帧帧头 seq 正确 |
| 024（新） | `AA 55`×40 洪泛 + 真实帧 @t=0；新帧 @t=60000 | 首次 feed **无 frame**（以 length_error 为主，参考值 37，如实记录实现值）；第二次 `['timeout_drop','frame']`；`dropped_frames=1`。注明已知局限 |
| 011（修） | notes 中"重同步策略由实现选择" | 改为引用 v1.2 §2.3（期望不变） |
| 007/012/013/017（核） | — | 期望应不变（附录 A.5 场景 7 与回归清单） |

### TV-PAYLOAD
| ID | 场景 | 期望 |
|---|---|---|
| 033（修） | RESPONSE 缺 `message` | `valid=false` |
| 034（新） | telemetry `status=error` + `error_code=0` | 拒绝 |
| 035（新） | telemetry `unavailable` + `error_code=9999` | 拒绝 |
| 036（新） | `device_id`/`command_id` 尾随换行 | 拒绝 |
| 037（新） | `sequence=2^32`、`uptime_ms=1.0` → 拒绝；`sequence=4294967295` → 接受 | 位宽与字面量 |
| 038（新） | `sensors` 9 个元素 | 拒绝 |
| 039（新） | COMMAND 缺 `command_id` / `command` | 拒绝 |

### TV-MQTT
| ID | 场景 | 期望 |
|---|---|---|
| 025（修） | get_device_info 响应 `data` | 合法结构通过；缺 `capabilities`、`sensors` 非数组等变体拒绝 |
| 027（新） | get_sensor_status 响应 `data` | 合法 + 非法变体 |
| 028（新） | envelope 必填矩阵 | response 缺两个时间字段 → 拒绝；command 缺 `timestamp_utc_ms` 或为 null → 拒绝；command 携带 `gateway_uptime_ms`/`data` → 接受（忽略） |
| 029（新） | schema_version 格式 | `'1'`、`'1.x'`、`'01.0'`、`' 1.0'` → 拒绝且 schema_mismatch；`'1.0'`、`'1.9'` → 接受 |
| 030（新） | message_id 字符集 | 空格、`/`、`#`、尾随换行 → 拒绝 |
| 031（新） | Topic 尾随换行 | 非法 |
| 032（新） | 幂等范围 | 同 message_id 的 status 第二次到达仍处理；telemetry 同 id 第二次去重 |
| 033（新） | status data | `firmware_version` 键缺失 → 拒绝；`wifi_rssi_dbm=500` → 拒绝；null → 接受 |
| 034（新） | severity | 与注册表不一致 → 拒绝；`uart_error_rate_recovered` + info → 接受 |
| 035（新） | 限频边界 | 距上次 59999 ms → 抑制；60000 ms → 允许 |
| 036（新） | 连接策略常量 | CleanSession=true；status 刷新 60 s |
| 037（新） | 心跳超时看门狗 | 恰 30000 ms 不触发；30001 ms 触发 lost；收到心跳复位 |

### TV-CMD
| ID | 场景 | 期望 |
|---|---|---|
| 010/013/018（修） | 去掉"待确认"标注 | 期望不变 |
| 020（修） | 合法组合补 `message`；新增非法组合（success+1001、rejected+1005、timeout+1005、error+1002） | 类别对应 |
| 021（新） | `set_sampling_interval` 多余键 | `rejected/1002` |
| 022（新） | ESP 处理顺序 | envelope 失败 / command_id 非法 → 不响应；device 不匹配 → 1004 且响应 Topic = 网关自身 |
| 023（新） | command_id 幂等缓存 | 重复命令不再转发；缓存命中重发同 message_id；LRU 16 条 |
| 024（新） | 时序预算 | 3×1200 + 2×300 = 4200 < 5000 |
| 025（新） | 串行 | 处理期间到达的新命令 → 丢弃不响应 |

### TV-DB
| ID | 场景 | 期望 |
|---|---|---|
| 001（修） | v1.2 结构 | 6 表；索引名 4 个（含 `idx_telemetry_values_message`，不含 `idx_telemetry_values_sensor_metric`）；sensors 为复合主键 |
| 003（修） | 实际重放迁移 | 闸门跳过，对象数不变 |
| 006/007（修） | 按 (device_id, sensor_id) 注册 | — |
| 015（新） | 两设备同名 `sensor_001` | sensors 两行；values 各归其主 |
| 016（新） | 查询计划 | 分页与曲线查询的 EXPLAIN QUERY PLAN 不含 `SCAN`；计时写入 detail（不作硬断言） |
| 017（新） | status 不做幂等 | 第二次 offline 仍更新 `devices.status` |
| 018（新） | 越界 metric → `sensor_error` 事件（限频） | — |
| 019（新） | `telemetry_values.device_id` 与复合外键 | 违反被拒 |

## 7. 复核关闭条件
1. CR-05-01～03、12～14（P0）完成，对应向量通过。
2. RPT-T05-002 提交：向量集 1.2.0 全量结果，P1 项完成或如实标注未完成原因。
3. Agent 00 抽检：重同步 4 条、判据缺陷回归、TV-DB 查询计划。通过后标记 T-05 的 O1 交付 **ACCEPTED**。

## 8. Agent 00 自我更正
- M0_GATE_REVIEW 对 G4（数据库接口冻结）在 v1.1 时的 PASS 判定错误：`sensors` 主键与索引集存在上述缺陷，未被本人首轮审查发现。已更正。
- 本人首轮冻结的 v1.1 存在 envelope 必填性自相矛盾、遗嘱×幂等冲突等 20 项缺陷，均经本次审查暴露并在 ADR-0003 修正。
- 在本轮原型验证中，本人曾误读洪泛场景输出、得出"回扫恒不劣于跳整帧"的结论；复核时发现并已在 UART §2.3 与 ADR-0003 如实记载该已知局限。

---

## 附录 A：设计缺陷实证

脚本与完整输出归档于 `docs/reports/evidence/REVIEW_T05-001/`（只读探测仓库内 Agent 05 判据与 fixture；`python -I -B <脚本>` 可从任意目录复跑，`-B` 避免向 Agent 05 目录写入 `__pycache__/`）。计时类数据逐次有 ±5% 左右波动，正文引用均为约值，以归档输出为准。

| 脚本 | 内容 | 输出 |
|---|---|---|
| ev_oracle_probes.py | 对 Agent 05 判据的只读探测（对应附录 B） | oracle_probe_out.txt |
| ev_db_v11_evidence.py | E1 跨设备污染；E2 v1.1 索引集查询计划与计时 | db_probe_out.txt |
| ev_db_v12_candidate.py | v1.2 候选结构验证（复合主键、外键、查询计划） | db_probe2_out.txt |
| ev_db_index_necessity.py | 4 列查询索引必要性对照（三次取最优） | db_probe3_out.txt |
| ev_resync_prototype.py / ev_resync_ab_compare.py | 重同步规则回扫原型与 A/B 对照 | resync_prototype_out.txt / resync_compare_out.txt |
| ev_doc_validation.py | 从 DATABASE_SCHEMA §8 抽取 DDL 原样执行、引用与链接校验 | final_validation_out.txt |

### A.1 E1 — sensors 全局主键导致跨设备污染（v1.1 fixture）
输入：stm32_001 与 stm32_002 各自上报 `sensor_001` 的遥测。
```
sensors rows: [('sensor_001', 'stm32_001')]
value 30.0 (belongs to stm32_002) joined to sensor owner: [('stm32_001', 30.0)]
```
v1.2 结构（复合主键）同一输入（E3）：
```
sensors rows = [('stm32_001', 'sensor_001'), ('stm32_002', 'sensor_001')]
values by device = [('stm32_001', 25.0), ('stm32_002', 30.0)]
composite FK enforced -> FOREIGN KEY constraint failed
```

### A.2 E2 — v1.1 索引集查询计划（60000 条消息 × 3 值，单次计时）
```
[v1.1 indexes (as frozen)] PAGE(1000):  约 7.3 s     SCAN v                       ← 全表扫描
[v1.1 indexes (as frozen)] SERIES(1h):  约 22.8 s    SEARCH v USING INDEX idx_telemetry_values_sensor_metric
[+ telemetry_values(message_id)] PAGE:  约 1.6 ms    SEARCH v USING INDEX idx_tv_message
[+ telemetry_values(message_id)] SERIES: 约 22.9 s   ← 有害索引仍在，规划器仍选它
```
查询语句（分页 / 单指标曲线）：
```sql
-- PAGE
SELECT m.received_at_utc_ms, v.sensor_id, v.metric_key, v.value
FROM telemetry_messages m JOIN telemetry_values v ON v.message_id = m.message_id
WHERE m.device_id = 'stm32_001' AND m.received_at_utc_ms BETWEEN ? AND ?
ORDER BY m.received_at_utc_ms DESC LIMIT 1000;
-- SERIES
SELECT m.received_at_utc_ms, v.value FROM telemetry_messages m
JOIN telemetry_values v ON v.message_id = m.message_id
WHERE m.device_id = 'stm32_001' AND m.received_at_utc_ms BETWEEN ? AND ?
  AND v.sensor_id = 'sensor_001' AND v.metric_key = 'temperature_c';
```
结论：须**移除**有害索引并**补**外键子键索引。

### A.3 E4 — 仅外键子键索引是否足够（2 设备 × 120000 条消息 × 3 值，三次取最优）
```
[仅 message_id 索引]   分页 1000:        约 1.5 ms
[仅 message_id 索引]   曲线 1 小时:      约 1.6 ms      SEARCH v USING INDEX idx_telemetry_values_message
[仅 message_id 索引]   曲线 1 天:        约 45 ms
[仅 message_id 索引]   曲线 7 天(12 万点): 约 345 ms
[仅 message_id 索引]   写入 1000 条×2:    约 19 ms
[另加 4 列索引]        曲线 7 天(带 device 连接): 约 420 ms   SEARCH v USING INDEX ..._query  ← 更慢
[另加 4 列索引]        写入 1000 条×2:    约 24 ms                            ← +24–27%
```
结论：仅 `idx_telemetry_values_message` 即足够；4 列索引被否决。全部计划的 `m`/`v` 均为 `SEARCH`，无 `SCAN`。

### A.4 最终结构校验
从 DATABASE_SCHEMA §8 原样抽取的 DDL 可直接执行：6 表 4 索引；`sensors` 主键列 = [device_id, sensor_id]；`telemetry_values` 外键 = (device_id, sensor_id)→sensors、message_id→telemetry_messages；不含已废止索引。

### A.5 重同步规则 A/B 对照（首块 @t=0，60 s 后喂入新帧）
```
[A] 1 false SOF x1 + real: first=['crc_error']                 | recovered in-stream=False
[B] 1 false SOF x1 + real: first=['crc_error','frame']         | recovered in-stream=True
[A] 2 false SOF x2 + real: first=['crc_error']                 | recovered in-stream=False
[B] 2 false SOF x2 + real: first=['crc_error','crc_error','frame'] | recovered in-stream=True
[A] 3 overrun (A-frame loses 6 bytes) + real: first=['crc_error'] | recovered in-stream=False
[B] 3 overrun (A-frame loses 6 bytes) + real: first=['crc_error','frame'] | recovered in-stream=True
[A] 4 AA55 flood x40 + real: first=['frame'] +8 length_error  | recovered in-stream=True
[B] 4 AA55 flood x40 + real: first=[] +37 length_error        | next=['timeout_drop','frame'], dropped_frames=1
[A] 5 AA55 flood x41 + real: first=['crc_error'] +8 length_error | recovered in-stream=False
[B] 5 AA55 flood x41 + real: first=[] +38 length_error        | next=['timeout_drop','frame']
[A] 7 bad-CRC frame + real: first=['crc_error','frame']        | recovered in-stream=True
[B] 7 bad-CRC frame + real: first=['crc_error','frame']        | recovered in-stream=True
[A] 8 random noise 200B + real: first=['frame']                | recovered in-stream=True
[B] 8 random noise 200B + real: first=['frame']                | recovered in-stream=True
```
规则 B 的参考实现思路（在既有字节状态机之上，失败时把"错帧 SOF 之后的字节 + 触发失败的那个字节"重新排回待处理队列；注意漏掉当前字节会使后继帧少 1 字节而挂起——本人原型首版即犯此错）：
```python
def feed(self, chunk, now_ms):
    events = []
    if in_frame and (now_ms - self.last_byte_ms) > self.interbyte_timeout_ms:
        self.counters.dropped_frames += 1; events.append(EV_TIMEOUT_DROP)
        self._reset(); self._pending.clear()          # 超时：不回扫
    self._pending.extend(chunk)
    while self._pending:
        b = self._pending.pop(0)
        staged_before = bytes(self.buf)
        crc, ln = self.counters.crc_errors, self.counters.length_errors
        events += self._feed_byte(b)
        if self.counters.crc_errors != crc or self.counters.length_errors != ln:
            self._pending = bytearray(staged_before[2:] + bytes([b])) + self._pending   # 完整性未建立：回扫
    self.last_byte_ms = now_ms
    return events
```

## 附录 B：判据探针输出（对 Agent 05 参考实现只读探测）
```
P1  'stm32_001\n' ID_RE.match -> True ; topic with trailing newline -> ('stm32_001','telemetry')
    command_id with trailing newline validate_command -> True
P2  telemetry error/0 -> valid = True
    telemetry unavailable w/ 9999 -> valid = True warnings: []
    telemetry error w/ UNREGISTERED 9999 -> valid = True []        (sensor_status path: warns)
P3  sequence=2^40 uptime=2^40 -> valid = True
P4  noise AA55 + real: events=['crc_error']                         (rule A: real frame lost)
    overrun sim (A loses 6 bytes mid-frame) + B: events=['crc_error'] (B lost)
    bad CRC + real: ['crc_error','frame'] ; bad version + real: ['version_error','frame']
    unknown type + real: ['unknown_type','frame'] ; payload invalid + real: ['payload_bad','frame']
    length>512 + real: ['length_error','frame']
P5  NaN: False ; 1e999: False ; non-ASCII message (RESPONSE) -> True
P6  response w/o timestamp/gateway_uptime/data -> valid: True
    query success response data=garbage -> valid = True
    command w/o timestamp_utc_ms -> True ; with gateway_uptime_ms -> True
    schema_version: '1' -> accept ; '1.x' -> accept ; '01.0' -> reject
    message_id len 65 -> False ; 'a b/c#' -> True ; 'm\n' -> True
P7  online#1 first_time=True ; LWT offline#1 first_time=True ; online#2 first_time=True
    LWT offline#2 (after reconnect) first_time=False              ← 被当作重复
P8  set_sampling_interval extra key: accepted=True
    device mismatch + unknown cmd: rejected/1004
P9  uart_error_rate_high: no recovered event in registry
    wifi_disconnected with severity=info: valid=True (warning only)
    status wifi_rssi_dbm=500: True ; status missing firmware_version key: True
P10 STM32 exec deadline 1000ms x3 + 2x500ms gaps = 4000 ms vs Qt timeout 5000ms (ESP per-attempt wait unspecified in v1.1)
```
