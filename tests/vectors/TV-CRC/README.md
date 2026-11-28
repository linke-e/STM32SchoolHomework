# TV-CRC — CRC 算法一致性向量组

**向量集版本：** 1.2.0 | **依据：** UART_PROTOCOL.md v1.2 §2.2 | **模式：** SIMULATED

## 目的

把 CRC-16/MODBUS 的**全部冻结参数**固化为可执行断言，供 Agent 01（STM32）、
Agent 02（ESP8266）、Agent 05（本参考实现）三方实现互审；Agent 03 若自实现
CRC 亦适用。**TV-CRC-001 是 M0 Gate O1 的关键判据**。

## 向量清单

| ID | 断言 | 预期 | 依据 |
|---|---|---|---|
| TV-CRC-001 | `"123456789"` 验签 | `0x4B37` | §2.2（冻结验签值，三方必测） |
| TV-CRC-002 | 空输入 | `0xFFFF`（初值保持） | §2.2 init |
| TV-CRC-003 | 单字节 `0x00` | `0x40BF` | §2.2 |
| TV-CRC-004 | 单字节 `0x01` | `0x807E` | §2.2 |
| TV-CRC-005 | 计算范围 = version..payload（不含 SOF/CRC 字段） | `0xA081`；含 SOF→`0xC5A5`；含 CRC 字段→`0x0000` | §2.2 计算范围 |
| TV-CRC-006 | 字节序 LSB 在前 | `0x81 0xA0` | §2.2 发送顺序 |
| TV-CRC-007 | 逐位法 ≡ 查表法（512 B 确定性序列） | 两实现全等 | 实现互审 |
| TV-CRC-008 | 512 B payload 最大帧端到端 | 523 B 帧解码通过，计数器全 0 | §2 |

## 使用方法

1. **实现自测**：任何 CRC 实现合入前先跑 TV-CRC-001；失败即阻断合入。
2. **向量重放**：`python tests/runners/run_vectors.py --domain TV-CRC`
3. **互审**：TV-CRC-003/004/005 的字面值可用于对方实现的单元测试硬编码比对，
   避免循环依赖（不要求对方引入 Python）。

## 字面值生成方法（可复核）

全部字面值由**逐位法与查表法双实现一致**后输出；算法正确性由 TV-CRC-001
对照 RevEng catalog 公认验签值锚定。重建方式：

```
数据 D → crc = 0xFFFF；对每字节：crc ^= byte；重复 8 次：crc = LSB(crc) ? (crc>>1)^0xA001 : crc>>1
```

`payload_512.json` 提供 TV-CRC-008 的 512 字节 payload 完整字面值（UTF-8
编码后恰为 512 字节；pad = 316 个 `x`），配套 CRC 线上字节 `[0xC6, 0x4B]`。
