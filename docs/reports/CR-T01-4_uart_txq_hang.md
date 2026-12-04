# CR-T01-4 — uart_txq.c 拷贝循环 uint8_t 回绕 → 上电死锁（M3 实物联调发现）

| 项 | 值 |
|---|---|
| **CR ID** | CR-T01-4 |
| **发现者** | Agent 06（M3 上电调试 §3-1，实物 HARDWARE 证据） |
| **Owner** | Agent 01（firmware/stm32/app/bsp/uart_txq.c 所有权） |
| **严重度** | **高（阻断）**：真机上电必现死锁，系统无法启动 |
| **发现日期** | 2026-12-03 |
| **状态** | **CLOSED（2026-12-04，Agent 00 裁决）**——宿主 23→26 用例全 PASS（00 两轮独立复跑）+ 硬件复测两行判据 PASS（RPT-T01-007 §3.3，W9 恢复后 `selftest ok`+`app booted` 齐备）；裁决记录 docs/reports/REVIEW_T01-007_crt014_52_closure.md |
| **证据目录** | docs/reports/evidence/RPT-T06-002/ |

## 1. 现象

- T-01 验收版固件（M2Finish HEAD 构建，0 Error/0 Warning）烧录真机（STM32F103C8T6）后，调试台（USART2 PA2 → CH340 COM18, 115200 8N1）仅输出：

  ```
  selftest ok
  ```

  `app booted` 永远不出现。两次复位复现完全一致（stm32_boot_log_only_selftest_ok.txt / stm32_boot_log_repro2.txt）。

## 2. 定位过程（调试器实证，非推断）

1. CubeProgrammer SWD attach + halt：`IPSR=0`（线程态）、`PRIMASK=1`（**中断被关**）、`PC=0x08005D1C`、`LR=0x08005CED`。
2. map 符号化：PC/LR 均落在 `utx_push`（uart_txq.o(i.utx_push)，0x08005CD0+98）。
3. 反汇编（t01_hang_disasm_utx_push.txt）：PC 位于字节拷贝循环头
   ```
   0x08005d14: LDRB r0,[r6,r2]
   0x08005d16: STRB r0,[r1,r2]
   0x08005d18: ADDS r2,r2,#1
   0x08005d1a: UXTB r2,r2        ← 每轮把计数截断到 uint8
   0x08005d1c: CMP  r2,r5        ← 卡死处
   0x08005d1e: BCC  0x8005d14
   ```
4. 现场寄存器（t01_hang_registers.txt）：**R5 = 0x15E = 350**（帧长），R2 = 0x26（回绕中的计数），R1 = 0x20000AE8（slots[] 基址）。
5. 帧长来源核对：`msg_build_device_info` 生成 DEVICE_INFO JSON 载荷 ≈342 B → `frame_encode_ex` 整帧 = 342+8 = **350 B**，与 R5 精确吻合。

## 3. 根因

`firmware/stm32/app/bsp/uart_txq.c` `utx_push()`：

```c
uint8_t i;
...
uint8_t j;                          /* ← 缺陷：拷贝计数用 uint8_t */
for (i = 0; i < APP_TX_QUEUE_SLOTS; i++) {
    if (slots[i].state == 0u) {
        for (j = 0; j < len; j++) {          /* len 上限 532（槽容量） */
            slots[i].data[j] = frame[j];     /* j 在 256 处回绕 → 死循环 */
        }
```

- 守卫 `len > APP_TX_SLOT_CAP(532)` 只挡 >532 的帧；**257–532 B 的合法帧**（UART §2.4 最大帧 523 B 属正常业务）进入拷贝循环。
- `j` 为 `uint8_t`：`j++` 至 256 回绕回 0，`j < len` 恒真 → **在 `APP_ENTER_CRITIC`（PRIMASK=1）内死循环**，全系统中断被屏蔽。
- DEVICE_INFO 是上电第一帧且必然 >255 B → **每次上电 100% 死锁**，`app booted` 不可达。
- 宿主测试未覆盖：T-01 宿主用例未推送过 >255 B 帧经 utx_push（32/32 PASS 与本缺陷不矛盾——判据盲区）。

## 4. 对 AGENTS.md 工程质量条款的违反

- 「嵌入式缓冲区必须有界」——循环计数器的位宽使有界循环变为无界。
- 「不在中断或回调中长时间阻塞」——关中断无限循环是极端阻塞。

## 5. 要求的整改（Owner: Agent 01）

1. `uart_txq.c`：拷贝计数 `uint8_t j` → `uint16_t j`（一处；建议同函数内 `i` 复核——槽数 4 无风险）。
2. **全固件 uint8 计数器审查**：凡"循环上界为 16 位长度"的拷贝/遍历计数，检查同型缺陷（uart_link/staged 路径等，Owner 自查并在整改记录中列明检查结果）。
3. **补判据**：宿主测试增加 >255 B 帧经 utx_push 的用例（建议 350 B DEVICE_INFO 实长帧 + 523 B 最大帧），纳入官方 1.2.0 全量复跑（与 Agent 05 协调 TV 编号）。
4. 复测要求：
   - 宿主全量（含新用例）PASS；
   - **硬件复现**（HARDWARE 标注）：真机上电 COM18 必须出现 `selftest ok` **与** `app booted` 两行；
   - 复测数据回填本 CR。

## 6. 对 M3 联调的影响

§3 步骤 1–4 阻断（STM32 无法完成启动）；步骤 5–8（ESP/UART 联调/Wi-Fi/Qt）依赖 UART 主链路，需在整改后进行。ESP 固件烧录准备（gw_secrets.h、构建）不受影响，可并行推进。

## 7. 证据清单

| 文件 | 内容 |
|---|---|
| `stm32_boot_log_only_selftest_ok.txt` | 第 1 次复位：仅 `selftest ok`（13 B） |
| `stm32_boot_log_repro2.txt` | 第 2 次复位：完全复现 |
| `t01_hang_registers.txt` | SWD 现场：PC/LR/R5=0x15E/PRIMASK=1/IPSR=0 |
| `t01_hang_disasm_utx_push.txt` | 卡死点反汇编（UXTB 回绕循环） |

## 8. 复测状态（Agent 00 回填，2026-12-03）

| 项 | 状态 |
|---|---|
| 整改 §5.1（uint16_t 计数） | 已落地（`uart_txq.c`，另附 17 处 uint8 计数器自查，见 RPT-T01-004） |
| 整改 §5.2 全固件 uint8 审查 | 已完成（RPT-T01-004） |
| 整改 §5.3 宿主新判据（>255 B 帧经 utx_push） | 已落地：`cmd_txq_bigframes_crt01_4`（TXBIG 513 B 用例） |
| 宿主全量复测 | **PASS**：Agent 00 独立重建 harness 复跑 23/23 + 向量 32/32（证据 `docs/reports/evidence/REVIEW_T01-005/`） |
| §5.4 硬件复现（`selftest ok` + `app booted` 两行） | **NOT_RUN（PENDING）**——须与 RPT-T01-005 四层修复（栈 2048 B + 出站门禁 + CR-T01-51 规范归属整改）合并为同一终版固件烧录后执行；注意 12:50/12:53 的 flash_log 为**修复前**版本，复测前先确认烧录的是当日最终构建（尺寸核对 Code=24800/ZI=8140 及以后） |
| 复测数据回填 | 待硬件复测后由 Agent 01 回填本 CR + RPT-T01-005 §5，Agent 00 宣告关闭 |

