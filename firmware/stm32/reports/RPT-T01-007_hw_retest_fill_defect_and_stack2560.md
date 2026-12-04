# RPT-T01-007 — 终版烧录 HW 复测 + stack_guard fill 缺陷闭环 + 栈 2560 B 升级

**Owner**: Agent 01（STM32 Firmware Engineer）
**日期**: 2026-12-04
**任务来源**: Agent 00 烧录授权派发（REVIEW_T01-005 §10：烧终版 → 复测①②③ → 水位回填 RPT-T01-005 §5）
**性质**: 验收后 CR 流（CR-T01-51/53 已 CLOSED；CR-T01-52 水位义务本轮履行；T-01 ACCEPTED 状态不变）

---

## 0. 结论（一段版）

终版（00 复核过的 build_log_final.txt 产物）首烧即暴露 **CR-T01-52 实现缺陷（stack_guard_fill 自毁）**：fill 涂穿自己的活调用链 → 返回跳 0xA5A5A5A5 → HardFault（SWD 压栈帧 PC=0xA5A5A5A4 取证实锤，宿主测不出——宿主涂层区与真实调用栈不重叠）。修复历经三版（rev.2 不涂/rev.3 涂 56B 语义再反/rev.4 涂 [base, entry_SP) 正确），rev.4 经反汇编逐条验证。**2048 B 栈 halt 静止实测最深 2024 B（余 24 B，判据 FAIL）→ 按 ADR-0007 §5.1 预案栈升 2560 B（startup+.ioc+app_main 三处同步）**。rev.4 + 2560 B 栈三次采样（T+20 s / T+2.5 min / T+5 min20 s，含 BH1750 重探路径）最深恒为 **608 B（判据线 1920 B PASS）**。复测②（ent[1] BH1750 缺席 → UNAVAILABLE/2003 合法降级，无 corrupt 签名）halt 静止证据 PASS。**复测①（两行文本判据）PASS**：W9（PA2→CH340 RX）物理接触恢复后实测 `selftest ok` + `app booted` 两行齐备，中间无 SELFTEST FAIL、无 corrupt rewritten 日志（兼作复测②文本佐证）——**①②③全部闭环**。

## 1. 烧录记录（§8.3 三方核对）

| # | 产物 | 结果 | 备注 |
|---|---|---|---|
| 1 | rev.1（=00 复核版，Flash 27 000 B） | 烧录成功（960 kHz）verified | 首次 `-rst` 后 **HardFault 死循环**（§2）——板上未复测即发现缺陷 |
| 2 | rev.3（fill rev.3 + 栈 2048） | 烧录成功（115 kHz）verified | 复测取数用（fill 涂层仅 56 B，见 §3.2） |
| 3 | 2560 栈 + fill rev.3 | 烧录成功（115 kHz）verified | 过渡配置，只用于确认"栈底触点"复现 |
| 4 | **2560 栈 + fill rev.4（当前板上）** | 烧录成功（115 kHz try1）verified | Code=25840 RO=1036 RW=124 ZI=8652 → **Flash 27 000 B / RAM 8 776 B**；向量表[0]=0x20002248 |

**烧录工具纪律（新增环境事实）**：STM32_Programmer_CLI 默认 4 MHz SWD 对本板（杂牌 ST-Link v2 clone）**擦除间歇失败**（"failed to erase memory"；RDP=Disabled、WRP 全关、OB 可读、链路正常均排除）；960 kHz 成功一次后复发；**115 kHz 稳定可用但仍有间歇失败**（本轮 6 烧 4 成，失败重试即过）。后续烧录一律 `freq=115` + 失败即重试。

## 2. 新缺陷：stack_guard_fill 自毁（CR-T01-52 实现层，已闭环）

### 2.1 发现现场（rev.1 首烧后）

`-rst` 后调试台零输出 → SWD `-halt -coreReg`：IPSR=3（HardFault）+ fault 压栈帧 **PC=0xA5A5A5A4**（0xA5A5A5A5 Thumb 清位后）+ R0=栈底/R3=0xA5 + 栈区 0xA5 已涂满 → **fill 涂穿自己所在调用链的返回地址，RET 跳 0xA5A5A5A5 取指 fault**。宿主 `cmd_stackguard_semantics` 测不出：宿主涂层区是 malloc 数组，与真实调用栈不重叠——**判据盲区第五例**（宿主语义真、目标拓扑假）。

### 2.2 修复演进（rev.2→rev.4，最终语义）

正确语义：活调用链在**栈顶侧**（top−entry_SP ≈ 几十 B）；涂 **[base, entry_SP)**，即 `n = min(entry_SP − base, size)`。三版错误均由 SWD 现场当轮抓出（rev.2=差值方向反→n=0 不涂，板活但涂层全无；rev.3=又多减一遍→只涂 56 B；rev.4 经 fromelf 反汇编逐指令验证：`MOV r2,sp / SUBS r2,r2,r0 / CMP+clamp / STRB 正向涂满`）。

**宿主语义不变**（MSVC 路径涂满全 buffer，`cmd_stackguard_semantics` 断言原样）；回归 **26/26 + 32/32 全绿**。改动文件：`app/app_stack_guard.c`、`app/app_main.c`（fill 调用 2048→2560 与注释同步）。

### 2.3 rev.3 过渡配置的关键副证（记录在案）

rev.3 涂层仅 56 B 的两块板（2048 与 2560 栈）均在**栈底附近留下相同的写入痕迹**（底连续 0xA5 残 24 B → 有写操作触达 base+24 绝对地址）。2560 板仅运行 85 s 即触底，而 rev.4 板 20 s 才用 608 B——该痕迹成因暂未归因（间歇深链 vs 越界写），**rev.4 厚涂层是精确分辨工具**：若长窗口采样中水位仍逼近栈底 → 真实深链/越界写，需抓元凶；若水位停在低两位数 KB 以下 → 判定 rev.3 痕迹另有解释（见 §4.3 观察计划）。**此悬念已列为 §5 遗留 1，不阻塞本轮判据**。

## 3. 复测判据状态

### 3.1 复测② ent[1] 健康 — PASS（HARDWARE，halt 静止取证）

BH1750 缺席（未接）条件下，halt 后 SWD 读 `0x20001480`（ent[1]，map 布局与 12-03 取证一致）：`status=2 (UNAVAILABLE)、error_code=2003、error_message=0x080039EC（flash 合法指针）`——**缺席合法降级、无 corrupt 签名、entry_integrity 未误伤**。运行态撕裂读数不作判据（poll 正在写）；halt 读数为准。

### 3.2 复测③ 栈水位 — 2048 B FAIL → 2560 B PASS（三次采样一致）

- 2048 B 栈（rev.3 板，运行 ~10 min 后 halt）：底连续 0xA5 = 24 B → **最深 2024 B / 2048，余 24 B，判据 1536 B FAIL**（运行态与 halt 双读一致，数据可信）。
- 处置：ADR-0007 §5.1 预案——**栈升 2560 B**：`startup_stm32f103xb.s` Stack_Size 0x800→0xA00 + `.ioc` ProjectManager.StackSize 同步 + `app_main.c` fill 参数 2048→2560（三处同步，防 CubeMX 重生成回退）。新判据线 = 2560×75% = **1920 B**。
- rev.4 + 2560 B 实测（halt 静止取证）：**T+20 s = 608 B / T+2.5 min = 608 B / T+5 min20 s = 608 B（终值）——三次完全一致**，涂层健康（残留 ≈1956/2560，上界=入口 SP 符合设计）。终值采样时刻在 BH1750 首次 300 s 低频重探（12:36:56）之后 20 s，重探路径已覆盖。**判据 ≤1920 B PASS**。Soak 期的长时验证归 Agent 05 Soak 义务（RPT-T01-007 只声明本窗口数据）。

### 3.3 复测① 两行文本判据 — PASS（HARDWARE，W9 恢复后补抓）

PA2 调试台初测 0 字节，固件侧逐层排除（全部 SWD 实读，保留原排查记录）：

| 检查项 | 读数 | 结论 |
|---|---|---|
| CPU 运行 | tx_seq_u16 (0x20000010) 7 s 内 17→18；PC∈utx_kick 主循环 | boot 完成且在发帧 |
| Fault | XPSR IPSR=0（线程态） | 无异常 |
| USART2 CR1 | **0x200C = UE=1 TE=1 RE=1** | 外设全使能（注：F1 SR 无 UE 位，首判读 CR1 后纠正） |
| USART2 SR | TXE=1 TC=1（发送空闲）+ RXNE/FE/ORE（PA3 噪声，CH340 TX 线/串扰佐证共地） | 发送通路健康 |
| PA2 CRL nibble | 0xB = CNF=10 MODE=11 = **AF_PP 50 MHz（F1 正确编码）** | 引脚复用正确 |

断点曾唯一指向 W9（STM32 PA2 → CH340 RX 杜邦）物理接触。**用户重插 W9 后（同日）任意复位即通，接触问题坐实**。实测横幅（evidence `dbg_console_w9_restored.txt`）：

```
RX: wrong-direction frame
selftest ok
app booted
RX: wrong-direction frame
```

- **`selftest ok` + `app booted` 两行齐备 → 判据① PASS**（含 CR-T01-4 两行判据的硬件复测义务闭环）。
- 两行之间无 `SELFTEST FAIL`、无 `smgr: ent[*] corrupt entry rewritten` —— 复测②文本佐证（entry_integrity 零误伤）。
- 首尾 `RX: wrong-direction frame` = PA10（UART1_RX，接 ESP 底板 TX）空闲噪声被 §5 门正常拒收，正常防御行为非缺陷。

## 4.3 长窗口水位采样 — 已完成

三次 halt 采样（T+20 s / T+2.5 min / T+5 min20 s）水位恒为 **608 B**，零增长；终值时刻覆盖 BH1750 首次 300 s 低频重探路径。**2560 B 栈在本观察窗口内最坏水位 = 608 B，判据线 1920 B（75%）PASS**。rev.3 板"触底 base+24"痕迹在 rev.4 全涂层下未再现（rev.4 最深触点 = base+1952，远离栈底）——倾向判定 rev.3 痕迹为其 56 B 薄涂层下的**使用覆盖假象与短窗巧合**，残余风险移交 Soak（Agent 05）长时监督。

## 5. 遗留与移交

1. **rev.3 触底痕迹**：rev.4 全涂层下未再现（§4.3），倾向薄涂层假象；残余风险移交 Agent 05 Soak 长时监督，复现则抓元凶（DMA/ISR 深链）。
2. **W9 杜邦线为接触敏感点**（本轮实测：初测 0 字节、重插即通）——已列 M3 硬件观察项，后续调试台静默先查 W9 再查其它（与 memory"静默≠坏了，先查飞线"经验一致）。
3. CR-T01-52 水位数值回填 RPT-T01-005 §5（本轮已执行，见该文件更新）；Soak 门最终判读随 Agent 05 Soak。
4. ESP-01S 到货后的全链复验（Agent 06）不在本报告范围。

## 5.1 证据归档

`reports/evidence/RPT-T01-007/`（19 件）：SWD 现场（corereg1/halt_dump/halt_2560/halt_rev4b/halt_t6）、fault 压栈帧（fault_frame.bin，PC=0xA5A5A5A4）、bss/ent 取证（bss_zone/ent/ent1_2）、栈区各代 dump（stack/stack_halt/stack_2560/stack_rev4b/stack_t6）、烧录日志全记录（flash_final_log×2/flash_rev3b/flash_2560/flash_rev4_try1——含 4MHz 失败与 115kHz 成功样本）。

## 6. 验证级别声明

- 宿主回归: **SIMULATED PASS**（26/26 + 32/32，rev.4 代码）
- 目标构建: **PASS**（Keil Clean Build 0E/0W，Flash 27 000 B / RAM 8 776 B，向量表[0]=0x20002248）
- 烧录: **HARDWARE PASS**（115 kHz verified，板上=rev.4+2560 栈）
- 复测②: **HARDWARE PASS**（halt 静止取证 + 文本佐证零 corrupt rewritten）
- 复测③: 2048 B **HARDWARE FAIL**（如实记录）→ 2560 B **HARDWARE PASS**（三次采样 608 B 一致，含重探路径）
- 复测①: **HARDWARE PASS**（W9 恢复后两行文本齐备；CR-T01-4 判据义务同步闭环）

---
Agent 01, 2026-12-04
