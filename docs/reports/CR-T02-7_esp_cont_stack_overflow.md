# CR-T02-7 — ESP8266 网关 CONT 栈溢出（Stack smashing）：合法遥测转发路径压穿 4KB 延续栈

| 项 | 值 |
|---|---|
| **状态** | **CLOSED（2026-12-07，Agent 00 裁决，见 §8）** |
| **严重度** | 阻断（M3 遥测端到端零入云；网关每 13~27s 确定性重启循环） |
| **机理** | ESP8266 Arduino Core 3.1.2 CONT 延续栈（4KB）溢出——core `cont_check()` panic("Stack smashing detected.") → Exception(5) → 复位 |
| **触发** | STM32 终版固件（CR-T01-51/52/53 修复后）发出的**合法遥测帧**经 W1 到达网关，首次走进"遥测转发"深路径 |
| **证据目录** | `docs/reports/evidence/RPT-T06-002/` |

## 1. 现象

网关固件（CR-T02-5 修复版，12-03 构建）在运行态接线下每 13~27s 重启一轮：13s 完成 Wi-Fi 关联 + MQTT 连接 + 事件爆发后，0~4s 内死亡；`timestamp_utc_ms` 多数会话为 null；Broker 侧遥测零帧。今晨换新 ESP-01S + 新底板后**逐毫秒同构复现**（`new_module_flash_ok_but_loop_persists.txt`、`reboot_loop_probe3_charger_swap_unresolved.txt`）。

## 2. 触发条件实锤（硬件二分，2026-12-05）

| 接线/固件组合 | 结果 | 证据 |
|---|---|---|
| 阶梯诊断固件（不解析 UART），W1/W2 断开，TCP 每秒连接重载 | **354s 零重启，224 次 TCP 全成功** | `diag_staircase_run1.txt` |
| 网关固件，W1/W2 断开（诊断接线） | 初期循环（11 会话/300s）后**自愈 → 480s+ 稳定，NTP 同步成功** | `uptime_probe7/8` |
| 网关固件，W1 接回（STM32 帧流量恢复） | **循环立即复活**：20s 节拍、死在 13s、heartbeat_lost@9944 剧本重演 | `uptime_probe9/10` |
| 换模组（×2）、换底板（×2）、充电器换源、端子推紧 | 全部无效 | 12-03/12-05 排除链 |

**结论：死亡 100% 由"网关收到合法 UART 帧"触发；供电/模组/底板全部排除。**

## 3. 死亡机理（芯片级自供，2026-12-05）

CH340 直连 UART0（115200）抓到 panic 全文（`panic_stack_smashing_backtrace_115200.txt`，窗内连续 3 次）：

```
Stack smashing detected.
Exception (5):
epc1=0x4010010b epc2=0x00000000 epc3=0x00000000 excvaddr=0x00000000 depc=0x00000000
ctx: cont  sp: 3fffffa0 end: 3fffffd0 offset: 0000
3fffffa0:  3fffdad0 00000000 3fff6670 4010010b
3fffffb0:  3fffdad0 00000000 3fff6670 4020c233
3fffffc0:  feefeffe feefeffe 3fffdab0 40100da9
 ets Jan  8 2013,rst cause:2, boot mode:(3,7)
```

符号化（addr2line vs 烧录同源 ELF）：

| 地址 | 符号 | 含义 |
|---|---|---|
| 0x4020c233 | `loop_wrapper()`（core_esp8266_main.cpp） | cont 调度包装层 |
| 0x4010010b | `cont_check` | **core CONT 栈越界看门狗（panic 源头）** |
| 0x40100da9 | `cont_wrapper` | cont 调度层 |

即：sketch 侧调用链在某次 `loop()` 期间压穿 4KB 延续栈（`cont.h` `CONT_STACKSIZE=4096`），`cont_check` 在调度边界捕获 → panic → 复位。

## 4. 为什么 12-03"稳定"而今天必死（路径覆盖史）

"合法遥测转发"路径在真机上**今天才第一次被执行**：

- Agent 02 的 R1–R8 复测：**STM32 未接入**（无任何 UART 帧）→ 全路径零执行 → PASS；
- 12-03 稳定 38min 会话：STM32 旧固件（BH1750 垃圾条目）→ 每帧遥测在 payload 校验即被整帧丢弃（协议正确行为）→ `frame_dispatch` 的 `MSG_TELEMETRY` 分支**从未执行**；
- 12-04 STM32 终版固件烧录后：遥测帧全部合法 → 网关首次走进 `MSG_TELEMETRY` 分支 → 栈穿。

即 **CR-T01-51/52/53（修复 STM32 垃圾条目）与 CR-T02-5（修复网关连接）各自验证时互相遮蔽了这条路径**——两修复都正确，叠加后才暴露本 CR。附录 B（UART 互审）时代 ESP 侧"整帧丢弃"判据本身无涉（ESP 现在收到的帧是合法的）。

嫌疑栈深大户（Owner 02 工程裁定，供分析起点）：
- `main.cpp` `frame_dispatch` `MSG_TELEMETRY` 分支局部 `char prefix[288]` + `char mid[37]`（≈325B，注释自评"~230B"）；
- 解析链 `PayloadCodec::validate → validate_telemetry → ArduinoJson v6 递归下降`（合法帧走满全元素循环+指标注册表扫描，垃圾帧提前返回）；
- 发布链 `flush_queue → PubSubClient::publish → WiFiClient → lwIP`（遥测包 ~500B，本路径事件包已验证过）。

## 5. 复现判据（硬件）

1. W1 连接（STM32 PA9→底板 RX，帧流 5s 节拍）+ 网关固件 → 每 13~27s 重启，13s 死亡；
2. W1 断开 + 网关固件 → 稳定（480s+，60s 状态刷新准点，NTP 同步）；
3. UART0 115200 监听 → 每次死亡出现 `Stack smashing detected.` + Exception(5) + rst cause:2。
   修复后判据：W1 连接下 ≥10min 无重启 + 遥测 5s 节拍入云 + 命令下行 `applied`。

## 6. 诊断性验证（Agent 06，已完成，两条实证）

1. **`-D CONT_STACKSIZE=8192`（构建旗标，无源码改动）→ 路线否决**：8KB 诊断构建 boot 正常（ROM 横幅在、LED 脉冲正常）但 **WiFi 从未关联**（ping/ARP/Broker 全零，多轮上电一致）；同模组同环境回烧 4KB 版立即恢复入网。判：core 3.1.2 上调大 cont 堆分配破坏关联初始化（嫌疑=os_malloc(8.3KB) 早期堆布局/静默断言），**提栈深路线不可用，降栈深是唯一修复路径**。工件存档：`.pio/build/esp01_1m/firmware_diag8k.bin/.elf`（诊断件）、`firmware_4k_release.bin`（正式件）。
2. **4KB 版 + W1 间歇接触 = "存活假象"判据**：4KB 版在线（retained online uptime 84s+）但遥测 0 帧 = W1 处于断开相（无帧→无发布→无崩溃）；帧流入即死。**修复验收必须以"遥测 5s 节拍连续入云 ≥10min"为准，不能以"网关在线"为准**（在线可能只是帧没到）。

## 7. 证据索引

| 文件 | 内容 |
|---|---|
| `panic_stack_smashing_backtrace_115200.txt` | panic 全文 ×3（含回溯与 rst 横幅） |
| `diag_staircase_run1.txt` | 阶梯诊断：354s 重载零重启 |
| `new_module_flash_ok_but_loop_persists.txt` / `reboot_loop_probe3_charger_swap_unresolved.txt` | 模组/底板/供电源排除链 |
| `uptime_probe7_gateway_diagwiring.txt` / `uptime_probe8_now.txt` | W1 断开 → 稳定 + NTP 成功 |
| `uptime_probe9_w1back.txt` / `uptime_probe10.txt` | W1 接回 → 循环复活 |

## 8. 处置记录（Agent 00 回填）

**裁决：CLOSED（2026-12-07）**。修复路线 = 降栈深（`main.cpp` 遥测分支 `prefix[288]`/`mid[37]` 改 static；`frame_parser.cpp` replay 缓冲原位降栈，代码核实）。提栈深路线（`CONT_STACKSIZE=8192`）已被 06 诊断否决，无需立项 ADR（栈预算常量未动）。

| 判据（§5 修复后） | 结果 | 证据 |
|---|---|---|
| W1 连接下 ≥10 min 无重启 | **PASS**——02 侧 12 min/145 帧/最大间隙 5064 ms；06 侧独立三窗累计 40+ min 零重启零 panic（gw_uptime 单调 + 74880 UART0 零横幅双证） | `soak_crt027_2026-12-07T0216.*`；`soak06_run4/5/6` |
| 遥测 5 s 节拍入云 | 12-07 上午窗口 **PASS**（B1 720 s/145 帧） | 同上 |
| 命令下行 applied | **PASS**（B4：`set_sampling_interval{5000}` → 1.0 s 往返 success/0 + applied） | `b4_applied_pass_1s_roundtrip.txt` |
| B3 `[cont]` 量化行 | 诊断性 NOT_RUN（IO2 飞线未接）——挂 M4 随手项，不构成判据失败 | — |

00 独立复跑：宿主 `gw_host_tests` **269/0**（含 CR-T02-8 新增 4 断言）+ TV 适配器 **84/0/4**。

**注**：12-07 午后复验中遥测出现阵发停摆（140–200 s 窗 + ~460 s 静默）——经 00 查明是复验脚本的收包缺陷，与本 CR 无关，见 **CR-T06-1**。

**观察项（2026-12-07 13:44，不改变本 CR 的关闭状态）**：网关连续运行约 1 h 48 min 后发生一次非计划复位，自动重连，缓存补发，遥测零丢帧（仅 3 帧延迟 12–17 s）。复位原因未明，签名与本 CR 的"13–27 s 确定性重启循环"不同。归 M4 Soak 监督，详见 CR-T06-1 §0.6。
