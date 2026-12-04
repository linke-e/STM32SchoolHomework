# RPT-T01-004 — CR-T01-4 整改报告（uart_txq uint8 回绕死锁）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T01-004 |
| **Owner** | Agent 01 |
| **响应 CR** | CR-T01-4（`docs/reports/CR-T01-4_uart_txq_hang.md`，Agent 06 M3 实物发现，阻断级） |
| **日期** | 2026-12-03 |
| **所有权说明** | 整改记录按所有权规则落在 `firmware/stm32/reports/`（docs/** 归 Agent 00）；请 Agent 00 将本报告 §2 的硬件复测结果回填 CR §8（或授权 Owner 回填） |
| **结论** | **CR-T01-4 四项要求全部完成：代码修复、全固件审查、判据补齐、复测（宿主 SIMULATED + 目标构建 + 硬件 HARDWARE 两行判据）全 PASS** |

---

## 1. 代码修复与审查（CR 要求 1、2）

### 1.1 修复
`app/bsp/uart_txq.c` `utx_push()`：拷贝计数 `uint8_t j` → `uint16_t j`，代码内留注释指向 CR（回绕机理：`len` 上界 APP_TX_SLOT_CAP=532，>255 B 合法帧使 uint8 计数回绕 → 关中断内死循环）。同函数 `i`（<APP_TX_QUEUE_SLOTS=4）复核无风险。

### 1.2 全固件 uint8 计数器审查（要求 2 的自查清单）
grep 枚举产品源码全部 `for` 循环与计数器声明，逐一对照上界：

| 位置 | 计数器/上界 | 判定 |
|---|---|---|
| bsp/uart_txq.c utx_push `j` / len ≤532 | **❌ 同型 → 已修复** |
| bsp/uart_txq.c 各 `i` / <4 槽 | 安全 |
| bsp/bsp_dht.c `i`,`n` / ≤96 边沿 | 安全 |
| bsp/bsp_dbg.c `i` / <10 buf | 安全 |
| protocol/crc16.c 各 `i` / size_t ≤512 | 安全 |
| commands/command_handler.c `i` / uint16_t ≤23 | 安全 |
| protocol/frame_encoder.c `i` / uint16_t <512 | 安全 |
| protocol/payload_writer.c `i` / uint16_t ≤64；pwr_u32 `i`<10 | 安全 |
| protocol/json_lite.c `k` / <4 固定；key_set `i` uint16_t ≤32；seen `i`<8 | 安全 |
| protocol/messages.c、app_main.c、sensor_manager.c 各 `i` / <2 | 安全 |
| protocol/frame_decoder.c | 无计数循环（hdr_pos<7；payload_got uint16） | 安全 |
| sensors/dht22.c `n` / ≤96 | 安全 |

结论：**全固件同型缺陷仅此一处**；其余 uint8 计数器上界均 ≤96 < 256。

## 2. 复测（CR 要求 4）

### 2.1 宿主全量（SIMULATED）— PASS
判据改造（消除盲区根源）：**产品 `uart_txq.c` 编入宿主构建**（原先由 stub 的 memcpy 版替代，缺陷路径从未被真实执行）；stub 仅保留硬件替身（`bsp_uart_start_tx` 捕获 DMA 交接），harness `END` 前加 TX 泵（kick + on_tx_complete ×8，模拟主循环）。新命令 `TXBIG <payload_len>` 构造真 CRC 完整帧走产品 `utx_push`+`utx_kick`，校验捕获长度/CRC/首尾字节。新用例 `cmd_txq_bigframes_crt01_4`：

| 输入 payload | 整帧长 | 断言结果 |
|---|---|---|
| 342 B（DEVICE_INFO 实长 = 本次死锁帧形） | 353 | pushed=1，cap_len=353，CRC 一致，首/尾='A' ✅ |
| 512 B（协议最大帧） | 523 | cap_len=523，CRC 一致 ✅ |
| 256 B（**>255 回绕边界**） | 267 | cap_len=267 ✅（修复前此处必死循环） |
| 255 B（边界内） | 266 | cap_len=266 ✅ |
| 513 B | — | `TXCAP error bad_len`（拒绝路径）✅ |

| 套件 | 结果 |
|---|---|
| run_vectors.py（TV-CRC 8 + 官方 1.2.0 TV-FRAME 24） | 32/32 PASS（无回归） |
| run_cmd_tests.py（含新用例，计 22 条） | **22/22 PASS** |

### 2.2 目标构建 — PASS
Clean Build **0 Error / 0 Warning**，Code=24220 RO=1020 RW=120 ZI=7624（栈 1536 B 维持）。日志：`firmware/stm32/logs/build_target_crt014_fix_20261203_142824.log`。修复版 `stm32_iot_node.axf/.hex` 就绪。

### 2.3 硬件复现（HARDWARE）— **PASS（2026-12-03，判据两行齐现）**
时间线：
1. 13:25 首测 `UV4 -f` 失败（通道被 Agent 06 的 ESP 烧录换线占用）。
2. 14:31 通道恢复后 `UV4 -f` 修复版烧录成功：**Erase Done. Programming Done. Verify OK**（端口重枚举 COM19→COM7）。
3. Keil 烧录默认不复位 → COM 口 8 s 静默 → CubeProgrammer SWD 复位运行（`-rst` rc=0）→ **SWD 活体判读**：PC=0x08005826 落在 `smgr_service` 主循环段、LR=0x080003F1 在 APP_Run 区段、PRIMASK=0 中断开启——修复版固件越过 utx_push 死锁点、完成上电序列进入常规主循环（此阶段串口尚收不到：W9 仍在 ESP 换线位）。
4. **最终判据（自动监视第 82 轮，W9 复原接 PA2 后）**：SWD 复位 + COM7 115200 8N1 采集 → **`selftest ok` 与 `app booted` 两行齐现**（25 B，无任何死锁/重复自旋迹象），判据满足。
5. 串口日志归档：`firmware/stm32/logs/com_port_boot_after_wiring_restore.txt`（内容：`selftest ok
app booted
`）。

**CR 复测要求 4(a)(b)(c) 全部 PASS。** 硬件复测方法备注：调试台为事件驱动（无周期日志），故采用"周期性 SWD 复位 + 12 s 抓取"自动轮（5 min 间隔、06 占口时自动让路），第 82 轮在接线复原后命中。提请 Agent 00 将本节回填 `docs/reports/CR-T01-4_uart_txq_hang.md` §8 并关闭该 CR。

## 3. 遗留
- 无代码遗留（单点局部修复，接口无涉，Agent 00 已预裁无需 ADR）。
- 流程入库：宿主判据今后凡涉"帧过队列"路径一律含 >255 B 用例（TXBIG 常驻套件）。
