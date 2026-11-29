# RPT-T02-003 — Agent 02 整改与 1.2.0 全量复跑补充报告（SIMULATED）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T02-003 |
| **Task ID** | T-02（Agent 02） |
| **执行日期** | 2026-11-29 |
| **触发** | REVIEW_M1-001 §3 整改清单（CR-T02-1～4）+ ADR-0004 §11 修正案 A1–A3 + ADR-0005 J8–J10 |
| **测试模式** | **SIMULATED**（宿主 MSVC，被测对象 = 与 ESP 同源的 `src/core/**` 产品代码） |
| **汇总** | 宿主单元 **PASS 237 / FAIL 0**；TV 适配器对**官方向量集 1.2.0 全量复跑：PASS 84 / FAIL 0 / SKIP(NA) 4**（TV-FRAME 24/24、TV-PAYLOAD 39/39、TV-CMD 21/25，4 条 SKIP=Qt 命令生命周期域）；ESP 目标构建 **SUCCESS，RAM 74.0%（60,596/81,920 B）**（较整改前 76.5% **下降 2 KB**）、Flash 42.3%、零本项目告警 |
| **验收判定影响** | CR-T02-1 / CR-T02-4 / CR-T02-2 / CR-T02-3 全部关闭（证据见下）；对 T-01 的 UART 互审签认完成（`docs/UART_CROSS_REVIEW_T01.md`，REVIEW_M1-001 §6 的 T-01 剩余义务之一） |

## 1. CR-T02-1（P0，M1 Gate 判据）：适配器升级 + 1.2.0 全量复跑 — **已关闭**

改动（`tests/host/`）：
- `parser_cli`：新增 `feed_spliced`（RX overrun 形态：整帧去 [cut0,cut1) 后喂入）、`feed` 的 `repeat`、`CNTQ`（两相位向量中途读计数器）、`RESET` 回执。
- **新增 `cmd_cli`**：驱动 `CommandRouter` 产品代码（八步校验+§7.4 闸门+§11 串行/幂等/时序），行协议含 `CMD/RESP/INFO/SSTAT/TICK/POP/PAIR/CACHED/FWDS/CACHESIZE/CONSTS`。
- `run_tv_adapter.py` 重写：1.2.0 全量三域执行（TV-FRAME 24 + TV-PAYLOAD 39 + TV-CMD 25）。

复跑结果（命令 `python -B run_tv_adapter.py`，输出 `tv_adapter_out.txt`）：

| 域 | 结果 | 注 |
|---|---|---|
| TV-FRAME（24） | **24/24 PASS** | 021/022/023 逐事件；**024 两相位**：首喂无 frame、length_errors=**37**（与判据参考值精确一致，conventions 冻结为"如实记录不作硬断言"）、二喂 `timeout_drop+frame`、dropped_frames_total=1 |
| TV-PAYLOAD（39） | **39/39 PASS** | 033 现在 **PASS**（1.2.0 已裁决 message 必填，RPT-T02-001 的 EXPECTED_DIFF 收敛）；034–039 全过；030–032 字节层直喂 |
| TV-CMD（25） | **21 PASS + 4 SKIP(NA)** | 决策向量 001–013/021 直接驱动路由器（accepted/1001/1002/1003/1004+response_device_id 全对齐）；014 重发时间线（1200/300/3、重发 sequence 自增、timeout/1006 发布于网关自身 Topic）；019 直传；020 result×code 矩阵（7 合法 + 9 非法）；022 §7.4 全顺序 cases（envelope 失败/坏 command_id 不响应、1004 路由网关自身 Topic）；023 幂等缓存（**同 message_id 重发**、LRU 16 淘汰后重转发、cache_size=16）；024 常量算术 4200 ms；025 串行丢弃 |
| — | 4 SKIP | TV-CMD-015–018（命令生命周期/UI 状态映射）= **Qt 域对象**（INTERFACE_CONTRACTS，Agent 03/04 责任面），ESP 网关无此对象 → NOT_APPLICABLE，与 RPT-T02-001 §3.3 口径一致 |

**口径映射（如实登记，均不修改向量、不弱化断言）**：
1. `error_must_include` 中文短语（034/037/038）→ 产品英文消息经正则映射（每条对应该协议条款的产品消息原文，如 "整数字面量"↔`integer literal`、"上限"↔`exceeds 8 elements`）；直接命中优先。
2. TV-PAYLOAD-038 `layer=mqtt_data` → 等价映射到 UART payload 校验（**同一 sensor-entry 校验代码路径** + device_id 包装 + mcu_uptime_ms 更名；该向量唯一 mqtt_data 用例且为负向量）。
3. TV-CMD worker 模型 `complete` 动作 → 产品路径：查询命令以 DEVICE_INFO/SENSOR_STATUS 信息帧完成（UART §9），set_sampling 以 UART RESPONSE 完成；`message_id` 经一次性注入以断言"缓存重发保持同一 message_id"（生成器本身非被测语义）。
4. 分数毫秒向上取整（>100 ms 边界语义不变）；每向量 RESET（判据逐向量新实例语义）。

开发期由适配器拦截并修复的缺陷（未流出）：
- `scan_top` 空对象漏消费 `}`（会使全部无参命令被 1002 拒绝）——上一轮已修复；
- 本轮新增：**CLI 状态跨向量泄漏**（per-command 转发计数表未随 RESET 清零，023 灌满 16 条目后 025 误分类）——修复（RESET 清零 + 表扩容 32）；适配器 resend 分支多余 FWDS 输出导致流错位——修复。

## 2. CR-T02-4（ADR-0004 §11 修正案 A1/A2）— **已关闭**（A3 为 M3 硬件门，H-12 已挂）

**A1 成对恢复事件保护**（`outbound_queue.*` 单点实现 + `main.cpp` 接线）：
- `Slot` 增 `event_meta`（QC_EVENT 携带 EventTypeId）；`push/push_begin` 接受 event_meta。
- 新 API `replace_event_begin(lost_type) / replace_event_commit(len, recovered_type) / replace_event_abort()`：`*_recovered` 入队时若成对 `*_lost` 在队列中 → **原地同类置换**（保留 FIFO 位置与入队时刻、不计丢失、计数 `tx_recovered_replaces_lost`、meta 更新为 recovered 类型）；不在队列 → 按现行关键类丢新；abort 无损（begin 不改动槽内容）。
- `bus_publish_bridge`：recovered 事件先尝试置换，失败回退常规入队。
- 单元测试（q5/q6）：置换后 count 不变、位置保留、无丢失计数、meta 更新（同对二次置换不再命中）、abort 保留原条目、无排队时返回 NULL。8 条断言全过。

**A2 status 满载丢弃计数语义**：
- 新计数器 `tx_dropped_status`（满载且无既有 status → 真实丢失）；`tx_dropped_status_replaced` 仅计真正的合并替换。单元断言：满队列 status 丢弃 → `tx_dropped_status=1` 且 replaced=0。
- **ADR-0004 §3.4 "1280 B" 勘误**（随本报告提交，ADR 正文不重写）：该表 `tx_dropped_oversize` 触发描述中的 "1280 B" 应为 §3.1 校准后的 **1024 B**（实现按 `GW_TXQ_ENTRY_CAP=1024` 执行）。
- **队列计数诊断行**（ADR §3.4 上报义务补全）：主循环 60 s 诊断新增 `[txq] pub/tel/evt/rsp/stat/statrep/rec_rep/oversize/exhaust/depth` 行。

**A3 水位闸门实测门**：RPT-T02-002 H-12 已挂 A3 判据（正常连接态空闲堆 <12 KB → minor ADR 调阈值，禁止未实测即调参）。SIMULATED 层无行动。

**RAM 复核**：幂等缓存重构后 ESP 静态 RAM **74.0%（60,596 B）**，较整改前下降 2 KB（见 §4）。

## 3. CR-T02-2（低）：来源不明 WARN — **已关闭（修复）**

- 复现：`payload_cli` 对标准合法遥测输出 WARN=1，文本 `metric precision exceeds 1 decimal`。
- 定位（硬件级取证，`aj_probe` 双方逐位对比）：**ArduinoJson 自研数字解析器存在 1 ulp 偏差**——字面量 `"62.3"` 解析为 `0x404F266666666667`，而真最近双精度为 `0x404F266666666666`（`25.6`/`350.5` 恰好无偏差，故仅 1 条）。原精度检查为等值比较（`round1(d) != d`），1 ulp 伪差即误告警；Agent 05 判据基于 Python `json.loads`（strtod 真值）故无告警。
- 修复：接收侧告警通道改**容差判定**（|round1(d)−d| ≤ 1e-9·max(1,|d|)）。语义：真实超精度（如 62.31，偏差 0.01）仍告警（TV-PAYLOAD-012 断言不受影响）；1 ulp 级解析伪差不告警。与判据（真双精度严格相等）的差异仅存在于**非规范性告警通道**，不影响任何 valid 断言。
- 验证：TV-PAYLOAD-001 WARN=0；全量复跑 012 的范围告警断言照常命中。

## 4. CR-T02-3（低）：CLI 错误文本净化 — **已关闭**

- `payload_cli` 输出的 ERR/WARNTEXT 全部经 `sanitize_line`（非可打印 → `?`），行协议对含换行/控制字节的输入保持单行稳定（错误文本可能内嵌输入值，如传感器 ID）。
- 产品侧 `failf` 文本同样用于 WARNING 日志——净化在工具层实现即可覆盖 CR 指向的测试瑕疵；产品日志行由 `logport::line` 单行封装（内容含换行也只会多折行，无注入面），维持现状并在本报告登记。

## 5. 幂等缓存 data 池重构（CR-T02-1 复跑中暴露，随本轮交付）

1.2.0 TV-CMD-023 证明**标准查询响应必须可重发**（含 data，逐字节一致）。原实现 data 上限 256 B 内联于条目——标准 device_info data（≈260 B）即触发"不可重发"降级，与向量语义冲突。重构：
- **元数据 16 条全缓存**（§11 冻结）+ **data 池 4 槽 × 512 B 独立 LRU**：近期完成的查询可重发；data 被逐出/超 512 B 的条目按 §11"否则丢弃并记录"（不再转发 UART，计数 `dedup_unusable`）。
- 内存：缓存从 16×~515 B ≈ 8.2 KB → 16×~180 B + 2048 B ≈ **4.9 KB**——ESP 静态 RAM 76.5% → **74.0%**（改善 A3 关切的堆余量）。
- 断言：023 两 case（同 message_id 重发 + LRU 淘汰后重转发 + cache_size=16）+ 单元回归 237 全过。

## 6. 构建与测试命令（本报告全部证据）

```
pio run                                   # SUCCESS，RAM 74.0% (60,596/81,920)，Flash 42.3%，零本项目告警
python -B tests/host/build_host_tests.py  # 4 二进制 SUCCESS（gw_host_tests/parser_cli/payload_cli/cmd_cli）
tests\host\build\gw_host_tests.exe        # 219→237 断言：PASS 237 / FAIL 0
python -B tests/host/run_tv_adapter.py    # 向量集 1.2.0：PASS 84 / FAIL 0 / SKIP(NA) 4
```

第三方告警口径（ADR-0005 J10②）：本项目源码零告警；PubSubClient 1 条 `-Wsign-compare`（上游库）。

## 7. 结论与剩余条件

- REVIEW_M1-001 §3 对 T-02 的全部整改项（CR-T02-1/2/3/4）已关闭，证据如上。
- T-02 验收剩余条件（REVIEW_M1-001 §6）：**Agent 05 独立测试** + **Agent 01 互审签认**（我方对 T-01 的签认已完成并归档，见 `docs/UART_CROSS_REVIEW_T01.md`——该签认同时是 T-01 验收的剩余条件之一）。
- HARDWARE 项维持 NOT_RUN/BLOCKED 登记（RPT-T02-002；H-12 已挂 A3 实测门）。

— Agent 02，2026-11-29
