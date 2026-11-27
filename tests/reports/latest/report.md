# TV-* 向量执行报告（SIMULATED）

- **Report ID**: RPT-T05-RUN-20261127T124837Z
- **执行时间(UTC)**: 2026-11-27T12:48:37+00:00
- **执行器**: tests/runners/run_vectors.py（impl=fixture）
- **向量集版本**: 1.0.0
- **汇总**: 总计 128 = PASS 121 / FAIL 0 / BLOCKED 0 / NOT_RUN 7 / NOT_APPLICABLE 0
- **环境**: Python 3.11.15, SQLite 3.53.1, pyserial=3.5, paho-mqtt=None

> 状态词汇仅使用 NOT_RUN/PASS/FAIL/BLOCKED/NOT_APPLICABLE（AGENTS.md）。全部结果为 **SIMULATED**（PC 参考实现），不代表硬件验收。

## TV-CRC（依据 UART_PROTOCOL.md 1.1.0, DATA_SCHEMA.md 1.1.0, TEST_PLAN.md 1.1.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-CRC-001 | PASS | SIMULATED | {"crc_bitwise": "0x4b37", "crc_table": "0x4b37"} | 0.05 |
| TV-CRC-002 | PASS | SIMULATED | {"crc": "0xffff"} | 0.14 |
| TV-CRC-003 | PASS | SIMULATED | {"crc": "0x40bf"} | 0.01 |
| TV-CRC-004 | PASS | SIMULATED | {"crc": "0x807e"} | 0.01 |
| TV-CRC-005 | PASS | SIMULATED | {"crc": "0x208b", "crc_if_sof_included": "0x45af", "crc_if_crcfield_included": "0x0"} | 0.05 |
| TV-CRC-006 | PASS | SIMULATED | {"wire_order": "LSB,MSB"} | 0.01 |
| TV-CRC-007 | PASS | SIMULATED | {"lcg_len": 512, "crc": "0x4c49"} | 0.73 |
| TV-CRC-008 | PASS | SIMULATED | {"frame_len": 523, "decoded": 1} | 0.97 |
## TV-FRAME（依据 UART_PROTOCOL.md 1.1.0, DATA_SCHEMA.md 1.1.0, TEST_PLAN.md 1.1.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-FRAME-001 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.83 |
| TV-FRAME-002 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.31 |
| TV-FRAME-003 | PASS | SIMULATED | {"events": ["frame", "frame"], "frames": [{"message_type": 1, "sequence": 1001}, {"message_type": 3, "sequence": 8}],... | 0.43 |
| TV-FRAME-004 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.23 |
| TV-FRAME-005 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.2 |
| TV-FRAME-006 | PASS | SIMULATED | {"events": ["version_error"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 0, "unknown_type": 0, "dro... | 0.21 |
| TV-FRAME-007 | PASS | SIMULATED | {"events": ["crc_error"], "frames": [], "counters": {"crc_errors": 1, "length_errors": 0, "unknown_type": 0, "dropped... | 0.19 |
| TV-FRAME-008 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 3, "sequence": 5}], "counters": {"crc_errors": 0, "length_errors": ... | 0.05 |
| TV-FRAME-009 | PASS | SIMULATED | {"events": ["payload_bad"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 0, "unknown_type": 0, "dropp... | 0.09 |
| TV-FRAME-010 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 0}], "counters": {"crc_errors": 0, "length_errors": ... | 0.79 |
| TV-FRAME-011 | PASS | SIMULATED | {"events": ["length_error"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 1, "unknown_type": 0, "drop... | 0.21 |
| TV-FRAME-012 | PASS | SIMULATED | {"events": ["unknown_type"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 0, "unknown_type": 1, "drop... | 0.06 |
| TV-FRAME-013 | PASS | SIMULATED | {"events": ["timeout_drop", "frame"], "frames": [{"message_type": 3, "sequence": 8}], "counters": {"crc_errors": 0, "... | 0.09 |
| TV-FRAME-014 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.2 |
| TV-FRAME-015 | PASS | SIMULATED | {"events": ["timeout_drop"], "frames": [], "counters": {"crc_errors": 0, "length_errors": 0, "unknown_type": 0, "drop... | 0.06 |
| TV-FRAME-016 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 3, "sequence": 8}], "counters": {"crc_errors": 0, "length_errors": ... | 0.14 |
| TV-FRAME-017 | PASS | SIMULATED | {"events": ["crc_error", "version_error", "length_error", "unknown_type", "payload_bad", "frame"], "frames": [{"messa... | 0.62 |
| TV-FRAME-018 | PASS | SIMULATED | {"events": ["frame", "frame"], "frames": [{"message_type": 3, "sequence": 65535}, {"message_type": 3, "sequence": 0}]... | 0.16 |
| TV-FRAME-019 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 3, "sequence": 6}], "counters": {"crc_errors": 0, "length_errors": ... | 0.08 |
| TV-FRAME-020 | PASS | SIMULATED | {"events": ["frame"], "frames": [{"message_type": 1, "sequence": 1001}], "counters": {"crc_errors": 0, "length_errors... | 0.31 |
## TV-PAYLOAD（依据 UART_PROTOCOL.md 1.1.0, DATA_SCHEMA.md 1.1.0, TEST_PLAN.md 1.1.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-PAYLOAD-001 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.03 |
| TV-PAYLOAD-002 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-PAYLOAD-003 | PASS | SIMULATED | {"valid": false, "errors": ["缺少必填字段 device_id"], "warnings": []} | 0.02 |
| TV-PAYLOAD-004 | PASS | SIMULATED | {"valid": false, "errors": ["sequence 必填且必须为非负 integer（业务采样计数）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-005 | PASS | SIMULATED | {"valid": false, "errors": ["sequence 必填且必须为非负 integer（业务采样计数）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-006 | PASS | SIMULATED | {"valid": false, "errors": ["sensors 必填且必须为数组（可为空数组）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-007 | PASS | SIMULATED | {"valid": false, "errors": ["values 必填（允许空对象 {}）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-008 | PASS | SIMULATED | {"valid": false, "errors": ["status != ok 时必须提供 error_code（integer）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-009 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-010 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-011 | PASS | SIMULATED | {"valid": false, "errors": ["payload 不是合法 JSON: non-finite numeric literal: NaN"], "warnings": []} | 0.1 |
| TV-PAYLOAD-012 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": ["指标 'temperature_c'=200.0 超出有效范围 [-40.0, 80.0]（status=ok 时应由驱动侧标 error/200... | 0.03 |
| TV-PAYLOAD-013 | PASS | SIMULATED | {"valid": false, "errors": ["device_id='STM32-001!' 不符合 ID 格式 ^[a-z0-9_][a-z0-9_-]{0,31}$"], "warnings": []} | 0.02 |
| TV-PAYLOAD-014 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.03 |
| TV-PAYLOAD-015 | PASS | SIMULATED | {"valid": false, "errors": ["capabilities 必填且必须为 object"], "warnings": []} | 0.02 |
| TV-PAYLOAD-016 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.03 |
| TV-PAYLOAD-017 | PASS | SIMULATED | {"valid": false, "errors": ["stats.buffer_overflow 必须为 uint32（0..2^32-1）（五计数器冻结枚举）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-018 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-PAYLOAD-019 | PASS | SIMULATED | {"valid": false, "errors": ["parameters 必填（无参命令为 {}）"], "warnings": []} | 0.02 |
| TV-PAYLOAD-020 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-021 | PASS | SIMULATED | {"valid": false, "errors": ["result='accepted' 不在冻结枚举 success|rejected|error（accepted 已废弃，UART 层不允许 timeout）"], "warn... | 0.02 |
| TV-PAYLOAD-022 | PASS | SIMULATED | {"valid": false, "errors": ["error_code=0 当且仅当 result=success"], "warnings": []} | 0.03 |
| TV-PAYLOAD-023 | PASS | SIMULATED | {"valid": false, "errors": ["result=rejected 时 error_code 不得为 0"], "warnings": ["rejected 的 error_code 按语义应属 1xxx（校验拒... | 0.03 |
| TV-PAYLOAD-024 | PASS | SIMULATED | {"valid": false, "errors": ["result='timeout' 不在冻结枚举 success|rejected|error"], "warnings": []} | 0.03 |
| TV-PAYLOAD-025 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.03 |
| TV-PAYLOAD-026 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-PAYLOAD-027 | PASS | SIMULATED | {"valid": false, "errors": ["status='Ok' 不在冻结枚举 ok|error|unavailable（区分大小写）"], "warnings": []} | 0.03 |
| TV-PAYLOAD-028 | PASS | SIMULATED | {"valid": false, "errors": ["status=ok 时 error_code 必须为 0，得到 5"], "warnings": ["error_code=5 为未注册码（DATA_SCHEMA §5，新增须... | 0.03 |
| TV-PAYLOAD-029 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": ["未知 sensor_type 'SCD30'（接收方可透传，UI 按'未知类型'展示）", "未注册指标键 'co2_ppm'（DATA_SCHE... | 0.03 |
| TV-PAYLOAD-030 | PASS | SIMULATED | {"valid": false, "errors": ["payload 含 NUL 字节（禁止）", "payload 不是合法 JSON: Expecting value: line 1 column 14 (char 13)"]... | 0.05 |
| TV-PAYLOAD-031 | PASS | SIMULATED | {"valid": false, "errors": ["payload 含 UTF-8 BOM（禁止）", "payload 不是合法 JSON: Unexpected UTF-8 BOM (decode using utf-8-s... | 0.03 |
| TV-PAYLOAD-032 | PASS | SIMULATED | {"valid": false, "errors": ["payload 不是合法 UTF-8: 'utf-8' codec can't decode byte 0xff in position 1: invalid start by... | 0.03 |
| TV-PAYLOAD-033 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
## TV-MQTT（依据 MQTT_PROTOCOL.md 1.1.0, DATA_SCHEMA.md 1.1.0, TEST_PLAN.md 1.1.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-MQTT-001 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.05 |
| TV-MQTT-002 | PASS | SIMULATED | {"valid": false, "errors": ["type('telemetry') 与 Topic('status') 不一致，必须丢弃并记录"], "warnings": []} | 0.02 |
| TV-MQTT-003 | PASS | SIMULATED | {"valid": false, "errors": ["device_id('stm32_999') 与 Topic 内('stm32_001')不一致，必须丢弃并记录"], "warnings": []} | 0.02 |
| TV-MQTT-004 | PASS | SIMULATED | {"valid": false, "errors": ["schema_version 判定拒绝: 缺失 schema_version（记 schema_mismatch, error）"], "warnings": []} | 0.02 |
| TV-MQTT-005 | PASS | SIMULATED | {"valid": false, "errors": ["schema_version 判定拒绝: 主版本不同: got='2.0' cur='1.0'（记 schema_mismatch, error）"], "warnings":... | 0.03 |
| TV-MQTT-006 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.01 |
| TV-MQTT-007 | PASS | SIMULATED | {"valid": false, "errors": ["message_id 必填且长度必须为 1–64，got 'a0000000b0000000c0000000d0000000e0000000f0000000a0000000b0... | 0.02 |
| TV-MQTT-008 | PASS | SIMULATED | {"cases": [{"case": "{'message_id': ''}", "valid": false}, {"case": "{'message_id': '消息编号-测试'}", "valid": false}]} | 0.05 |
| TV-MQTT-009 | PASS | SIMULATED | {"valid": false, "errors": ["timestamp_utc_ms 必须为 int 或 null（未同步必须为 null）"], "warnings": []} | 0.02 |
| TV-MQTT-010 | PASS | SIMULATED | {"valid": false, "errors": ["gateway_uptime_ms 必填且必须为非负 int（单调毫秒）"], "warnings": []} | 0.01 |
| TV-MQTT-011 | PASS | SIMULATED | {"cases": [{"case": "missing_data", "valid": false}, {"case": "data_array", "valid": false}]} | 0.02 |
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
| TV-MQTT-024 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-MQTT-025 | PASS | SIMULATED | {"valid": true, "errors": [], "warnings": []} | 0.02 |
| TV-MQTT-026 | PASS | SIMULATED | {"policy": "constants-verified"} | 0.0 |
## TV-CMD（依据 MQTT_PROTOCOL.md 1.1.0, UART_PROTOCOL.md 1.1.0, DATA_SCHEMA.md 1.1.0, INTERFACE_CONTRACTS.md 1.1.0, TEST_PLAN.md 1.1.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-CMD-001 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true} | 0.03 |
| TV-CMD-002 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true} | 0.02 |
| TV-CMD-003 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true} | 0.01 |
| TV-CMD-004 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1003, "message": "interval_ms=1999 越界 [2000, 3600000]；V1.0 一律... | 0.02 |
| TV-CMD-005 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1003, "message": "interval_ms=3600001 越界 [2000, 3600000]；V1.0... | 0.02 |
| TV-CMD-006 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1002, "message": "interval_ms 类型错误（got str）", "forward_to_uar... | 0.02 |
| TV-CMD-007 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1002, "message": "缺少参数 interval_ms", "forward_to_uart": false} | 0.01 |
| TV-CMD-008 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1001, "message": "未知命令 'reboot'（白名单外）", "forward_to_uart": fa... | 0.02 |
| TV-CMD-009 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1004, "message": "device_id 'stm32_002' 不匹配本网关 'stm32_001'", ... | 0.01 |
| TV-CMD-010 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1004, "message": "device_id 'stm32_002' 不匹配本网关 'stm32_001'", ... | 0.01 |
| TV-CMD-011 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true} | 0.01 |
| TV-CMD-012 | PASS | SIMULATED | {"accepted": true, "result": "success", "error_code": 0, "message": "accepted", "forward_to_uart": true} | 0.01 |
| TV-CMD-013 | PASS | SIMULATED | {"accepted": false, "result": "rejected", "error_code": 1002, "message": "get_device_info 不接受参数（白名单约束：无）", "forward_t... | 0.01 |
| TV-CMD-014 | PASS | SIMULATED | {"continue_retry": [true, true, false], "timeout_response": {"schema_version": "1.0", "message_id": "m-x", "command_i... | 0.01 |
| TV-CMD-015 | PASS | SIMULATED | {"command_id": "cmd-A", "state": "success", "late_responses": []} | 0.02 |
| TV-CMD-016 | PASS | SIMULATED | {"command_id": "cmd-A", "state": "timeout", "late_responses": [{"result": "success"}]} | 0.01 |
| TV-CMD-017 | PASS | SIMULATED | {"ui_states": ["success", "rejected", "error", "timeout", "pending"]} | 0.01 |
| TV-CMD-018 | PASS | SIMULATED | {"command_id": "cmd-A", "state": "pending", "late_responses": []} | 0.0 |
| TV-CMD-019 | PASS | SIMULATED | {"passthrough": true} | 0.01 |
| TV-CMD-020 | PASS | SIMULATED | {"valid": 7, "invalid": 5} | 0.07 |
## TV-DB（依据 DATABASE_SCHEMA.md 1.1.0, DATA_SCHEMA.md 1.1.0, MQTT_PROTOCOL.md 1.1.0, TEST_PLAN.md 1.1.0）

| ID | 状态 | 模式 | 断言摘要 | 耗时(ms) |
|---|---|---|---|---|
| TV-DB-001 | PASS | SIMULATED | {"user_version": 1, "tables": 6, "indexes": 8} | 15.65 |
| TV-DB-002 | PASS | SIMULATED | {"journal_mode": "wal", "synchronous": 1, "foreign_keys": 1, "busy_timeout": 5000} | 13.42 |
| TV-DB-003 | PASS | SIMULATED | {"user_version_stays": 1, "objects_before": 14} | 13.94 |
| TV-DB-004 | PASS | SIMULATED | {"user_version_stays": 1, "rolled_back": true} | 13.72 |
| TV-DB-005 | PASS | SIMULATED | {"messages": 1, "values": 2, "skips": 1} | 14.55 |
| TV-DB-006 | PASS | SIMULATED | {"devices": 1, "sensors": 1, "last_seen": 1795750005500} | 15.01 |
| TV-DB-007 | PASS | SIMULATED | {"value_sensor_ids": ["sensor_001"], "status_values": ["ok"]} | 13.83 |
| TV-DB-008 | PASS | SIMULATED | {"metric_keys": ["humidity_rh"]} | 14.2 |
| TV-DB-009 | PASS | SIMULATED | {"device_timestamp_utc_ms": null} | 14.79 |
| TV-DB-010 | PASS | SIMULATED | {"atomicity": "rolled_back"} | 14.17 |
| TV-DB-011 | PASS | SIMULATED | {"returned": 1000, "total": 1200} | 219.74 |
| TV-DB-012 | PASS | SIMULATED | {"write_failed_then_recovered": true, "rows_before_full": 14} | 41.04 |
| TV-DB-013 | PASS | SIMULATED | {"states": {"c-ok": "success", "c-rej": "rejected", "c-err": "error", "c-to": "timeout", "c-pend": "pending"}, "enum_... | 14.86 |
| TV-DB-014 | PASS | SIMULATED | {"inserted": 4, "invalid_rejected": true} | 14.07 |

## 解释性约定（已提交 Agent 00 确认，见报告正文 Q 清单）

- `TV-FRAME-006`: version 错帧计入 dropped_frames（待 Agent 00 确认）
- `TV-PAYLOAD-033`: RESPONSE.message 按可选处理（Q3，待确认）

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
