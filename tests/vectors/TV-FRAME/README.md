# TV-FRAME — UART 帧层向量组

**向量集版本：** 1.2.0 | **依据：** UART_PROTOCOL.md v1.2 §2/§6 | **模式：** SIMULATED

## 覆盖矩阵（TEST_PLAN v1.2 TV-FRAME 行逐项对照）

| TEST_PLAN 要求 | 向量 |
|---|---|
| 分片 | TV-FRAME-002（3 片）、TV-FRAME-020（逐字节极限） |
| 粘连 | TV-FRAME-003（两帧一次喂入） |
| 噪声前缀 | TV-FRAME-004 |
| 坏 SOF | TV-FRAME-005 |
| 坏 version | TV-FRAME-006 |
| 长度 0 | TV-FRAME-008（帧层合法）/ TV-FRAME-009（全栈 payload 失败） |
| 长度最大 | TV-FRAME-010（512 B 满载，523 B 帧） |
| 长度超限 | TV-FRAME-011（513 → length_error） |
| 坏 CRC | TV-FRAME-007（单比特翻转） |
| 未知类型 | TV-FRAME-012（0x7F，CRC 有效） |
| 缓冲满 | TV-FRAME-016（环溢出计数 + 恢复） |
| 字节间超时 100 ms | TV-FRAME-013（150 ms 触发）/014（=100 ms 不触发）/015（100.01 ms 触发） |
| 五诊断计数器断言 | TV-FRAME-017（组合流精确计数） |
| sequence 两层语义/回绕 | TV-FRAME-018 |
| flags 忽略 | TV-FRAME-019 |
| 基础通路 | TV-FRAME-001 |

## 字节构造约定

向量用**结构化规格**描述帧（帧头字段 + payload 字面 JSON 串 + CRC 字面值），
执行器据此构造字节流。任何实现可用自己的编码器按同一规格重建字节：
CRC 字面值已用经 TV-CRC-001 验签锚定的参考实现计算，重建后若 CRC 字段
与字面值不符，说明**该实现的 CRC 有缺陷**（先修 CRC 再谈帧层）。

已用字面值速查（全部为 LSB 在前）：

| 帧 | payload | CRC |
|---|---|---|
| good_tel（seq=1001） | 187 B 遥测 | `3D C8` |
| bad_crc | 同上，CRC MSB 翻 bit0 | `3D C9` |
| bad_ver（version=02） | 同上 | `B6 DA` |
| unk（type=0x7F） | 25 B | `ED 7A` |
| len0（heartbeat，N=0） | 空 | `0B 3F` |
| overlen（N=513，fill 0x79） | 513 B | `90 AD` |
| payload512（seq=0） | 512 B | `C6 4B` |
| seq_ffff / seq_0000 | 42 B 心跳 | `87 39` / `92 C8` |
| flags_ff | 25 B | `73 B3` |
| hb_seq8 | 42 B 心跳 | `9D 06` |

## 计数器归因表（本组向量的预期依据）

| 错误 | 计数器 | 依据 |
|---|---|---|
| CRC 失败 | crc_errors | §6 名实对应 |
| payload_length>512 | length_errors | §2"按错帧计数" |
| 未知类型 | unknown_type | §3 明确 |
| version≠0x01 | dropped_frames | §10"丢弃并计数"；**解释性映射，Q1 待 Agent 00 确认** |
| 帧层接受但 payload 失败 | dropped_frames | §5"按整帧处理失败计数"；**解释性映射，Q1** |
| 字节间超时半帧 | dropped_frames | §6 明确 |
| 接收缓冲溢出 | buffer_overflow（承载缓冲） | §4.3/§6 |

## 对产品实现的复用方式

- **Agent 01（STM32）**：解析器单元测试直接重放本组 `stream` 字节序（含时间戳），
  断言事件序列与五计数器终值；HEARTBEAT stats（§4.3）上报值必须与内部计数一致。
- **Agent 02（ESP8266）**：同一字节序经串口注入（`uart_simulator.py attack` 模式），
  断言"坏帧不产生对应 MQTT 发布"。
- 时间戳由测试驱动注入（确定性），真实硬件上以实际 UART 波特率间隔近似。
