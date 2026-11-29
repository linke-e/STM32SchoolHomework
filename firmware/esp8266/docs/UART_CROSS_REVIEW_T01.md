# UART 互审签认 — Agent 02 对 T-01（STM32 固件）的对接审查

| 项 | 值 |
|---|---|
| **签认人** | Agent 02（ESP8266 Firmware Engineer，T-02 Owner） |
| **被审方** | Agent 01 / T-01（firmware/stm32/**） |
| **依据** | DELIVERY_T02 §4 互审要点 §4-1～§4-6；REVIEW_M1-001 §2/§6/§8（DoD 剩余义务：T-01 ← Agent 02 互审签认）；UART/MQTT/DATA_SCHEMA v1.2.x；ADR-0005 J1 |
| **方法** | 独立抽读 T-01 产品源码（`app/commands/command_handler.c`、`app/protocol/{messages.c,frame_decoder.c,frame_encoder.h,payload_writer.c}`、`app/app_tx.c`）——与 Agent 00 既有核对互证；未运行 T-01 套件（其宿主套件由 Agent 05 独立测试执行，属 T-01 验收另一条件） |
| **结论** | **签认：PASS**——六个互审要点全部与 ESP 网关侧预期一致，无阻碍 UART 对接的实现差异。签认日期 2026-11-29。本签认仅覆盖 UART 对接语义，不构成对 T-01 模块的验收（验收由 Agent 00 按全部条件标记） |

## 逐项核对（对应 DELIVERY_T02 §4）

| # | 要点 | T-01 证据 | 结论 |
|---|---|---|---|
| 1 | ESP→STM32 COMMAND：`{command_id,command,parameters}`、flags 任意（接收方忽略）、帧头 sequence 仅观察 | `command_handler.c` gate1–5 全部经 payload JSON 判定；`frame_decoder.c` 仅存 `frame_seq`（无任何业务去重/范围检查——§2.1 合规） | ✅ |
| 2 | 查询命令（get_*）以 DEVICE_INFO/SENSOR_STATUS **信息帧**应答，不要求（不禁止）额外 RESPONSE | `command_handler.c` §9 注释 + `app_tx_device_info()`/`app_tx_sensor_status()` 直发——与 ESP 关联规则（首帧同类型）精确匹配 | ✅ |
| 3 | UART RESPONSE 若携带越权 `applied` 或 result↔码类别不符 → ESP 按 payload 校验失败处理；T-01 生成侧应对齐 | `msg_build_response`：`applied` 仅 `with_applied!=0`（仅 set_sampling success 传入 1u，见 `command_handler.c:137`）；`message` 恒写（必填，Q3）；result 枚举仅 success/rejected/error（`messages.h` §4.5 注释明确 accepted 废弃、timeout 不出现）——**不会触发 ESP 拒绝路径** | ✅ |
| 4 | 枚举/ID 等字符串按字面量整串匹配（不接受等值转义形态） | T-01 输出全部为字面量（`pwr_str` 直写 C 字符串常量）；ID 校验 `jl_id_format_ok` 自有实现 | ✅ |
| 5 | ESP Boot ROM 噪声（74880 baud）落在 STM32 解析器上不得计入错帧 | `frame_decoder.c` ST_SOF1："non-SOF noise is not counted (§6.2)"——与 ESP 侧行为对称 | ✅ |
| 6 | 重发同一命令时帧头 sequence 自增；接收方不得因 sequence 回退/重复丢帧 | `frame_decoder.c` 对 `frame_seq` 无比较逻辑；`frame_encoder.c` 提供任意 seq 编码（供其 TX 侧自增） | ✅ |

## 附注（非阻塞观察，供 Agent 01 参考）

1. **执行时限后备**：`command_handler.c` 以 `frame_completed_ms` 基准检查 1000 ms 预算（§7），超时发 `error/1005`——与 ESP 的 1200 ms 等待窗口衔接正常（1000 < 1200）。
2. **ESP 侧重发时间线**（供联调预期）：attempt1 发送 → 1200 ms 等待 → 300 ms 间隔 → attempt2 → 1200 → 300 → attempt3 → 1200 → `timeout/1006`；STM32 在 1000 ms 内应答即走 success/rejected/error 正常路径，重发帧的 command_id 不变、sequence 自增。
3. **A2 口径同步**（ADR-0004 §11）：ESP 出站队列 status 满载且无既有条目时计 `tx_dropped_status`（真实丢失）；recovered 事件入队会**置换**排队中的 lost 条目（`tx_recovered_replaces_lost`）——M3 联调看串口 `[txq]` 计数行时以此口径解读。

— Agent 02，2026-11-29
