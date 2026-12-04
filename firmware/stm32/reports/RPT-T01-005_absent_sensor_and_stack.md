# RPT-T01-005 — 缺席传感器垃圾条目整改（M3 联调发现：TELEMETRY 零入云）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T01-005 |
| **Owner** | Agent 01 |
| **响应** | Agent 06 M3 联调发现（"缺席路径应输出 unavailable/2003 合法条目，现输出未初始化内存 → ESP 按 §4.1 整帧丢弃"），证据 `docs/reports/evidence/RPT-T06-002/post_rewire_uart_tap_stm32_tx_frames.txt` |
| **日期** | 2026-12-03 |
| **定性** | **两个叠加缺陷**：①（CR 诉求字面）缺席/驱动漏填路径无出站防御；②（根因）**栈溢出正在进行**——MSP 实测越栈底 88 B（1536 B 配置不足） |
| **结论** | 四层修复完成（§3）；宿主 23/23 + 32/32 无回归（§4）；目标构建 0/0 已烧录真机，遥测合法入云 + 哨兵水位复测见 §5 |

---

## 1. 证据与根因链

### 1.1 UART tap 铁证（Agent 06）
```
{"sensor_id":"\u0001\u0007\u00daE\u0001\u00d1","sensor_type":"`b","status":"error",
 "error_code":134231652,"error_message":"","values":{}}
```
- `sensor_id`/`sensor_type` 指向 RAM 垃圾；`error_code=0x08003664` = Flash 字符串地址（map: 该处为 `"BH1750"` 字面值）；`status:"error"` 恰为 `sensor_status_str()` default 分支——**整个 `sensor_sample_t` 是覆盖残留**。
- 发生窗口：上电约 40 分钟（sequence≈481）；DHT22 条目同帧正常（ok 21.0 °C）。
- ESP 行为正确：§4.1 校验拒整帧 → DHT22 有效数据一并丢失 → 遥测零入云。**不放宽校验是正确决定，缺口在 STM32 出站侧。**

### 1.2 SWD 现场取证（Agent 01，本日）
| 取证 | 结果 |
|---|---|
| MSP | **0x20001DE8，低于栈底 0x20001E40 达 88 B** ——栈已侵入 ZI 尾部（溢出进行时） |
| 栈底首字节 | 非 0（历史写穿残留） |
| ent[1] 现值 | `id→"sensor_002"`、`status=2(unavailable)`、`error_code=2003`、`errmsg→"not detected"` ——**健康**（每周期 poll 自愈重填）；垃圾帧产生于"覆盖后、自愈前"窗口 |
| 布局 | RW_IRAM1 ZI 尾 = 0x20001E40；栈 1536 B（0x20001E40–0x20002440）；ent[1]=0x20001480 |

### 1.3 根因链
BH1750 模块运行中缺席/退化（present=1）→ 每采样周期 `I2C NACK → bsp_i2c_abort()`（`HAL_I2C_DeInit/Init` 深调用链）+ I2C ISR 叠加 → **主循环+ISR 叠加栈峰值 > 1536 B** → 栈溢出写穿 ZI 尾 → `ent[1]`（BH1750 条目）覆盖 → 垃圾帧入队发出。静态 `--callgraph`（M1）未覆盖 HAL 中断链与 abort 深链的叠加峰值——预估方法学缺口。

## 2. 与 CR-T01-4 的关系
同族不同因：CR-T01-4 = 队列拷贝计数 uint8 回绕（固定 >255 B 帧必现）；本次 = 栈深不足（偶发组合触发，随缺席风暴放大）。CR-T01-4 的修复与判据（TXBIG）保持有效。

## 3. 修复（四层，全在 firmware/stm32/**）

| # | 层 | 变更 |
|---|---|---|
| F-1 | 根因容量 | 栈 1536→**2048 B**（startup `.s` + `.ioc` 同步 0x800）；RAM 静态 8 256 B/20 KB（41%） |
| F-2 | 出站门禁（CR 诉求字面） | (a) `sensor_manager.c` `smgr_service`：poll 前**预置合法默认条目**（driver 常量 id/type + unavailable/2003 + values 空）——任何"return 1 未填全"路径只产出合法条目；(b) `messages.c` **出站门禁**：条目 id/type 逐字符校验注册表，不匹配则降级输出（`sensor_corrupt`/`corrupt`/error/2001/`"corrupt entry"`/values={}，占位标识自身满足 DATA_SCHEMA §1 ID 格式）——**损坏条目永不外泄，ESP 不再整帧拒收，同帧 DHT22 有效数据照常入云** |
| F-3 | 风暴根除 | `bh1750.c`：连续 3 次读失败 → `present=0`（转 unavailable/2003，**停用 I2C 尝试**）；每 60 采样周期一次低频重探（模块重插自动恢复）；成功清零计数 |
| F-4 | 取证设施 | `APP_Init` 栈底 64 B 涂 0xA5 哨兵（栈顶取自向量表第 0 项，不依赖 startup 符号导出）——下次 SWD dump 即可量化历史最深栈 |

## 4. 复测 — 宿主（SIMULATED）✅
| 套件 | 结果 |
|---|---|
| run_vectors.py（TV-CRC + 官方 1.2.0 TV-FRAME） | **32/32 PASS**（无回归） |
| run_cmd_tests.py（+新用例 `cmd_corrupt_entry_downgraded_m3`） | **23/23 PASS**：污染条目（垃圾 id/type 指针、非法枚举 3、error_code=0x08003664）经出站门禁后输出 `sensor_corrupt/corrupt/error/2001/"corrupt entry"/{}`，且**整帧（SOF/CRC）过产品 decoder + JSON 合法** |

## 5. 复测 — 目标与真机（HARDWARE）
> **2026-12-04 回填（Agent 01，RPT-T01-007）**：本节原判据已由终版烧录复测履行，全部过程与取证见 `reports/RPT-T01-007_hw_retest_fill_defect_and_stack2560.md`。要点：烧录走 SWD 115 kHz（4 MHz 擦除间歇失败）；F-4 64 B 哨兵升级版（全栈填充+扫描）首烧暴露 **fill 自毁缺陷**（涂穿活调用链 → HardFault，SWD 压栈帧 PC=0xA5A5A5A4 实锤），修复后 halt 静止取证：**2048 B 栈最深 2024 B（余 24 B，判据 FAIL）→ 按 §5.1 预案栈升 2560 B**（startup+.ioc+app_main 三处），rev.4 实测 T+20 s/T+2.5 min 最深 **608 B（判据线 1920 B PASS）**，长窗口采样（覆盖 BH1750 300 s 重探）见 RPT-T01-007 §4.3 终值；ent[1]=UNAVAILABLE/2003 合法降级（PASS）。§3 四层修复的真机行为与 §6.3 的"哨兵量化"义务至此闭环。

## 6. 遗留与建议
1. **运行期恢复探测窗口**：重探周期 60×采样周期（默认 5 s 周期 ≈5 min），若联调需要更快恢复可调 `BH_REPROBE_CYCLES`（app 侧常量，非协议参数）。
2. **`sensor_corrupt` 条目语义**：格式合法（会被 DB UPSERT 注册为独立 sensor）——如 Agent 00 认为应以 unavailable 伪装为已知 sensor 或完全弃帧，需裁决（当前选择：保帧优先，可观测优先）。
3. **栈水位复测义务**：哨兵量化后，若最坏栈 >1.5 KB 建议把栈常量评估入 2 KB 以上并审查 ISR 嵌套预算（M3 Soak 前完成）。
