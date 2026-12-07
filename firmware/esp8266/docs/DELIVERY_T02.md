# T-02 交付报告 — ESP8266 Wi-Fi/MQTT 网关固件（M1）

| 交付字段 | 内容 |
|---|---|
| **Task ID** | T-02 |
| **Owner** | Agent 02（唯一；`firmware/esp8266/**` + ADR-0004 提案） |
| **Dependencies** | T-00 M0 Gate（ADR-0003 已裁决）；T-05a UART 向量（**部分满足**：向量集 1.0.0 已跑通，1.2.0 待 O1′）；T-05b MQTT 模拟器（EMQX 相关测试 BLOCKED 于 T-06a/O2）；T-06a EMQX 实例与凭据（**未满足**，O2） |
| **修改文件** | 见 §2（全部位于所有权范围内；另提交 `docs/decisions/ADR/ADR-0004-*.md` 提案——提交 ADR 为 AGENTS.md 接口变更/裁决流程的明文动作，文档索引与协议文档同步留给 Agent 00） |
| **实现说明** | 见 §3 |
| **公共接口** | 见 §4（固件对外接口 = 协议线格式，无代码级公共 API；模块间接口为固件内部） |
| **构建命令及结果** | `pio run` → **SUCCESS**（RAM 76.5% 62,636/81,920 B；Flash 42.2% 321,195/761,840 B；零告警），2026-11-28；宿主：`python -B tests/host/build_host_tests.py` → 3 二进制 SUCCESS |
| **测试命令及结果** | `tests\host\build\gw_host_tests.exe` → **219 PASS / 0 FAIL**；`python -B tests/host/run_tv_adapter.py` → **52 PASS / 0 FAIL / EXPECTED_DIFF 1**（SIMULATED，详见 RPT-T02-001）；HARDWARE 全部 NOT_RUN/BLOCKED（RPT-T02-002） |
| **未解决问题** | 见 §6 |
| **风险** | 见 §7 |
| **验收声明** | 依 AGENTS.md：本报告**不自行宣布验收**；提请 Agent 00（架构/协议符合性）+ Agent 01（UART 互审）+ Agent 05（独立测试）按 Gate 复核 |

## 1. 开工确认（O5）与 O4

- O5：`docs/KICKOFF_CONFIRMATION.md`——v1.2 全部 ESP 相关条款可实施，无不可实施项；含逐条核对表、观察项 O1–O8、R10 内存预算评估。
- O4：`docs/decisions/ADR/ADR-0004-esp8266-outbound-queue-full-policy.md`（**Status: Proposed**，风险 R8 落点）——队列深度 8、条目预算 1024 B、三类策略（status 合并 / response+event 保 2 槽丢新 / telemetry 丢旧换新 6 槽上限）、发布放弃（3 次或 15 s → publish_failed）、堆水位闸门（8/10 KB）。**实现按提案落地且策略隔离在单模块**（`outbound_queue.*`）；若被驳回，修改面为单点。提交后待 Agent 00 审查，未经 Accepted 不作为验收依据（ADR README §2）。

## 2. 修改文件清单

```text
firmware/esp8266/
├── platformio.ini                     平台/框架锁定（R6）、依赖、构建选项
├── .gitignore                         .pio/、gw_secrets.h、测试构建产物
├── README.md                          工程总览（重写）
├── include/gw_config.h                全部有界常量与协议参数（非密钥）
├── include/gw_secrets.sample.h        无密钥配置样例
├── src/main.cpp                       编排层（loop 十项任务、回调桥、连接沿、收件箱）
├── src/core/gw_types.h                协议常量/枚举/ID 格式/注册表（可移植核心）
├── src/core/crc16.{h,cpp}             CRC-16/MODBUS 双实现 + TV-CRC-001 自测
├── src/core/json_strict.{h,cpp}       严格 JSON 扫描器（字面量规则 + span）
├── src/core/frame_parser.{h,cpp}      v1.2 增量解析器（回扫规则 B / 五计数器）
├── src/core/payload_codec.{h,cpp}     六类 payload 校验 + 提取 + data 重建
├── src/core/envelope.{h,cpp}          envelope 构造 + command 八步校验
├── src/core/command_router.{h,cpp}    §7.4 闸门 + §11 串行/幂等/重发时序
├── src/core/event_bus.{h,cpp}         11 项注册表 + 60 s 限频 + 错帧率滚动窗口
├── src/core/heartbeat_monitor.{h,cpp} 心跳看门狗（严格大于 30000 ms）
├── src/core/outbound_queue.{h,cpp}    ADR-0004 策略（单点模块）
├── src/core/gateway_state.{h,cpp}     统计聚合 + 诊断行
├── src/platform/diag_log.{h,cpp}      Serial1(GPIO2) 日志（不污染 UART0）
├── src/platform/msg_ids.{h,cpp}       UUIDv4 message_id
├── src/platform/ntp_clock.{h,cpp}     NTP 时间（未同步 → null）
├── src/platform/wifi_manager.{h,cpp}  STA 状态机（1 s→60 s 退避）
├── src/platform/mqtt_manager.{h,cpp}  PubSubClient 封装（CleanSession/LWT/重订阅/队列倾泻）
├── src/platform/uart_transport.{h,cpp} UART0 + 2048 B 环（溢出事件计数）
├── docs/KICKOFF_CONFIRMATION.md       O5 开工确认记录
├── docs/FLASHING.md                   烧录/接线/日志说明
├── docs/DELIVERY_T02.md               本报告
├── tests/host/{host_tests.cpp, host_tests_part2.inc, parser_cli.cpp,
│               payload_cli.cpp, build_host_tests.py, run_tv_adapter.py}
├── tests/reports/RPT-T02-001_simulated.md
├── tests/reports/RPT-T02-002_hardware.md
docs/decisions/ADR/ADR-0004-esp8266-outbound-queue-full-policy.md   （O4 提案，Proposed）
```

未触碰：docs/protocol/**、docs/agents/**、docs/development/**、docs/decisions/ 下
既有文件、tools/**、tests/**（Agent 05）、firmware/stm32/**、desktop/**、deploy/**。

## 3. 实现说明（按任务书 Scope 11 项）

1. **PlatformIO 工程与 Flash 配置**：`esp01_1m`（1 MB / dout）；锁定 Core 3.1.2；实测构建成功（R6）。构建报告输出 RAM/Flash 占用。
2. **Wi-Fi**：STA 状态机 + 指数退避（1 s→60 s）+ RSSI 采集（[-128,0] 截断）+ connected/disconnected 事件。
3. **UART 增量解析**：2048 B 环（溢出按"丢弃→恢复周期"计事件）→ ≤256 B/次 feed → v1.2 状态机：完整性未建立回扫（SOF 后 + 触发字节重排，有界迭代）、已建立被拒跳整帧、超时（>100 ms 严格）不回扫；校验顺序长度→CRC→version→type→payload、一帧一归因；噪声不计数；五计数器 uint32 回绕。
4. **TELEMETRY→envelope**：扫描器 span + 原样透传（sensors/整数字面量字节保真），uptime_ms→mcu_uptime_ms；队列槽内直拼装（零拷贝，栈 ≤230 B）。
5. **MQTT 3.1.1**：PubSubClient@2.8，CleanSession=true，KeepAlive 30 s，缓冲 1280；LWT=retained offline envelope（message_id 每连接新生成、会话内固定、时间字段 null/gateway_uptime 连接时刻值）；连 接后重订阅 command → 直发 retained online（先于队列倾泻）→ gateway_started（首次）。
6. **发布**：telemetry/status/event/response 全 QoS1，仅 status retain；60 s retained status 刷新（带 RSSI）；发布放弃（3 次或 15 s）→ publish_failed（限频）。
7. **订阅 command + 校验**：八步顺序（§3.3）+ §7.4 六步闸门：command_id→1004（网关自身 Topic、command_id 回显、不转发）→1001→1002（键集精确）→1003（越界不截断）→转发。
8. **命令管线**：串行（校验至 response 发布完成；期间到达者丢弃+WARNING+计数）；command_id 幂等 LRU 16（命中重发**逐字节同一** response：缓存 message_id 与两个时间字段；data 截断降级为不可重发→丢弃+记录；绝不重复转发 UART）；重发时序 1200/300/3（重发 sequence 自增）；耗尽立即 timeout/1006；查询响应按 §9 首帧同类型关联（DEVICE_INFO 平铺 / SENSOR_STATUS 改名重建）。
9. **重连重订阅**：MQTT 断线退避 1 s→60 s；CleanSession 下每次连接重订阅。
10. **统计**：RSSI（status）、五计数器 + 环溢出（串口诊断行 60 s）、命令域/网络/队列计数、丢弃计数（ADR-0004 §3.4，串口上报——status 字段集冻结不可承载）。
11. **队列与缓冲有界**：全部静态/有界（§2 清单常量即预算）；满载策略 ADR-0004；堆水位闸门防 OOM。

**安全与工程质量**（AGENTS.md）：凭据仅 gw_secrets.h（.gitignore）；日志不输出明文密码；缓冲全部有界；MQTT 回调只做轻量校验+入队（不等待 UART）；主循环非阻塞（无 sleep/等待）；超时重试策略全部显式冻结常量。

## 4. 公共接口

- **对外接口 = 协议线格式**（UART 帧/MQTT envelope/Topic/QoS/retain/JSON），全部按 v1.2 冻结基线实现，未引入任何新字段/新事件/新错误码。网关身份：Client ID `gateway_<device_id>`；订阅 `iot/v1/devices/<id>/command`；发布 4 Topic。
- **固件内部模块接口**：核心层（src/core）零 Arduino 依赖，回调注入式组装（见 main.cpp 桥）；队列槽内拼装 API（push_begin/commit/abort）为单线程约定。
- 对 **Agent 01 的 UART 互审要点**（请求确认）：
  1. ESP→STM32 COMMAND：`{"command_id","command","parameters"}`，flags=0x00，重发时帧头 sequence 自增；
  2. STM32→ESP 的 DEVICE_INFO/SENSOR_STATUS 在查询等待窗内**首帧**即作为响应数据（主动上报帧语义等价，无需区分）；
  3. **查询类命令（get_*）STM32 侧以信息帧作为应答，不要求（也不禁止）额外 RESPONSE 帧**——若发送，ESP 记录并忽略，行为仍正确；
  4. UART RESPONSE 若在禁止场合携带 `applied`、或 result↔error_code 类别不符 → ESP 按 payload 校验失败处理（dropped_frames，不发布）——请确认 STM32 侧生成逻辑与之对齐；
  5. 字符串枚举（status/command/result）按**解码后**整串匹配：接收方先做 JSON 字符串解码（`json_decode_string`）再 `strcmp`，因此**接受**等值转义形态（如 `"ok"` 与 `"\u006f\u006b"` 等价）；不要求发送侧必须是裸字面量。**唯一约束是解码结果整串相等**（O-1 措辞更正，2026-12-07）；
  6. ESP Boot ROM 启动噪声（74880 baud）可能造成 STM32 侧个别 crc/length 计数——五计数器噪声不计数规则已覆盖，若实测超出预期再评估。

## 5. 构建与测试记录

见 RPT-T02-001 §2/§3（命令、输出、日期、环境齐备）。要点复述：

| 命令 | 结果 |
|---|---|
| `pio run` | SUCCESS；RAM 76.5%；Flash 42.2%；零告警 |
| `python -B tests/host/build_host_tests.py` | 3 二进制 SUCCESS |
| `gw_host_tests.exe` | 219 PASS / 0 FAIL |
| `python -B run_tv_adapter.py` | 52 PASS / 0 FAIL / EXPECTED_DIFF 1（TV-PAYLOAD-033，v1.2 正确翻转） |
| HARDWARE（RPT-T02-002 H-01～H-13） | NOT_RUN / BLOCKED（前置：实物、EMQX O2、STM32 T-01） |

## 6. 未解决问题（提请裁决/知悉）

| # | 问题 | 影响 | 建议 |
|---|---|---|---|
| U-1 | ADR-0004 尚为 Proposed | 队列策略未获正式裁决；实现按提案，策略单点可换 | Agent 00 审查（O4 关闭条件） |
| U-2 | 向量集 1.2.0 未交付（R11/O1′） | M1 Gate 复核判据缺口 | Agent 05 交付后复跑（义务保留） |
| U-3 | HEARTBEAT 看门狗基线解释（启动起臂） | STM32 晚 30 s+ 启动会出现一对 lost/recovered | 如 Agent 00 另有裁决则单点调整 |
| U-4 | 传感器状态变化"可发布 event"无注册类型 | V1.0 不发布（注册表冻结） | 如需事件由 Agent 00 立新 ADR |
| U-5 | 互审要点 §4-3～4-5（查询应答形态 / applied 严格性 / 枚举字面量） | 若 Agent 01 实现不同将影响互通 | Agent 01 确认 |
| U-6 | EMQX ACL 未部署（O2） | M3 联调 BLOCKED | Agent 06 |

## 7. 风险（新增/更新）

| 风险 | 状态 |
|---|---|
| R6（平台/板型组合） | 构建级关闭（版本锁定 + 实测）；烧录级待 H-01 |
| R7（PC LAN IP 变动） | 已缓解（配置化；重配方法在 README/FLASHING） |
| R8（队列满载策略） | ADR-0004 提案提交（O4 待关闭） |
| R10（缓存内存） | 构建级关闭（静态有界 + 实测 76.5%）；运行级待 H-12 堆水位曲线 |
| **R12（新）**：Wi-Fi 栈长时间阻塞主循环可致环缓冲溢出（2 KB @115200 ≈170 ms 容量） | 缓解：全非阻塞 + 回扫恢复 + 溢出计数可观测；H-13 验证；若实测频繁则提新 ADR（环加深或中断侧缓冲） |

## 8. M1 Gate 自查（对照任务书 Gates）

- "独立构建"：✅（ESP 目标 + 宿主三二进制）。
- "解析器通过向量集 1.2.0 的 TV-FRAME/TV-CMD 相关向量"：**部分满足**——TV-FRAME v1.0.0 全组 PASS + v1.2 新增四场景按 REVIEW §6 规格复现（含 37 length_errors 参考值逐一对齐）；1.2.0 交付后复跑（义务保留）。此为 R11 登记在案的判据返工窗口，非实现缺口。
- M3 Gate（ESP↔EMQX）：BLOCKED 于 O2 + 实物，义务清单已备（RPT-T02-002）。

— Agent 02，2026-11-28

---

## 附录 A（2026-11-29）：REVIEW_M1-001 整改关闭记录

Agent 00 联审（docs/reports/REVIEW_M1-001_t01_t02_t03.md）判定：架构与协议审查 PASS（有条件），NOT ACCEPTED。整改状态：

| CR | 内容 | 状态 | 证据 |
|---|---|---|---|
| CR-T02-1（P0） | 适配器升级 1.2.0（feed_spliced/repeat/两相位）+ 新增 TV-CMD 域 + 官方集全量复跑 | **关闭**：PASS 84 / FAIL 0 / SKIP(NA) 4（TV-FRAME 24 + TV-PAYLOAD 39 + TV-CMD 21；4 条 SKIP=Qt 命令生命周期域） | RPT-T02-003 §1 |
| CR-T02-4 | ADR-0004 修正案 A1（recovered 置换 queued lost + tx_recovered_replaces_lost）/A2（tx_dropped_status 语义拆分 + §3.4 1280→1024 勘误）；A3=M3 硬件门（H-12 已挂） | **关闭**（A3 待 M3 实测） | RPT-T02-003 §2 |
| CR-T02-2 | 规范遥测 WARN=1 定位 | **关闭（修复）**：ArduinoJson 解析器 1 ulp 偏差（62.3 → 0x...667 vs 真值 0x...666）触发等值精度检查；改容差判定 | RPT-T02-003 §3 |
| CR-T02-3 | CLI 错误文本净化 | **关闭**：payload_cli 输出统一 sanitize | RPT-T02-003 §4 |
| — | 幂等缓存 data 池重构（标准查询响应可重发；RAM 76.5%→**74.0%**） | 随本轮交付 | RPT-T02-003 §5 |
| DoD | 对 T-01 的 UART 互审签认（REVIEW_M1-001 §6 T-01 剩余义务之一） | **完成**：六要点逐项 PASS | docs/UART_CROSS_REVIEW_T01.md |

当前测试基线：单元 237/0；TV 1.2.0 全量 84/0/4(NA)；ESP 构建 RAM 74.0% / Flash 42.3% / 零本项目告警。ADR-0005 J8（看门狗启动起臂）/J9（不发布传感器状态事件）按裁决维持；J10② 告警口径已在本报告 §6 登记。
