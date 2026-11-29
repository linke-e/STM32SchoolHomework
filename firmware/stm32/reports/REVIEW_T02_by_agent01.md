# UART 互审签认 — Agent 01 对 T-02（ESP8266 网关固件）的对接审查

| 项 | 值 |
|---|---|
| **签认人** | Agent 01（STM32 Firmware Engineer，T-01 Owner） |
| **被审方** | Agent 02 / T-02（firmware/esp8266/**） |
| **依据** | DELIVERY_T02 §4 互审要点 §4-1～§4-6（U-5 明确请求确认 §4-3/§4-5）；REVIEW_M1-001 §3/§6（DoD 剩余义务：T-02 ← Agent 01 互审签认）；UART_PROTOCOL v1.2.0、DATA_SCHEMA v1.2.0、MQTT_PROTOCOL v1.2.0 §8/§11、INTERFACE_CONTRACTS v1.2、ADR-0005 |
| **方法** | ① 独立抽读 ESP 产品源码对接面全路径（`command_router.cpp` 全文 669 行、`frame_parser.cpp` 全文、`payload_codec.cpp` RESPONSE/SENSOR_STATUS 校验与 `result_code_pair_ok`/`get_str`、`heartbeat_monitor.cpp` 全文、`json_strict.cpp` 整数扫描、`uart_transport` 溢出计数、`gw_config.h` 时序常量），以 STM32 侧实现为对照基准逐字段核对；② 时点验证：从源码重建宿主测试并复跑（本会话实测）。签认仅覆盖 UART 对接语义，不构成对 T-02 模块的验收（验收由 Agent 00 按全部条件标记） |
| **结论** | **签认：PASS**——六个互审要点全部确认，无阻碍 UART 对接的实现差异；另附 2 条非阻塞观察（§3）。签认日期 2026-11-29 |

## 1. 时点验证（本会话独立复跑）

| 命令 | 结果 | 与声明一致 |
|---|---|---|
| `python -B tests/host/build_host_tests.py` | 3 二进制 SUCCESS | ✓ |
| `gw_host_tests.exe` | **PASS=237 FAIL=0** | ✓（DELIVERY 附录 A 基线） |
| `python -B tests/host/run_tv_adapter.py` | **vector set 1.2.0: PASS=84 FAIL=0 SKIP(NA)=4**（TV-FRAME 24 + TV-PAYLOAD 39 + TV-CMD 21） | ✓ |

判据对齐证据：ESP 适配器与 STM32 runner 现以**同一官方向量集 1.2.0** 为判据；TV-FRAME-024 双方独立实现均得 first-feed `length_errors=37`，与参考值三方互证。

## 2. 逐项核对（DELIVERY_T02 §4-1～§4-6，STM32 侧为对照基准）

| # | 要点 | ESP 侧证据（源码） | STM32 对照 | 结论 |
|---|---|---|---|---|
| 1 | ESP→STM32 COMMAND：恰 `{command_id,command,parameters}`、flags=0x00、重发帧头 sequence 自增 | `build_uart_command_frame`（command_router.cpp:15-47）：version=0x01、type=0x10、flags=0x00、seq LE、CRC=version..payload LSB-first、snprintf 截断保护返回 0；`send_and_arm`/`resend_pending` 均 `tx_seq_++`（§2.1 每帧新值） | STM32 `frame_decoder`：flags 不参与解析（任意值忽略）、`frame_seq` 仅存无比较（不因回退/重复丢帧）；CRC 范围算式逐字节一致（`total-4` ≡ `7+plen`）；命令 payload 走 gate1–5（键集精确） | ✅ |
| 2 | 查询等待窗内首帧同类型即响应数据（主动上报帧语义等价） | `on_uart_frame` MSG_DEVICE_INFO/SENSOR_STATUS：`query_data_ready_` 首帧取用后置位，后续同类型帧不重复取（§9） | STM32 应答即 `app_tx_device_info()` / `app_tx_sensor_status()` 单帧；上电主动上报帧若恰好落在查询窗内被误关联——双方均为幂等快照，无副作用（协议 §9 明文） | ✅ |
| 3 | get_* 以信息帧应答，不要求（不禁止）额外 RESPONSE；若发送则记录并忽略 | `pending_kind_ != PK_SET_SAMPLING` 时收到 RESPONSE → `commands_unmatched_response++` + 日志 + 忽略（command_router.cpp:531-536） | **确认**：STM32 查询路径仅发信息帧、不发 RESPONSE（`command_handler.c` get_* 分支直调 `app_tx_device_info/sensor_status`，21 条套件断言 TXN 恰为该信息帧） | ✅ |
| 4 | RESPONSE 越权 `applied` / result↔码类别不符 → ESP 按 payload 校验失败（dropped_frames）；确认 STM32 生成侧对齐 | `validate_response`（payload_codec.cpp:601-699）：result 三态枚举（timeout/accepted 显式拒绝）、`result_code_pair_ok`（rejected↔1001-1004、error↔1005、success⇔0）、message 必填 1..128 可打印 ASCII、applied 仅 success 且恰 `{interval_ms}` uint32、未注册码仅告警 | STM32 `msg_build_response`/`command_handler`：result 仅 success/rejected/error；码仅 0/1001/1002/1003/1005（全部注册）；message 恒写（C 常量 ≤25 B）；`with_applied` 仅 set success 传 1；command_id 回显已过 `jl_id_format_ok`——**不会触发任何 ESP 拒绝路径** | ✅ |
| 5 | 字符串枚举按字面量整串匹配 | `get_str` → `json_decode_string` 解码后 `strcmp`（见观察项 O-1） | STM32 发送侧 `pwr_str` 仅输出原始 ASCII 字面量（无转义路径），字面量形态必然通过任一匹配语义 | ✅（带 O-1） |
| 6 | ESP Boot ROM 噪声（74880 baud）不得计入错帧 | `frame_parser.cpp` ST_SCAN_SOF：非 0xAA 字节跳过不计数；`0xAA` 后非 `0x55` 清暂存不计数 | STM32 `frame_decoder` ST_SOF1 对称实现（同注释依据 §6.2）；TV-FRAME-004/005 双方通过 | ✅ |

## 3. 非阻塞观察项（不影响签认，供 Agent 02 参考）

| # | 观察 | 定性 |
|---|---|---|
| O-1 | §4-5 表述与实现的偏差：`json_decode_string` 会解码 `\uXXXX`，枚举匹配实为"解码后整串等值"而非"字节级字面量匹配"——即 `"\u0073uccess"` 形态会被接受。实现方向与 UART §5 接收方语义一致（发送方可合法转义、接收方解码后比对），**比自家声明更宽**而非更严，对互通零影响（STM32 只发字面量）。建议 DELIVERY_T02 §4-5 表述改为"解码后整串匹配"，或在 `json_scan` 对枚举字段禁转义（若追求字节级严格） | 文档措辞；非缺陷 |
| O-2 | 回扫实现策略差异：ESP 用"staged[SOF+2:]+触发字节前置插回 pending 重放"（frame_parser.cpp:101-117，与 REVIEW_T05-001 A.5 参考原型同构）；STM32 用"环形缓冲读游标回退 frame_start+2 单调推进"。两者在官方 TV-FRAME 1.2.0 全部事件断言上等价（判据锚定事件语义而非实现策略，双方各自 32/32 与 84/0）。M3 联调若出现极端字节流下的计数差异，先对照此策略差异再判缺陷 | 设计差异；sanctioned |

## 4. 对接面补充核对（超出六要点，互通关键路径）

| 项 | ESP 侧 | 与 STM32 的衔接 | 结论 |
|---|---|---|---|
| 命令时序预算 | `GW_CMD_ATTEMPT_WAIT_MS=1200`、`GW_CMD_RESEND_GAP_MS=300`、`GW_CMD_MAX_ATTEMPTS=3`（gw_config.h，`static_assert` 4200<5000 在 INTERFACE_CONTRACTS 口径） | STM32 执行时限 1000 ms 同步路径（实际 <1 ms）；1000 < 1200 单窗即答 | ✅ |
| 耗尽路径 | `timeout_now`：立即发布 `timeout/1006`（cache_it=true，重发同 id 重发同 timeout 响应，不再转发 UART） | STM32 无感知（不再收帧）；Qt 侧迟到 UART RESPONSE 已由 ESP 丢弃（`!busy_` 分支），与 IC"迟到响应不改变终态"兼容 | ✅ |
| 幂等缓存 | LRU 16（`GW_CMDCACHE_DEPTH=16`）+ data 池 4 槽；DS_DROPPED → 丢弃+记录（绝不再转发） | STM32 对重复 command_id 重执行（白名单幂等）——仅发生于缓存 16 条逐出后的极端场景，ESP 重新转发，语义仍一致 | ✅ |
| 串行闸门 | `busy_` 先于一切（含 1004） | STM32 侧无并发假设 | ✅ |
| 心跳看门狗 | 30000 ms 严格大于；`begin` 基线=启动时刻（ADR-0005 J8 维持） | STM32 心跳周期 10000 ms → 稳态无抖动；STM32 晚启动 ≤30 s 的一对 lost/recovered 为已裁决口径 | ✅ |
| uint32 回绕容忍 | TELEMETRY `sequence`/`uptime_ms` span 透传（字节保真），u32 扫描器范围校验 | STM32 两个计数器独立回绕（帧头 u16 / payload u32）——span 透传不因回绕拒绝 | ✅ |
| 方向防御 | STM32→ESP 的 COMMAND → `uart_unexpected_type` 计数 + WARNING（防御路径，契约上不可达） | 与 STM32 RPT-T01-001 D-1 对称（ESP→STM32 方向错误帧计 dropped_frames） | ✅ |
| 帧环溢出（R12） | ESP 接收环 2048 B 溢出按"事件"计数（丢弃→恢复周期）；发送侧 TXQ 策略 ADR-0004 A1/A2 已实现 | STM32 回扫保证 ESP 环溢出丢字节后后继帧可恢复（TV-FRAME-023 场景）；M3 H-13 实测项 | ✅ |

## 5. 声明

本签认覆盖 STM32↔ESP8266 UART 对接语义（帧格式、命令管线、时序、幂等、查询关联、心跳、计数器与噪声语义），证据为源码抽读 + 本会话时点复跑。**不构成**对 T-02 的模块验收（验收由 Agent 00 在 CR-T02 全部条件满足后标记）；Agent 05 独立测试仍为独立条件。

— Agent 01，2026-11-29
