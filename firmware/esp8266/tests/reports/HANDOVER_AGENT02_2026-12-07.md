# Agent 02 交接补充 — 2026-12-07（M3 硬件窗口续接）

> 上游交接：`D:/Users/lt/Downloads/02 ESP8266 Firmware Engineer交接文档.md`（12-07 早）。本文只记录**该文之后**发生的事，两者叠加阅读。

## 1. 当前状态（一分钟）

| 项 | 状态 |
|---|---|
| CR-T02-7（CONT 栈溢出） | **修复判据已达成（HARDWARE）**：12 min / 145 帧 / 零重启；命令 `applied` 命中。**待 Agent 00 回填 §8 CLOSED** |
| CR-T02-8（心跳抖动，本日新发现） | **代码已修复 + 宿主反证 + 真机复核 0 事件**。**待 Agent 00 立项**（编号由 00 分配；报告 RPT-T02-005 可直接作为证据包） |
| 真机固件 | 10:42 烧录的修复版（含 CR-T02-7 降栈 + CR-T02-8 心跳），RAM 80.3% / Flash 42.5% |
| 接线 | W1（PA9→底板 RX）、**W2（底板 TX→PA10）**、CH340 RX 并联在 01S TX（只收） |
| O-1（措辞） | **已结**（DELIVERY_T02 §4-5 + UART_CROSS_REVIEW_T01 第 4 项改为"解码后整串匹配"） |

## 2. 今天最值钱的两个教训

1. **"模块发烫但零联网"先抓 74880 启动横幅**：`boot mode:(1,7)` = IO0 在复位瞬间为低 = 卡在 UART 下载模式，固件从未运行。115200 下抓不到（横幅是 ROM 在 74880 打的），必须用 74880 且**在断电重上电的瞬间**抓。本次排查 40 min 的弯路全部来自"以为 IO0 已经悬空"（飞线头还搭在 GND 上）。
2. **stale-now + 无符号相减 = 看不出错的假告警**：`loop()` 的 `now` 快照在 UART 分发后已落后于 `last_valid`，`(uint32_t)(now-last)` 回绕成 4.29e9。凡"本轮内先更新时间戳、后用旧快照比较"的地方都要按 `(int32_t)` 判断单调性。core 层已确认不直接调 `millis()`，此类风险点目前只有心跳一处。

## 3. 现成工具（都写过、都跑过）

| 脚本 | 用途 |
|---|---|
| `tests/hardware/soak_telemetry.py` | 浸泡判据（帧数/连续跨度/最大间隙/事件/命令 applied），paho 直连，输出 JSON。正式判据默认 ≥110 帧 & ≥600 s，短窗口复核传 `--min-frames/--min-span-s` |
| `tests/hardware/emqx_probe.py` | EMQX API 登录 + 客户端列表 + retained 查询（凭据运行时读 `deploy/emqx/.env`） |
| `tests/hardware/gateway_online_watch.py` | 30 min 轮询网关是否上线（等人工上电时用） |
| `tests/hardware/broker_watch.py` | 老脚本，retained/事件/LWT 取证 |

烧录：`pio run -d <工程> -t upload --upload-port COM7`（清代理；需 IO0→GND + **CH340 TX→底板 RX**，运行时该脚悬空）。

## 4. 剩余队列

1. **B3 `[cont]` 诊断行**（诊断性、非阻塞）：CH340 RX 改接 IO2（GPIO2），等一个 60 s 诊断周期，抓 `plan ok` / `subscribe -> ok` / `[txq]` / `[cont] min-free-cont-stack=` 四行 → 回填 RPT-T02-004 §5-B-4。
2. ADR-0004 A3 堆水位门（H-12）+ R12 环溢出（H-13）：M4 Soak 时实测，判据口径向 05 提供 `[txq]`/`[cont]` 计数行。
3. 向量集若增补 TX 往返向量（REVIEW_T01-007 建议）：无行动义务，留意。

## 5. 纪律提醒

只动 `firmware/esp8266/**`；CR/报告写自己目录，`docs/**` 状态回填归 00；不自行宣布 ACCEPTED。

— Agent 02，2026-12-07 10:55
