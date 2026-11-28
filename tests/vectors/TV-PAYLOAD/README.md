# TV-PAYLOAD — 六类 UART payload 向量组

**向量集版本：** 1.2.0 | **依据：** UART_PROTOCOL.md v1.2 §4–§5、DATA_SCHEMA.md v1.2 | **模式：** SIMULATED

## 清单

| 消息类型 | 合法 | 违例 |
|---|---|---|
| TELEMETRY (0x01) | 001、002（空数组）、009（error+空 values） | 003–008（缺键/类型）、010 对偶（未知键忽略）、011（NaN）、012（越界告警）、013（ID 格式）、029（未知 sensor_type） |
| DEVICE_INFO (0x02) | 014 | 015（缺 capabilities） |
| HEARTBEAT (0x03) | 016（含 stats） | 017（stats 缺键） |
| COMMAND (0x10) | 018 | 019（缺 parameters） |
| RESPONSE (0x11) | 020 | 021（accepted 废弃）、022/023（不变式）、024（UART 出现 timeout）、033（message 可选性 Q3） |
| SENSOR_STATUS (0x12) | 025、026 | 027（大小写）、028（ok+非零码） |
| 字节层 | — | 030（NUL）、031（BOM）、032（非 UTF-8） |

## 职责切分（重要）

指标有效范围（DATA_SCHEMA §2）的**强制点**不在 UART/ESP 透传层：

1. **STM32 驱动侧**：读数越界 → `status=error, error_code=2002`，不进 values（TV-PAYLOAD-012 注）。
2. **ESP8266**：透传（必填键/类型失败才整帧拒绝，§5）。
3. **Qt 入库**：仅 `status=ok` 且在范围内写入 telemetry_values（TV-DB-007/008 断言）。

因此 TV-PAYLOAD-012（200.0 ℃，status=ok）在**透传层断言为合法 + 告警**，
其入库拒绝行为由 TV-DB-008 断言，其驱动行为由 HARDWARE 场景覆盖。
