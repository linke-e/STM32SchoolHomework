# RPT-T02-001 — Agent 02 固件宿主测试报告（SIMULATED）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T02-001 |
| **Task ID** | T-02（ESP8266 Firmware Engineer） |
| **执行日期** | 2026-11-28 |
| **测试模式** | **SIMULATED**（宿主 MSVC x64 编译与 ESP 相同的 `src/core/**` 产品源码 + stdin/stdout 驱动；无板卡参与，不代表硬件验收） |
| **状态词汇** | 仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE（AGENTS.md） |
| **汇总** | 单元测试 **PASS 219 / FAIL 0**；TV 向量适配器 **PASS 52 / FAIL 0 / EXPECTED_DIFF(v1.2 裁决翻转) 1**；ESP 目标构建 **SUCCESS**（RAM 76.5%，Flash 42.2%，零告警） |
| **输入基线** | UART/MQTT/DATA_SCHEMA v1.2.0、ADR-0003、向量集 **1.0.0**（v1.1 基线，R11/O1′ 整改中）、REVIEW_T05-001 §6 的 1.2.0 向量预期规格 |

## 1. 测试对象与环境

- 被测源码：`firmware/esp8266/src/core/**`（crc16 / json_strict / frame_parser /
  payload_codec / envelope / command_router / event_bus / heartbeat_monitor /
  outbound_queue / gateway_state）——**与 ESP 构建完全同一份产品代码**，非参考
  实现、非测试替身。平台层（WiFi/MQTT/UART/NTP Arduino 壳层）不经宿主测试，
  见 HARDWARE（RPT-T02-002）。
- 环境：Windows 10 x64；MSVC 14.51（`cl /std:c++17 /EHsc /W3 /utf-8`）；
  Python 3.11.15（适配器，`-B` 运行）；ArduinoJson 6.21.x（libdeps，宿主与
  ESP 同版本）；PlatformIO espressif8266@3.2.0 + framework@3.30102.0（Core 3.1.2）。

## 2. 构建记录（R6 / R10 验证）

| 命令 | 结果 |
|---|---|
| `pio run`（proxy 绕行直连） | **SUCCESS**，RAM 76.5%（62,636 / 81,920 B），Flash 42.2%（321,195 / 761,840 B），`-Wall -Wextra` 零告警 |
| `python -B tests/host/build_host_tests.py` | 3 个宿主二进制构建 SUCCESS（gw_host_tests / parser_cli / payload_cli） |

- 版本锁定：platformio.ini 显式 `espressif8266@3.2.0` + `framework-arduinoespressif8266@3.30102.0`（= Core 3.1.2）→ **R6 关闭（构建级）**。
- 静态 RAM：出站队列 8×1028 ≈ 8.2 KB + 幂等缓存 16×512 ≈ 8.2 KB + 收件箱 3×584 ≈ 1.7 KB + 环缓冲 2 KB + 解析器 1.6 KB + ArduinoJson 文档 4 KB（堆上单例）… 合计与 KICKOFF_CONFIRMATION §4 预算一致 → **R10 关闭（构建级）**；运行级验证归 HARDWARE。

## 3. 测试套件与命令

### 3.1 宿主单元测试（219 断言）

```
python -B tests/host/build_host_tests.py
tests\host\build\gw_host_tests.exe
```

结果：**PASS 219 / FAIL 0**（2026-11-28）。覆盖与代表性结果：

| 组 | 断言数（约） | 内容 | 结果 |
|---|---:|---|---|
| TV-CRC 全组 | 14 | 验签 0x4B37 双实现、空输入、单字节、帧范围（含 0x45AF 错误范围字面值）、字节序、LCG 512 双实现等价、523 B 满帧解码 | PASS |
| v1.2 重同步 | 18 | TV-FRAME-021/022/023 预期逐事件复现；024 洪泛：首喂 **length_errors=37（与判据原型参考值 37 完全一致）**、二喂 `['timeout_drop','frame']`、dropped_frames=1；超时边界 100 ms 不触发 / 101 ms 触发 | PASS |
| json_strict 扫描器 | 22 | 整数字面量规则（`1.0`/`1e3`/`"1"`/`true`/`null`/负数/2^32 拒绝；4294967295 接受）、语法严格性（NaN/前导零/尾随垃圾/坏转义）、BOM/NUL/UTF-8 字节层 | PASS |
| payload 校验（v1.2） | 45 | 六类 schema、error/0 与 unavailable⇔2003 硬校验、RESPONSE.message 必填、applied 结构与出现条件、result↔码类别、stats 全有或全无、sensors≤8、尾随换行 ID、protocol_version 冻结、telemetry data 原样透传重建 | PASS |
| envelope 金样 | 9 | LWT/status（nulls+false）/event（severity=注册值）/timeout response 金样逐字节、转义 | PASS |
| command 八步校验 | 22 | schema_version 三步（`'1'`/`'1.x'`/`'01.0'`/`' 1.0'`/`'2.0'` 拒绝，`'1.9'` 接受）、message_id 字符集、command 时间字段（缺/null 拒绝；携带 gateway_uptime/data 忽略）、type↔Topic、device_id↔Topic（不一致=丢弃）、1004 定位与 command_id 回显、缺 command_id 丢弃 | PASS |
| 命令管线 | 30 | 白名单 1001、键集精确 1002（多/少/无参带参/字符串字面量）、越界 1003（1999/3600001 拒绝不截断）、端点 2000/3600000 转发、UART COMMAND 帧结构+CRC+内容、时序 4200 ms（1200/300/3 次逐点核对、重发 sequence 自增）、timeout/1006、幂等缓存（不转发、重发同一 message_id）、串行丢弃、RESPONSE 直传+applied、查询关联（平铺/mcu_uptime_ms 改名/首帧关联） | PASS |
| 事件/心跳/窗口 | 12 | 限频边界（59999 抑制、60000 允许）、recovered 免限频并复位、心跳恰 30000 不触发/30001 触发/恢复复位、60 s 滚动窗口 ≥10→high、<10→recovered | PASS |
| 队列策略（ADR-0004） | 18 | oversize 拒绝、telemetry 6 槽上限+淘汰最旧、关键类 2 槽保留、满载丢新计数、status 合并、FIFO 顺序、堆应急闸门开/关 | PASS |

开发期发现并已修复的缺陷（均为宿主测试拦截，未流出）：

| # | 缺陷 | 修复 |
|---|---|---|
| D-1 | `json_strict.scan_top` 空对象早退路径漏消费 `}` → `{}` 判"trailing garbage"→ **全部无参命令会被 1002 拒绝** | 补 `++i`（get_device_info/get_sensor_status 即恢复正常） |
| D-2 | `interval_ms` 在扫描器 INT_FIELDS 中 → 参数类型错误在 envelope 层静默丢弃，违反 §7.4 步 5（应 rejected/1002） | 移出 INT_FIELDS；字面量/范围由 CommandRouter 闸门校验（扫描器注释已记录设计原因） |
| D-3 | `republish_cached` 未把前缀拷入队列槽 → 幂等重发发布空 payload | 补 `memcpy(slot, prefix, pn)` |
| D-4 | 扫描器对整数字段接受字符串/对象/数组值、且 uint32 范围不在扫描层 | 集中到 `scan_value`：idf 存在时字符串/容器/布尔/null 一律拒绝 + IB_U32/IB_TS 范围检查 |
| D-5 | MSG_COMMAND 在帧层不校验 → TV-PAYLOAD-019 FAIL | 补 `validate_command_schema`（§6.1 末步对已知类型生效） |
| D-6 | PayloadCodec ArduinoJson 文档逐消息堆分配（碎片风险） | begin() 单例懒初始化复用 |
| D-7 | main/router 在 4 KB loop 栈上使用 ≥1 KB 栈数组（溢出风险） | 改为队列槽内直拼装（push_begin/commit/abort）+ ≤640 B 栈缓冲 |

### 3.2 TV 向量适配器（对接 Agent 05 官方向量集 1.0.0）

```
python -B tests/host/run_tv_adapter.py
```

结果：**PASS 52 / FAIL 0 / EXPECTED_DIFF 1 / SKIP 0**（TV-FRAME 20 + TV-PAYLOAD 33）。

- 适配器只搬运字节（向量字面 CRC 构造 + 逐字节喂入），被测对象是 C++ 产品代码；
  构造 CRC 与向量字面值交叉核对（判据同款自检）。
- TV-FRAME 全部 20 条 PASS（半帧/粘连/噪声/坏 SOF/坏 version/长度 0/512/513/
  坏 CRC/未知类型/环缓冲溢出恢复/五计数器组合流/sequence 回绕/flags 忽略/逐字节
  喂入/字节间超时边界）。**CR-05-12 预期"现有 TV-FRAME 期望不变"得到验证**——
  v1.2 回扫实现与 v1.1 判据期望兼容，且 REVIEW §6 新增 4 场景已在 3.1 覆盖。
- TV-PAYLOAD：32 PASS；**TV-PAYLOAD-033 = EXPECTED_DIFF（有意差异）**：
  v1.1 判据视 RESPONSE.message 可选（判据缺陷 OD-3/CR-05 裁决链），v1.2 改为
  必填（ADR-0003 J3/Q3）→ 本固件判 invalid 是 **v1.2 正确行为**。判据升版
  1.2.0（TV-PAYLOAD-033 修）后此差异应收敛为 PASS。
- 适配器注记：分数毫秒向上取整（`100.01→101`，保持严格大于 100 ms 边界语义）；
  每向量前 RESET 解析器（判据逐向量新实例语义）。

### 3.3 范围外（NOT_RUN / NOT_APPLICABLE）

| 项 | 状态 | 说明 |
|---|---|---|
| TV-CMD / TV-MQTT 向量机跑 | NOT_APPLICABLE | 判据对象为 Agent 05 的 Python 参考模型（含 Qt 侧生命周期、v1.1 的 500 ms 重发间隔）；其 ESP 相关语义已由 3.1 单元测试按 v1.2 覆盖（八步校验、1004 路由、键集、幂等、串行、4200 ms、timeout/1006、LWT/限频/心跳）。向量集 1.2.0 交付后复跑对齐 |
| 平台层（WiFiManager/MqttManager/UartTransport/NTP/msg_ids） | NOT_RUN | 依赖 Arduino 运行时；归 HARDWARE（RPT-T02-002）。PubSubClient/ESP8266WiFi 为成熟上游库，版本锁定 |
| ESP↔EMQX 认证/发布/订阅/LWT 联调（M3 Gate） | BLOCKED | 依赖 T-06a（EMQX 实例与凭据，O2 NOT_RUN：本机 1883 不可达）与真实 ESP-01S |
| Wi-Fi 断线恢复 / Broker 重启恢复 | BLOCKED | 同上 |
| 24h 稳定性 | NOT_RUN | HARDWARE 阶段（M3/M4） |
| RX overrun 硬件注入 | NOT_RUN | HARDWARE（TEST_PLAN Hardware 场景）；overrun 语义已由 023 向量 SIMULATED 覆盖 |

## 4. 与判据/协议的偏差清单（如实上报，均已在开工记录登记）

1. **TV-PAYLOAD-033 有意差异**：v1.2 RESPONSE.message 必填（上述）。
2. **sensor 状态枚举与注册名要求字面量形式**：`"\u006fk"` 等转义形态判非法
   （发送方约束为可打印 ASCII；strict 整串匹配，互审注记供 Agent 01 确认——
   STM32 侧输出恒为字面量，无互通影响）。
3. **DEVICE_INFO.protocol_version 硬校验**：非 `"1.0"` 拒绝（v1.2 §4.2"固定"）；
   capabilities 与冻结值（2000/3600000/5000）不符时仅告警（变更须 ADR）。
4. **UART RESPONSE 出现在禁止场合的 `applied`** → payload 校验失败（dropped_frames，
   不发布），而非剥离转发——严格按 §4.5"不得出现"。
5. **错帧率窗口**：60×1 秒增量桶实现真滚动窗口；每 60 s 评估一次（§6.2 字面）。
6. **HEARTBEAT 看门狗基线**：网关启动时刻起臂（§9 未定义"从未收到心跳"的基线；
   开工记录 §2 已登记，若 Agent 00 另有裁决则调整）。

## 5. 结论

- M1 Gate 相关判据（TV-CRC-001 验签、TV-FRAME 全组、坏 CRC 不发布遥测）在
  SIMULATED 层全部满足；v1.2 新增行为（回扫、整数字面量、必填矩阵、命令处理
  顺序/串行/幂等、4200 ms 预算、限频边界、心跳边界）均有可复现宿主测试。
- 对向量集 1.2.0（O1′ 交付）的复跑义务保留：届时以 1.2.0 为准重跑适配器与
  差异清单（本报告 §4.1 预期收敛）。

— Agent 02，2026-11-28
