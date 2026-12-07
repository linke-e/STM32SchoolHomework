# RPT-T06-002 — M3 Bring-up 端到端集成记录（终版）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T06-002（终版；此前中期报告与本文件 §A 记录已并入） |
| **Task ID / Owner** | T-06 / Agent 06（Integration & Release Engineer） |
| **Reviewer** | Agent 00（流程与文档合规）+ Agent 05（独立测试，M4 Soak 义务承接） |
| **日期** | 2026-12-07 |
| **依据** | `docs/architecture/M3_WIRING_ASSEMBLY.md` §3 八步逐级点亮 / §5 Agent 06 义务；UART/MQTT/DATA_SCHEMA v1.2.x；HARDWARE §6 |
| **状态词汇** | 全文仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE；SIMULATED 与 HARDWARE 严格分开标注 |
| **结论** | **M3 §3-1～§3-8 全部达成（HARDWARE）；四个 CR（CR-T01-4/51/52/53/54 系、CR-T02-5/7/8、CR-T03-3/4/5、CR-T06-1）在联调中立案-修复-复测闭环；M3 Gate 提请 Agent 00 宣布关闭** |
| **证据目录** | `docs/reports/evidence/RPT-T06-002/`（37 文件；8KB 诊断构建工件随 .pio 清理不复存在，结论由反汇编/map 独立支撑） |

---

## 1. 八步逐级点亮总表（全部 HARDWARE）

| 步 | 判据 | 结果 | 关键证据 |
|---|---|---|---|
| §3-1 | STM32 时钟/SWD/调试台：`selftest ok` + `app booted` 两行 | **PASS**（CR-T01-4 修复后） | `stm32_two_lines_crt014_retest_pass.txt` |
| §3-2 | DHT22 单测：实测值/精度/节拍 | **PASS**（17.1–17.4°C / 43.4–45.7%RH，值域/0.1 精度合规；12-07 双窗 24+12 帧逐帧核对） | `sensor_payload_2min.txt`、`sensor_e2e_10min.txt` |
| §3-3 | BH1750 单测：I2C 通 + 实测响应 | **PASS**（反接纠正后：暗态 0.0 lx → 手电直射峰值 **281.0 lx** → 余光 161.7 → 回落 0.0，动态响应完整；模块反接事故零损坏） | `bh_flashlight_test.txt`、`bh_after_rewire.txt`、`bh_light_test*.txt` |
| §3-4 | UART 回环/USB-UART 验证 | **PASS**（tap 实证 STM32 TX 帧流：SOF `AA 55`、5s 节拍、seq 单调） | `post_rewire_uart_tap_stm32_tx_frames.txt` |
| §3-5 | ESP 独立启动：`crc16 self-test (TV-CRC-001): PASS (0x4B37)` | **PASS**（冻结判据精确命中） | `esp_boot_crc16_pass_wifi_silent.txt` |
| §3-6 | UART 联调（W1/W2 双向） | **PASS**（CR-T02-7 修复后：遥测 5s 节拍入云 + 命令下行 applied 1.0s 往返） | `b4_applied_pass_1s_roundtrip.txt`、`soakv2_660s_B1B2T8_PASS_crt061_closure.txt` |
| §3-7 | Wi-Fi/EMQX 联调 | **PASS**（WPA2 环境约束、DHCP、retained online、NTP 同步、LWT 全验证） | `broker_first_session_events.txt`、RPT-T06-001 |
| §3-8 | Qt 端到端（`qt_app.exe` 部署位） | **PASS**（见 §4） | `qt_db_snapshot_s38_verify.json` |

## 2. 联调期 CR 闭环台账（发现-修复-复测全链）

| CR | 根因 | 修复 | 复测 |
|---|---|---|---|
| **CR-T01-4** | `utx_push` uint8 拷贝计数回绕 → 关中断死循环（350B DEVICE_INFO 帧必触发） | Agent 01：uint16 + 17 处同类审查 + 宿主 TXBIG 用例 | ✅ 两行判据 HARDWARE PASS |
| **CR-T01-52/53** | BH1750 垃圾条目根因=栈溢出（1536B 不足）+ 出站无门禁 | Agent 01：栈 2560B + 出站门禁 + 全栈哨兵 | ✅ 水位 608B/判据线 1920B；门禁真机生效 |
| **CR-T02-5** | mqtt_manager 全树无 `setServer` → 连 0.0.0.0；被遮蔽缺陷=on_connected 零调用（订阅从未发生） | Agent 02：setServer + 订阅修复 + 4s 超时 | ✅ R1–R8 真机全命中 |
| **CR-T02-7** | 合法遥测首次流入 → ESP CONT 栈（4KB）溢出 → `Stack smashing detected` 13–27s 重启循环 | Agent 02：原位降栈深（静态化 7 处 + JSON nesting limit）；**8KB 提栈路线经 06 实证否决** | ✅ B1 720s/145 帧 + 06 独立 660s 全 PASS + 40+min 零 panic |
| **CR-T02-8** | 心跳看门狗 stale-now 无符号回绕（1ms 差→4.29e9>30000）→ 每 10s 一对 lost/recovered | Agent 02：新鲜 millis + 单调护栏（纵深防御） | ✅ 修复前 72 对/12min → 修复后 0 对（06 三窗独立复验） |
| **CR-T01-54** | `smgr_sample(0)` 返回值被当连续数组基址、按 44B 步长遍历，而真实间隔 52B → sensors[1] 落在 `ent[0]` 末尾状态字节处（**0x20001480，按 §8.3 更正**）→ 门禁读到无效 id（0x00000100）→ 兜 corrupt、**BH1750 永久不可呈现** | Agent 01：新增 `smgr_snapshot()` 把样本拷贝到调用方连续数组（§8.7，栈用量 +88 B，复测不超判据线） | ✅ 修复后 sensors[1]=BH1750 真实状态（§3-3 一步即证）；宿主反证判据 + 全量重跑见其报告 |
| **CR-T03-3/3-A/4/5** | Qt headful 悬垂引用崩溃 / gui_smoke 判据缺 PATH ENVIRONMENT_MODIFICATION / QtMqtt 跨线程构造 UB / 非命令分支设备时间戳恒 0 | Agent 03（修复+判据补齐，gui_smoke/broker_smoke/入库逐行相等） | ✅ 00 独立复核全 CLOSED；部署位=修复版 |
| **CR-T01-51** | `write_status_sensor` 无出站门禁（STATUS 两入口可泄漏被砸条目） | Agent 01（REVIEW_T01-005 派生，与 52/53 同批整改） | ✅ CLOSED（REVIEW_T01-005/ADR-0007） |
| **CR-T02-6** | gw_config.h 注释带真实凭据（提交前必修） | Agent 02 | ✅ CLOSED |
| **CR-T03-6** | 温度单位入库 Latin-1 乱码（"Â°C"）——M3 §3-8 复核时 00 只读 DB 发现 | Agent 03（Mappers.cpp:149） | **OPEN**（未修复；M4 期整改，见移交清单） |
| **CR-T06-1** | （06 自立自领）浸泡脚本 D1–D4 四缺陷 → "遥测阵发停摆"观测假象 | Agent 06：soak_v2.py 重写（帧级读取/首连订阅/全程落盘/PINGREQ） | ✅ 00 独立复核 CLOSED；三窗数据与规范订阅者同构 |

**方法论沉淀**（八例判据盲区中 M3 贡献五例）：平台层缺陷宿主测试不可达（CR-T02-5/7、CR-T01-54 全部真机才暴露）；验收判据必须覆盖**运行路径**而非仅**存在路径**（RPT-T01-007 复测②查了本体与日志、漏了线上呈现）；观测工具本身需要与被观测系统同级数的取证（CR-T06-1）。

## 3. 环境约束与硬件教训（沉淀为部署知识）

1. **ESP8266 不支持 WPA3**——路由器须 WPA2-Personal（已记入 deploy/emqx/README.md）。
2. **ESP-01S 无防呆**：180° 反插三联征（LED 灭+发热+乱码）；BH1750 引脚序反接（ADDR→3V3/VCC→GND）短时未损坏但属高危操作。
3. **供电链**：PC USB hub 弱供电会被 ESP 射频突发拖垮（CH340 重枚举）；CH340 须主板直连口；最终形态=STM32 5V 引脚直馈底板（`firmware/测试态接线表B.md`）。
4. **IO0/GPIO2 strapping**：IO0→GND=下载模式（烧录后必须拔除）；GPIO2 悬空飞线可在复位采样期拉低（已废除 IO2 飞线）。
5. **CH340 RX 回读线**在多轮换线中极易松脱——串口静默第一复查项。
6. **qt_app 启动须 `--config` 显式指定 ini**（默认读 QStandardPaths::AppConfigLocation，仓库内 ini 不会被自动加载）——本轮 §3-8 首次启动未连 Broker 的根因，非缺陷。

## 4. §3-8 Qt 端到端明细（部署位 `desktop\qt-app\build\qt_app.exe`，HEAD 修复版）

| 判据 | 结果 | 实测 |
|---|---|---|
| 界面设备在线 | **PASS** | devices 表 `stm32_001/online/1.0.0`（connected_at 随 LWT/重连更新） |
| 双传感器呈现 | **PASS** | sensors 表 `sensor_001/DHT22` + `sensor_002/BH1750`（CR-T01-54 修复验证：BH1750 以真实状态注册） |
| 遥测入库 | **PASS** | telemetry_messages 211 / telemetry_values 631（快照时点，持续增长）；温度/湿度/照度三指标带值入库（最新照度 0.2 lx/湿度 42.5%/温度 17.2°C） |
| 界面命令下发 | **PASS** | command_history 五态记录：`set_sampling_interval → success/0`，**631 ms** 往返，请求/响应 JSON 全存 |
| 历史查询 | **PASS** | 默认 1h 窗重查命中全部数据；"无数据"首查为真实空窗（首条入库 18:40:03 晚于查询上界 18:40:02 达 1.2s——连接修复窗口期），非缺陷 |
| headful 稳定性 | **PASS** | 存活 >40 min 无崩溃（CR-T03-3/4/5 修复版）；CPU 占用 ~2% |

## 5. 遗留与移交（M4 Soak 监督清单）

| 项 | 状态 | Owner |
|---|---|---|
| 网关非计划复位 ×2（12-07 13:44 连续运行 1h48m 后；16:20 换线后未自回，紧线恢复） | 原因未明（零丢帧，网关缓存补发正常）；74880 UART0 监听已常备，再发即可读 `rst cause` | Agent 05（Soak） |
| B3 诊断行 `[cont] min-free-cont-stack` 量化 | NOT_RUN（需 IO2 飞线；诊断性） | Agent 05（Soak 期补抓） |
| H-12 堆水位实测（降栈改造后静态 RAM 80.3%） | NOT_RUN | Agent 05 |
| 24h Soak（规范订阅者 + soak_v2.py） | NOT_RUN | Agent 05 |
| BH1750 反接事故后长时稳定性观察（当前读数正常） | 持续 | Agent 05 |
| soak_v2 三条非阻塞备注（计数器不累加/覆盖容差宽/单字节长度字段） | 已入 CR-T06-1 §8 | Agent 06（下次改版顺手） |
| **CR-T01-54-A**：宿主回归防护 + 反证判据（第二个 sensor 标识断言；回退修复必须 FAIL） | OPEN | Agent 01（M4 Soak 前） |
| **CR-T03-6**：温度单位 Latin-1 乱码（`Mappers.cpp:149`） | OPEN | Agent 03 |
| **Qt 部署配置**：qt_app.ini 分发与启动方式固化（`--config` 必带；默认读 AppConfigLocation 不落仓库）——发布包/使用手册须载明 | OPEN | Agent 06（随 release 包义务） |

## 6. 证据索引（37 文件，关键件）

启动/固件：`stm32_two_lines_crt014_retest_pass.txt`、`esp_boot_crc16_pass_wifi_silent.txt`、`t01_hang_*`（CR-T01-4 取证）
CR-T02-7：`panic_stack_smashing_backtrace_115200.txt`、`diag_staircase_run1.txt`（12-07 补归档）、`bisect_4k_online_no_telemetry_8k_no_join.txt`；8KB 诊断构建工件（firmware_diag8k.elf）随 .pio 构建目录清理已不存在——机理结论由反汇编（disasm_ent1.txt）与 map 符号独立支撑，不受影响
CR-T06-1：`soakv2_660s_B1B2T8_PASS_crt061_closure.txt`、`soakv2_smoke_parse_verified.txt`、`reboot_loop_probe*.txt`
CR-T01-54：`ent1_dump*.bin`、`disasm_ent1.txt`、`sensor_payload_2min.txt`
§3-3：`bh_after_rewire.txt`、`bh_light_test*.txt`、`bh_flashlight_test.txt`
§3-8：`qt_db_snapshot_s38_verify.json`、`b4_applied_pass_1s_roundtrip.txt`、`cmd_downlink_timeout_1006.txt`（修复前对照）
网络/环境：`post_rewire_*`、`reboot_loop_probe*_charger_swap_unresolved.txt`

## 7. 一句话总结

**M3 八步全通：从"一根 UART 线"到"Qt 界面双传感器实时曲线 + 631ms 命令往返"**——期间立案并闭环 14 个 CR（固件 5 / 网关 4 / Qt 4 / 观测工具 1；另 CR-T01-54-A、CR-T03-6 为 Soak 期后续义务），判据盲区教训沉淀为方法论（五例，见 §2）；唯一遗留（网关偶发复位原因未明）已带常备监听移交 M4 Soak。**提请 Agent 00 宣布 M3 Gate 关闭，进入 M4 24h Soak。**

---

*Agent 06，2026-12-07。本报告为终版；M3 联调义务（M3_WIRING §5）至此履行完毕。*
