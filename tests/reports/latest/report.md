# TV-* 向量执行报告（SIMULATED）

- **Report ID**: RPT-T05-RUN-20261128T082751Z
- **执行时间(UTC)**: 2026-11-28T08:27:51+00:00
- **执行器**: tests/runners/run_vectors.py（impl=fixture）
- **向量集版本**: 1.2.0（从向量文件读取）
- **汇总**: 总计 159 = PASS 152 / FAIL 0 / BLOCKED 0 / NOT_RUN 7 / NOT_APPLICABLE 0
- **环境**: Python 3.11.15, SQLite 3.53.1, pyserial=3.5, paho-mqtt=None

> 状态词汇仅使用 NOT_RUN/PASS/FAIL/BLOCKED/NOT_APPLICABLE（AGENTS.md）。全部结果为 **SIMULATED**（PC 参考实现），不代表硬件验收。

## TV-CRC（依据 UART_PROTOCOL.md 1.2.0, DATA_SCHEMA.md 1.2.0, TEST_PLAN.md 1.2.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-CRC-001 | PASS | SIMULATED | {"crc_bitwise": "0x4b37", "crc_table": "0x4b37"} | 0.05 |
| TV-CRC-002 | PASS | SIMULATED | {"crc": "0xffff"} | 0.17 |
| TV-CRC-003 | PASS | SIMULATED | {"crc": "0x40bf"} | 0.03 |
| TV-CRC-004 | PASS | SIMULATED | {"crc": "0x807e"} | 0.01 |
| TV-CRC-005 | PASS | SIMULATED | {"crc": "0x208b", "crc_if_sof_included": "0x45af", "crc_if_crcfield_included": "0x0"} | 0.07 |
| TV-CRC-006 | PASS | SIMULATED | {"wire_order": "LSB,MSB"} | 0.01 |
| TV-CRC-007 | PASS | SIMULATED | {"lcg_len": 512, "crc": "0x4c49"} | 0.71 |
| TV-CRC-008 | PASS | SIMULATED | {"frame_len": 523, "decoded": 1} | 1.25 |
## TV-FRAME（依据 UART_PROTOCOL.md 1.2.0, DATA_SCHEMA.md 1.2.0, TEST_PLAN.md 1.2.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-FRAME-001 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.41 |
| TV-FRAME-002 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.43 |
| TV-FRAME-003 | PASS | SIMULATED | {"events": ["frame", "frame"], "frames": [{"message_type": 1, "sequence": 1001}, {"message_type": 3, "sequence": 8}],... | 0.46 |
| TV-FRAME-004 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.28 |
| TV-FRAME-005 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.26 |
| TV-FRAME-006 | PASS | SIMULATED | {"events": ["version_error"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 0, "unknown_type": 0, "dro... | 0.26 |
| TV-FRAME-007 | PASS | SIMULATED | {"events": ["crc_error"], "frames": [], "counters": {"crc_errors": 1, "length_errors": 0, "unknown_type": 0, "dropped... | 0.36 |
| TV-FRAME-008 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 3, "sequence": 5}], "counters": {"crc_errors": 0, "length_errors": ... | 0.05 |
| TV-FRAME-009 | PASS | SIMULATED | {"events": ["payload_bad"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 0, "unknown_type": 0, "dropp... | 0.08 |
| TV-FRAME-010 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 0}], "counters": {"crc_errors": 0, "length_errors": ... | 0.92 |
| TV-FRAME-011 | PASS | SIMULATED | {"events": ["length_error"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 1, "unknown_type": 0, "drop... | 0.38 |
| TV-FRAME-012 | PASS | SIMULATED | {"events": ["unknown_type"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 0, "unknown_type": 1, "drop... | 0.09 |
| TV-FRAME-013 | PASS | SIMULATED | {"events": ["timeout_drop", "frame"], "frames": [{"message_type": 3, "sequence": 8}], "counters": {"crc_errors": 0, "... | 0.15 |
| TV-FRAME-014 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.27 |
| TV-FRAME-015 | PASS | SIMULATED | {"events": ["timeout_drop"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 0, "unknown_type": 0, "drop... | 0.12 |
| TV-FRAME-016 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 3, "sequence": 8}], "counters": {"crc_errors": 0, "length_errors": ... | 0.18 |
| TV-FRAME-017 | PASS | SIMULATED | {"events": ["crc_error", "version_error", "length_error", "unknown_type", "payload_bad", "frame"], "frames": [{"messa... | 1.12 |
| TV-FRAME-018 | PASS | SIMULATED | {"events": ["frame", "frame"], "frames": [{"message_type": 3, "sequence": 65535}, {"message_type": 3, "sequence": 0}]... | 0.2 |
| TV-FRAME-019 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 3, "sequence": 6}], "counters": {"crc_errors": 0, "length_errors": ... | 0.1 |
| TV-FRAME-020 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.39 |
| TV-FRAME-021 | PASS | SIMULATED | {"events": ["crc_error", "frame"], "frames": [{"message_type": 3, "sequence": 7}], "counters": {"crc_errors": 1, "len... | 0.13 |
| TV-FRAME-022 | PASS | SIMULATED | {"events": ["crc_error", "crc_error", "frame"], "frames": [{"message_type": 3, "sequence": 7}], "counters": {"crc_err... | 0.13 |
| TV-FRAME-023 | PASS | SIMULATED | {"events": ["crc_error", "frame"], "frames": [{"message_type": 3, "sequence": 8}], "counters": {"crc_errors": 1, "len... | 0.43 |
| TV-FRAME-024 | PASS | SIMULATED | {"first_events": {"frame": 0, "length_errors": 37, "reference_length_errors": 37}, "second_events": ["timeout_drop", ... | 0.61 |
## TV-PAYLOAD（依据 UART_PROTOCOL.md 1.2.0, DATA_SCHEMA.md 1.2.0, TEST_PLAN.md 1.2.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-PAYLOAD-001 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.05 |
| TV-PAYLOAD-002 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-003 | PASS | SIMULATED | {"valid": false, "errors": ["缺少必填字段 device_id"], "warnings": []} | 0.02 |
| TV-PAYLOAD-004 | PASS | SIMULATED | {"valid": false, "errors": ["sequence 必须为 JSON 整数字面量（int 字段不接受 NoneType）"], "warnings": []} | 0.03 |
| TV-PAYLOAD-005 | PASS | SIMULATED | {"valid": false, "errors": ["sequence 必须为 JSON 整数字面量（int 字段不接受 str）"], "warnings": []} | 0.03 |
| TV-PAYLOAD-006 | PASS | SIMULATED | {"valid": false, "errors": ["sensors 必填且必须为数组（可为空数组）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-007 | PASS | SIMULATED | {"valid": false, "errors": ["values 必填（允许空对象 {}）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-008 | PASS | SIMULATED | {"valid": false, "errors": ["status≠ok 时必须携带 error_code（JSON 整数字面量）"], "warnings": []} | 0.03 |
| TV-PAYLOAD-009 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-010 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-011 | PASS | SIMULATED | {"valid": false, "errors": ["payload 不是合法 JSON: non-finite numeric literal: NaN"], "warnings": []} | 0.03 |
| TV-PAYLOAD-012 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": ["指标 'temperature_c'=200.0 超出有效范围 [-40.0, 80.0]（status=ok 时驱动侧应标 error/2002... | 0.03 |
| TV-PAYLOAD-013 | PASS | SIMULATED | {"valid": false, "errors": ["device_id='STM32-001!' 不符合 ID 格式（精确整串匹配）^[a-z0-9_][a-z0-9_-]{0,31}$"], "warnings": []} | 0.02 |
| TV-PAYLOAD-014 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.04 |
| TV-PAYLOAD-015 | PASS | SIMULATED | {"valid": false, "errors": ["capabilities 必填且必须为 object", "device_info.sensors 至少 1 个元素（UART §4.2）"], "warnings": []} | 0.03 |
| TV-PAYLOAD-016 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-017 | PASS | SIMULATED | {"valid": false, "errors": ["stats 全有或全无：缺少 ['buffer_overflow']（五计数器冻结枚举）"], "warnings": []} | 0.03 |
| TV-PAYLOAD-018 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-PAYLOAD-019 | PASS | SIMULATED | {"valid": false, "errors": ["parameters 必填（无参命令为 {}）"], "warnings": []} | 0.01 |
| TV-PAYLOAD-020 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-021 | PASS | SIMULATED | {"valid": false, "errors": ["result='accepted' 不在冻结枚举 success|rejected|error（accepted 已废弃，UART 层不允许 timeout）", "messa... | 0.02 |
| TV-PAYLOAD-022 | PASS | SIMULATED | {"valid": false, "errors": ["error_code=0 当且仅当 result=success", "result='success' 与错误码类别不对应：success ↔ [0]，得到 1001（DAT... | 0.03 |
| TV-PAYLOAD-023 | PASS | SIMULATED | {"valid": false, "errors": ["result=rejected 时 error_code 不得为 0", "result='rejected' 与错误码类别不对应：rejected ↔ [1001, 1002... | 0.02 |
| TV-PAYLOAD-024 | PASS | SIMULATED | {"valid": false, "errors": ["result='timeout' 不在冻结枚举 success|rejected|error", "message 必须为 string"], "warnings": []} | 0.02 |
| TV-PAYLOAD-025 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.03 |
| TV-PAYLOAD-026 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-027 | PASS | SIMULATED | {"valid": false, "errors": ["status='Ok' 不在冻结枚举 ok|error|unavailable（区分大小写）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-028 | PASS | SIMULATED | {"valid": false, "errors": ["status=ok 时 error_code 必须为 0 或省略，得到 5（=0 当且仅当 ok）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-029 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": ["未知 sensor_type 'SCD30'（接收方透传，UI 按'未知类型'展示）", "未注册指标键 'co2_ppm'（DATA_SCHEM... | 0.02 |
| TV-PAYLOAD-030 | PASS | SIMULATED | {"valid": false, "errors": ["payload 含 NUL 字节（禁止）", "payload 不是合法 JSON: Expecting value: line 1 column 14 (char 13)"]... | 0.04 |
| TV-PAYLOAD-031 | PASS | SIMULATED | {"valid": false, "errors": ["payload 含 UTF-8 BOM（禁止）", "payload 不是合法 JSON: Unexpected UTF-8 BOM (decode using utf-8-s... | 0.02 |
| TV-PAYLOAD-032 | PASS | SIMULATED | {"valid": false, "errors": ["payload 不是合法 UTF-8: 'utf-8' codec can't decode byte 0xff in position 1: invalid start by... | 0.02 |
| TV-PAYLOAD-033 | PASS | SIMULATED | {"valid": false, "errors": ["message 必须为 string"], "warnings": []} | 0.02 |
| TV-PAYLOAD-034 | PASS | SIMULATED | {"valid": false, "errors": ["status=error 时 error_code 不得为 0（=0 当且仅当 status=ok）"], "warnings": []} | 0.03 |
| TV-PAYLOAD-035 | PASS | SIMULATED | {"valid": false, "errors": ["status=unavailable 时 error_code 必须为 2003，得到 9999（unavailable ⇔ 2003）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-036 | PASS | SIMULATED | {"cases": [{"case": "device_id 尾随换行", "valid": false}, {"case": "command_id 尾随换行", "valid": false}]} | 0.04 |
| TV-PAYLOAD-037 | PASS | SIMULATED | {"cases": [{"case": "sequence=2^32 超出 uint32", "valid": false}, {"case": "uptime_ms=1.0 浮点字面量", "valid": false}, {"ca... | 0.04 |
| TV-PAYLOAD-038 | PASS | SIMULATED | {"valid": false, "errors": ["sensors 元素数 9 超出上限 8"], "warnings": []} | 0.05 |
| TV-PAYLOAD-039 | PASS | SIMULATED | {"cases": [{"case": "缺 command_id", "valid": false}, {"case": "缺 command", "valid": false}]} | 0.03 |
## TV-MQTT（依据 MQTT_PROTOCOL.md 1.2.0, DATA_SCHEMA.md 1.2.0, TEST_PLAN.md 1.2.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-MQTT-001 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.05 |
| TV-MQTT-002 | PASS | SIMULATED | {"valid": false, "errors": ["type('telemetry') 与 Topic('status') 不一致，必须丢弃并记录"], "warnings": []} | 0.02 |
| TV-MQTT-003 | PASS | SIMULATED | {"valid": false, "errors": ["device_id('stm32_999') 与 Topic 内('stm32_001')不一致，必须丢弃并记录"], "warnings": []} | 0.02 |
| TV-MQTT-004 | PASS | SIMULATED | {"valid": false, "errors": ["schema_version 判定拒绝: 缺失 schema_version（记 schema_mismatch, error）"], "warnings": []} | 0.02 |
| TV-MQTT-005 | PASS | SIMULATED | {"valid": false, "errors": ["schema_version 判定拒绝: 主版本不同: got='2.0' cur='1.0'（记 schema_mismatch, error）"], "warnings":... | 0.02 |
| TV-MQTT-006 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-MQTT-007 | PASS | SIMULATED | {"valid": false, "errors": ["message_id='a0000000b0000000c0000000d0000000e0000000f0000000a0000000b00000001' 不符合格式 ^[A... | 0.02 |
| TV-MQTT-008 | PASS | SIMULATED | {"cases": [{"case": "message_id 空串", "valid": false}, {"case": "message_id 非 ASCII", "valid": false}]} | 0.05 |
| TV-MQTT-009 | PASS | SIMULATED | {"valid": false, "errors": ["timestamp_utc_ms 必须为 int 或 null（未同步必须为 null）"], "warnings": []} | 0.02 |
| TV-MQTT-010 | PASS | SIMULATED | {"valid": false, "errors": ["gateway_uptime_ms 必填且必须为 uint32（网关四类消息共用 envelope 构造路径，§3.2）"], "warnings": []} | 0.01 |
| TV-MQTT-011 | PASS | SIMULATED | {"cases": [{"case": "data 缺失", "valid": false}, {"case": "data 为数组（非 object）", "valid": false}]} | 0.02 |
| TV-MQTT-012 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-MQTT-013 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-MQTT-014 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-MQTT-015 | PASS | SIMULATED | {"valid": false, "errors": ["status.data.state='Online' 不在冻结枚举 online|offline"], "warnings": []} | 0.01 |
| TV-MQTT-016 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-MQTT-017 | PASS | SIMULATED | {"qos_retain": {"telemetry": [1, false], "status": [1, true], "event": [1, false], "command": [1, false], "response":... | 0.02 |
| TV-MQTT-018 | PASS | SIMULATED | {"allowed": [true, false, true]} | 0.02 |
| TV-MQTT-019 | PASS | SIMULATED | {"valid": false, "errors": ["event_type='custom_debug_event' 不在 §6.1 冻结注册表（新增必须经 ADR）"], "warnings": []} | 0.02 |
| TV-MQTT-020 | PASS | SIMULATED | {"allowed": [true, true, true]} | 0.01 |
| TV-MQTT-021 | PASS | SIMULATED | {"first_time": [true, false, false, true], "duplicates": 2} | 0.02 |
| TV-MQTT-022 | PASS | SIMULATED | {"valid": false, "errors": ["Topic 非法: 'home/livingroom/temp'（应为 iot/v1/devices/{device_id}/{telemetry|status|event|c... | 0.01 |
| TV-MQTT-023 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-MQTT-024 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-MQTT-025 | PASS | SIMULATED | {"cases": [{"case": "device_info 结构合法", "valid": true}, {"case": "缺 capabilities", "valid": false}, {"case": "sensors... | 0.15 |
| TV-MQTT-026 | PASS | SIMULATED | {"constants": {"KEEPALIVE_DEFAULT_S": 30, "KEEPALIVE_MIN_S": 15, "KEEPALIVE_MAX_S": 120, "RECONNECT_BACKOFF_INITIAL_M... | 0.01 |
| TV-MQTT-027 | PASS | SIMULATED | {"cases": [{"case": "sensor_status 结构合法", "valid": true}, {"case": "sensor 元素缺 error_code", "valid": false}, {"case":... | 0.07 |
| TV-MQTT-028 | PASS | SIMULATED | {"cases": [{"case": "response 缺两个时间字段", "valid": false}, {"case": "command 缺 timestamp_utc_ms", "valid": false}, {"ca... | 0.06 |
| TV-MQTT-029 | PASS | SIMULATED | {"cases": [{"value": "1", "ok": false}, {"value": "1.x", "ok": false}, {"value": "01.0", "ok": false}, {"value": " 1.... | 0.04 |
| TV-MQTT-030 | PASS | SIMULATED | {"cases": [{"case": "含空格", "valid": false}, {"case": "含 /", "valid": false}, {"case": "含 #", "valid": false}, {"case"... | 0.06 |
| TV-MQTT-031 | PASS | SIMULATED | {"topic_illegal": true} | 0.0 |
| TV-MQTT-032 | PASS | SIMULATED | {"first_time": [true, true, true, false], "duplicates": 1} | 0.01 |
| TV-MQTT-033 | PASS | SIMULATED | {"cases": [{"case": "firmware_version 键缺失", "valid": false}, {"case": "wifi_rssi_dbm=500 越界", "valid": false}, {"case... | 0.04 |
| TV-MQTT-034 | PASS | SIMULATED | {"cases": [{"case": "severity 与注册表不一致", "valid": false}, {"case": "uart_error_rate_recovered + info 接受", "valid": tru... | 0.02 |
| TV-MQTT-035 | PASS | SIMULATED | {"allowed": [true, false, true, true, true]} | 0.02 |
| TV-MQTT-036 | PASS | SIMULATED | {"constants": {"CLEAN_SESSION": true, "STATUS_REFRESH_MS": 60000, "STATUS_REFRESH_MIN_MS": 10000, "STATUS_REFRESH_MAX... | 0.01 |
| TV-MQTT-037 | PASS | SIMULATED | {"events": ["stm32_heartbeat_lost", "stm32_heartbeat_recovered"]} | 0.01 |
## TV-CMD（依据 MQTT_PROTOCOL.md 1.2.0, UART_PROTOCOL.md 1.2.0, DATA_SCHEMA.md 1.2.0, INTERFACE_CONTRACTS.md 1.2.0, TEST_PLAN.md 1.2.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-CMD-001 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true, "respond": t... | 0.04 |
| TV-CMD-002 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true, "respond": t... | 0.03 |
| TV-CMD-003 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true, "respond": t... | 0.02 |
| TV-CMD-004 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1003, "message": "interval_ms=1999 越界 [2000, 3600000]；V1.0 一律... | 0.03 |
| TV-CMD-005 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1003, "message": "interval_ms=3600001 越界 [2000, 3600000]；V1.0... | 0.02 |
| TV-CMD-006 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1002, "message": "interval_ms 类型错误（须为 JSON 整数字面量，got str）", "... | 0.02 |
| TV-CMD-007 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1002, "message": "parameters 键集与 §8 定义不一致（缺 ['interval_ms']，多... | 0.03 |
| TV-CMD-008 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1001, "message": "未知命令 'reboot'（白名单外）", "forward_to_uart": fa... | 0.03 |
| TV-CMD-009 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1004, "message": "device_id 'stm32_002' 不匹配本网关 'stm32_001'", ... | 0.02 |
| TV-CMD-010 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1004, "message": "device_id 'stm32_002' 不匹配本网关 'stm32_001'", ... | 0.02 |
| TV-CMD-011 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true, "respond": t... | 0.02 |
| TV-CMD-012 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true, "respond": t... | 0.01 |
| TV-CMD-013 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1002, "message": "parameters 键集与 §8 定义不一致（缺 []，多 ['verbose']）... | 0.02 |
| TV-CMD-014 | PASS | SIMULATED | {"continue_retry": [true, true, false], "gaps_ms": [300, 300, 0], "timeout_response": {"schema_version": "1.0", "mess... | 0.02 |
| TV-CMD-015 | PASS | SIMULATED | {"command_id": "cmd-A", "state": "success", "late_responses": []} | 0.02 |
| TV-CMD-016 | PASS | SIMULATED | {"command_id": "cmd-A", "state": "timeout", "late_responses": [{"result": "success"}]} | 0.01 |
| TV-CMD-017 | PASS | SIMULATED | {"ui_states": ["success", "rejected", "error", "timeout", "pending"]} | 0.01 |
| TV-CMD-018 | PASS | SIMULATED | {"command_id": "cmd-A", "state": "pending", "late_responses": []} | 0.01 |
| TV-CMD-019 | PASS | SIMULATED | {"passthrough": true} | 0.02 |
| TV-CMD-020 | PASS | SIMULATED | {"valid": 7, "invalid": 9} | 0.1 |
| TV-CMD-021 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1002, "message": "parameters 键集与 §8 定义不一致（缺 []，多 ['force']）",... | 0.03 |
| TV-CMD-022 | PASS | SIMULATED | {"cases": [{"case": "envelope 失败（缺 message_id）→ 不响应", "error_code": 0, "respond": false}, {"case": "command_id 非法 ID ... | 0.11 |
| TV-CMD-023 | PASS | SIMULATED | {"cases": [{"case": "命中缓存重发同一响应", "dropped_while_busy": 0, "cache_size": 1}, {"case": "LRU 16：最旧条目淘汰后重提交重新转发", "dropp... | 0.32 |
| TV-CMD-024 | PASS | SIMULATED | {"worst_case_ms": 4200, "qt_timeout": 5000} | 0.01 |
| TV-CMD-025 | PASS | SIMULATED | {"cases": [{"case": "busy 期间到达 → 丢弃不响应", "dropped_while_busy": 1, "cache_size": 0}]} | 0.06 |
## TV-DB（依据 DATABASE_SCHEMA.md 1.2.0, DATA_SCHEMA.md 1.2.0, MQTT_PROTOCOL.md 1.2.0, TEST_PLAN.md 1.2.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-DB-001 | PASS | SIMULATED | {"user_version": 1, "tables": 6, "indexes": 8, "sensors_pk": ["device_id", "sensor_id"]} | 15.56 |
| TV-DB-002 | PASS | SIMULATED | {"journal_mode": "wal", "synchronous": 1, "foreign_keys": 1, "busy_timeout": 5000} | 14.33 |
| TV-DB-003 | PASS | SIMULATED | {"gate_skipped": true, "forced_replay_rejected": true, "objects_unchanged": true, "user_version_stays": 1} | 14.84 |
| TV-DB-004 | PASS | SIMULATED | {"user_version_stays": 1, "rolled_back": true} | 13.86 |
| TV-DB-005 | PASS | SIMULATED | {"messages": 1, "values": 2, "skips": 1} | 14.9 |
| TV-DB-006 | PASS | SIMULATED | {"devices": 1, "sensors": 1, "last_seen": 1795750005500, "sensor_key": [["stm32_042", "sensor_099"]]} | 14.53 |
| TV-DB-007 | PASS | SIMULATED | {"value_sensor_ids": ["sensor_001"], "status_values": ["ok"], "sensor_error_events": 1} | 14.57 |
| TV-DB-008 | PASS | SIMULATED | {"metric_keys": ["humidity_rh"]} | 14.26 |
| TV-DB-009 | PASS | SIMULATED | {"device_timestamp_utc_ms": null} | 13.77 |
| TV-DB-010 | PASS | SIMULATED | {"atomicity": "rolled_back"} | 13.5 |
| TV-DB-011 | PASS | SIMULATED | {"returned": 1000, "total": 1200} | 31.22 |
| TV-DB-012 | PASS | SIMULATED | {"write_failed_then_recovered": true, "rows_before_full": 14} | 38.59 |
| TV-DB-013 | PASS | SIMULATED | {"states": {"c-ok": "success", "c-rej": "rejected", "c-err": "error", "c-to": "timeout", "c-pend": "pending"}, "enum_... | 13.21 |
| TV-DB-014 | PASS | SIMULATED | {"inserted": 4, "invalid_rejected": true} | 14.23 |
| TV-DB-015 | PASS | SIMULATED | {"values_by_device": [["stm32_001", 25.0], ["stm32_002", 30.0]], "sensors_rows": 2} | 14.8 |
| TV-DB-016 | PASS | SIMULATED | {"rows": 180000, "page_rows": 1000, "series_rows": 3601, "write_s": 1.215, "page_ms": 2.05, "series_ms": 14.53, "plan... | 1246.54 |
| TV-DB-017 | PASS | SIMULATED | {"processed_twice": true, "state_after_first": "offline", "state_after_second": "offline", "last_seen_after_second": ... | 13.92 |
| TV-DB-018 | PASS | SIMULATED | {"rejected_metric_absent": true, "sensor_error_events": 1} | 14.67 |
| TV-DB-019 | PASS | SIMULATED | {"violation_rejected": true, "values_rows": 2} | 14.76 |

## 解释性约定（均已裁决回填，ADR-0003 J1–J7）

- `TV-FRAME-006`: 已裁决（ADR-0003 J1，UART v1.2 §6.1/§6.2）：version 错帧计 dropped_frames；校验顺序冻结为 长度→CRC→version→type→payload，一帧只归因首个失败项
- `TV-PAYLOAD-012`: 已裁决（ADR-0003 J2，DATA_SCHEMA v1.2 §2/DB §4.2）：传输层不拒绝只告警；驱动侧强制标 error/2002；Qt 入库侧逐 metric 拒收并生成 sensor_error 事件（60 s 限频）——断言见 TV-DB-018
- `TV-PAYLOAD-017`: 已裁决（ADR-0003 J7，UART v1.2 §4.3）：stats 全有或全无——一旦出现五个冻结键必须齐全
- `TV-CMD-010`: 已裁决（ADR-0003 J4，MQTT v1.2 §7.4）：device 不匹配最先判定（1004），不再判命令内容；1004 响应发布在网关自身 response Topic（device_id=网关自身，command_id 回显），不得发布到他人 Topic——见 TV-CMD-022
- `TV-CMD-013`: 已裁决（ADR-0003 J5，MQTT v1.2 §8）：严格口径并推广到全部命令——parameters 键集必须与定义完全一致，多、少均为 1002
- `TV-CMD-018`: 已裁决（ADR-0003 J6，IC 命令生命周期/UART v1.2 §4.5）：Qt 侧仅记录、不驱动状态迁移；UART 层修正为 STM32 对缺失/非法 command_id 的 COMMAND 丢弃并计数、不响应——断言见 TV-PAYLOAD-039/TV-CMD-022

## 已声明未执行（NOT_RUN）

| ID | 测试 | 模式 | 原因 |
|---|---|---|---|
| T-QT-001 | tst_json_validate — Qt MQTT 消息校验重放 TV-MQTT 向量 | SIMULATED | 被测代码（Agent 03 infrastructure）与 Qt 构建环境（G11/O3）未交付 |
| T-QT-002 | tst_repository — Repository 写入规则重放 TV-DB 向量（--impl product） | SIMULATED | 产品迁移与 Repository 未交付（Agent 03）；当前仅 fixture 可执行 |
| T-QT-003 | tst_command_ui_states — UI 四态与迟到响应 | SIMULATED | Agent 04 UI 未开始（M2） |
| T-INT-001 | Broker 重启恢复（ESP 重连 + Qt 重订阅） | SIMULATED | EMQX 未部署（Agent 06 遗留项 O2）；脚本就绪：scripts/mqtt_broker_restart_test.py |
| T-INT-002 | QoS 1 重复/乱序注入 → Qt 幂等断言 | SIMULATED | 依赖 T-INT-001 的 Broker 与 Qt 端运行 |
| T-INT-003 | Wi-Fi 断开恢复 / LWT offline→online（真实 ESP） | HARDWARE | 无硬件（HARDWARE 场景，M3/M4 由 Agent 06 组织） |
| T-SOAK-001 | 24h 稳定性（Soak） | HARDWARE | M4 阶段任务（Agent 05/06 协作） |
