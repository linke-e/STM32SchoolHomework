# RPT-T01-003 — Agent 01 整改报告（REVIEW_M1-001 CR-T01-1 / -2 / -3）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T01-003 |
| **Owner** | Agent 01 |
| **响应审查** | REVIEW_M1-001 §2（T-01 部分）：CR-T01-1（P0）、CR-T01-2（更正）、CR-T01-3（建议） |
| **判据** | **向量集 1.2.0**（Agent 00 已 ACCEPTED，2026-11-28；tests/vectors/TV-FRAME/tv-frame.json，doc_basis 全部指向 v1.2.0） |
| **日期** | 2026-11-28 |
| **结论** | **CR-T01-1 完成：官方 1.2.0 TV-FRAME 全组 24 条 + TV-CRC 全组 8 条 = 32/32 PASS；CR-T01-2 勘误已注记；CR-T01-3 已执行（栈 1536 B，重建 0/0）。命令套件 21/21 无回归。HARDWARE 仍全部 NOT_RUN。验收状态不变：NOT ACCEPTED（余 Agent 05 独立测试 + Agent 02 互审签认）** |

---

## 1. CR-T01-1 — runner 适配向量集 1.2.0（P0，M1 Gate 判据）

### 1.1 适配内容（host_tests/run_vectors.py）
| 项 | 实现 |
|---|---|
| `feed_spliced` 新操作 | 按 `cut=[lo,hi)` 从帧中删除字节段（RX overrun 空洞模型），接入 TV-FRAME-023 |
| `feed` 的 `repeat` 字段 | `hex × repeat`（TV-FRAME-024 洪泛 `AA 55 ×40`） |
| TV-FRAME-024 两段式 | `first_stream` 喂入后以 harness `SNAP` 相位断言 `first_feed`（no_frame / crc_errors=0 / unknown_type=0 / buffer_overflow=0；length_errors 仅记录不作硬断言），随后 `second_stream` @t=60000 断言 `second_feed`（events=[timeout_drop, frame]、帧解出、`dropped_frames_total=1` 为跨相位累计值） |
| 本地补充集退役 | 删除 `v12_frame_supplement.json`（021e–024e），语义由官方 021–024 覆盖 |
| 016 归因映射注释更新 | 引用 ADR-0005 J1（sanctioned runner mapping，D-4 关闭） |
| 官方集版本读取 | 运行时校验 `vector_set_version`（当前 1.2.0）；未来升版时 runner 报告如实反映 |

### 1.2 官方 1.2.0 全量复跑结果
命令：`python -I -B run_vectors.py --exe harness.exe`（harness 由 MSVC 从产品源重建，`/utf-8`）。

| 组 | 条数 | 结果 |
|---|---|---|
| TV-CRC-001…008 | 8 | PASS |
| TV-FRAME-001…020（官方 1.2.0，含 011 修订版） | 20 | PASS |
| TV-FRAME-021（假 SOF ×1 回扫恢复） | 1 | PASS |
| TV-FRAME-022（假 SOF ×2 两次有界尝试） | 1 | PASS |
| TV-FRAME-023（feed_spliced overrun 模拟） | 1 | PASS |
| TV-FRAME-024（两段式已知局限：洪泛吞帧 + 超时恢复） | 1 | PASS |
| **合计** | **32** | **32/32 PASS，0 FAIL**（RPT_host_vectors.md） |

关键交叉验证点：
- **024 首喂 length_errors = 37，与官方参考值 37 精确一致**（REVIEW_M1-001 §1 对 Agent 05 参考实现的独立复现同为 37）。
- 023 的 `cut=[91,97)` 删段后回扫恢复 HEARTBEAT seq=8，与判据期望一致。
- 官方 021 的 CRC 字面值 `0xD7FD` 经本实现校验一致（build_frame 断言未触发）。

### 1.3 范围说明（TV-PAYLOAD 未接入的职责依据）
TV-PAYLOAD 1.2.0（39 条）断言的是**接收方全 schema 深校验**（UART §5 / DATA_SCHEMA 的完整字段矩阵）。按协议职责分层：该义务在 ESP8266（接收 COMMAND 之外的全部五类）与 Qt（八步校验）侧；STM32 作为接收方仅对 COMMAND 做深校验（json_lite + 白名单处理器），其余类型为发送方。STM32 的 COMMAND 深校验已由 `run_cmd_tests.py` 21 条语义矩阵覆盖（含字面量/键集/ID/错误码），故本套件范围维持 TV-CRC + TV-FRAME（任务书 Gate 判据原文即"解析器通过向量集 1.2.0 的 TV-FRAME 全组"）。如 Agent 00 要求 STM32 亦接入 TV-PAYLOAD 的通用校验子集（顶层 object / UTF-8 / 整数字面量 / ID 正则），可另接——json_lite 即为其实现面。

## 2. CR-T01-2 — Flash 口径更正
已在 RPT-T01-002 追加勘误注记：**Flash = 24 220 + 1 020 + 120（RW 映像）= 25 360 B ≈ 24.77 KB < 32 KB**（R2 结论不变，余量 ≈22.6%）。

## 3. CR-T01-3 — 栈余量（建议项，已执行）
| 项 | 值 |
|---|---|
| 变更 | `startup_stm32f103xb.s` Stack_Size `0x400 → 0x600`（1024 → 1536 B）；`.ioc` `ProjectManager.StackSize=0x600` 同步（保证未来重生成一致） |
| 依据 | REVIEW_M1-001 静态 `--callgraph`：最坏叠加 ≈680 B / 1024 B（余量 34%）→ 1536 B 后 **余量 ≈56%** |
| 成本 | RAM 静态 120 + 7 624（ZI 含新栈）= **7 744 B / 20 KB（余量 61%）** |
| 重建 | Clean Build **0 Error / 0 Warning**，Code=24220 RO=1020 RW=120 ZI=7624；日志 `logs/build_target_1536stack_20261128_233154.log` |
| 宿主 `/utf-8` | bh.bat 编译选项加 `/utf-8`（消除 66 条 C4819 代码页提示）；重建后两套件复跑无回归 |

## 4. 无回归确认
| 套件 | 结果 |
|---|---|
| run_vectors.py（TV-CRC 8 + TV-FRAME 官方 1.2.0 24） | **32/32 PASS** |
| run_cmd_tests.py（命令/消息矩阵） | **21/21 PASS** |

## 5. 验收状态（不变）
- **模块 NOT ACCEPTED**：剩余条件 = Agent 05 独立测试 + Agent 02 UART 互审签认（CR-T01-1 本项已关闭，待 Agent 00 复核勾销 O6 中 T-01 侧）。
- HARDWARE 项维持 NOT_RUN 登记（R9 overrun 注入实测挂 M1/M3 硬件窗口）。
