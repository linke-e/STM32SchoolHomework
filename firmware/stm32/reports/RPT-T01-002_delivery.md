# RPT-T01-002 — Agent 01 STM32 固件交付报告（T-01，M1）

| 项 | 值 |
|---|---|
| **Task ID** | T-01（Agent 01 — STM32 Firmware Engineer） |
| **Owner** | Agent 01（firmware/stm32/** 唯一所有权） |
| **Dependencies** | T-00（M0 Gate 已过：UART/DATA_SCHEMA/MQTT v1.2 冻结）；T-05a 向量集 1.2.0 **未交付**（R11 窗口期，处置见 §6.3） |
| **输入基线** | UART_PROTOCOL v1.2.0、DATA_SCHEMA v1.2.0、MQTT_PROTOCOL v1.2.0（§8/§11）、INTERFACE_CONTRACTS v1.2.0、AGENT_01_STM32.md、ADR-0001/0002/0003 |
| **开工确认** | RPT-T01-001（O5：v1.2 可实施性核对，PASS，无 ADR） |
| **日期** | 2026-11-28 |
| **结论** | **实现全量完成；目标机构建 PASS（0 错误 0 警告，25.24 KB < 32 KB，R2 PASS）；主机 SIMULATED 测试 53/53 PASS（含 Agent 05 向量集 1.0.0 全量 28 条 + v1.2 回扫补充 4 条 + 命令/消息套件 21 条）。HARDWARE 全部 NOT_RUN（无板卡）。模块验收状态：NOT ACCEPTED（待 Agent 00 审查 + Agent 02 互审 + Agent 05 独立测试）** |

---

## 1. 交付物清单（修改/新建文件）

```
firmware/stm32/
├── stm32_iot_node.ioc            # CubeMX 工程（手工编写，经 6.18.1 实测键名校准）
├── .gitignore                    # MDK 构建产物、host obj/exe
├── Core/                         # CubeMX 生成（main.c 含 USER CODE 挂接 APP_Init/APP_Run）
├── Drivers/                      # CubeMX 拷贝的 HAL F1 1.8.7 + CMSIS
├── MDK-ARM/
│   ├── stm32_iot_node.uvprojx    # Keil 工程（修正生成器路径缺陷 + 新增 App 组 21 源文件）
│   ├── stm32_iot_node.uvoptx
│   └── startup_stm32f103xb.s
├── app/
│   ├── app_config.h              # 冻结参数单一来源（baud/缓冲/周期/范围/ID/错误码）
│   ├── app_port.h                # 可移植临界区接缝（目标=PRIMASK 存取；主机=no-op）
│   ├── app_main.c/.h             # 上电序列 §7：自检→传输→探测→DEVICE_INFO→SENSOR_STATUS→采样
│   ├── app_tx.c/.h               # 有界 payload 构建 + 帧编码 + TXQ 入队；帧头 sequence 自增
│   ├── selftest.c/.h             # 启动门：TV-CRC-001 验签（失败停机）
│   ├── protocol/
│   │   ├── crc16.c/.h            # CRC-16/MODBUS 查表+逐位双实现 + 启动自检（TV-CRC-001/002/003/004/007）
│   │   ├── frame_decoder.c/.h    # 增量状态机：§6.1 校验顺序、§2.3 重同步信号、字节间超时（严格 >100 ms）
│   │   ├── frame_encoder.c/.h    # 帧构建：LE、CRC LSB-first、范围 [FROZEN] 512/523
│   │   ├── uart_link（bsp/）      # RX 环形缓冲（1024 B，drop-newest）+ 读游标回退实现 §2.3 回扫 + 五计数器归因
│   │   ├── json_lite.c/.h        # 有界 JSON 读取器：整数字面量强制、UTF-8、键集精确匹配、ID 正则（整串匹配）
│   │   ├── utf8_check.c/.h       # 严格 UTF-8（拒绝超长/代理/越界）
│   │   ├── payload_writer.c/.h   # 有界 JSON 写入器：溢出 sticky、截断帧绝不发送（§5）
│   │   └── messages.c/.h         # 五类消息构建（TELEMETRY/DEVICE_INFO/HEARTBEAT/RESPONSE/SENSOR_STATUS）
│   ├── commands/
│   │   └── command_handler.c/.h  # 白名单 3 命令、键集精确、1001/1002/1003、1000 ms 预算背板（1005）、缺 command_id 丢弃计数
│   ├── sensors/
│   │   ├── sensor.c/.h           # 统一驱动接口 + 状态语义（ok/error/unavailable ⇔ 2003）
│   │   ├── dht22.c/.h            # EXTI+TIM4 边沿时序、≥2000 ms 最小间隔、校验和、注册表范围强制（2002）
│   │   ├── bh1750.c/.h           # I2C 连续 H-分辨率模式、NACK/超时处理、范围强制（2002）
│   │   └── sensor_manager.c/.h   # 非阻塞采样调度：周期状态机、截止时间、uint32 业务 sequence、状态变化回调
│   └── bsp/
│       ├── bsp_uart.c/.h         # USART1 每字节 RX 中断（极短 ISR，R9 缓解）+ DMA1_CH4 TX + IRQ 强符号
│       ├── bsp_dht.c/.h          # EXTI0 ISR 仅时间戳（µs 级）、TIM4 1 MHz 时基、84 边沿解码
│       ├── bsp_i2c.c/.h          # I2C1 中断收发、NACK/超时恢复
│       ├── bsp_dbg.c/.h          # USART2 调试台（可编译开关）、HAL tick 时间源
│       └── bsp_handles.h         # 外设句柄 extern（CoupleFile=false 时 CubeMX 不生成）
├── host_tests/                   # SIMULATED 测试台（MSVC 主机构建，产品 C 源直接编译）
│   ├── harness.c / stub_target.c # 字节级向量台 + CMDJSON 命令注入 + TX 捕获
│   ├── run_vectors.py            # 32 条：TV-CRC 全组 + TV-FRAME 全组(001–020) + v1.2 回扫补充(021e–024e)
│   ├── run_cmd_tests.py          # 21 条：命令/消息全语义矩阵
│   ├── v12_frame_supplement.json # v1.2 补充向量（依据 REVIEW_T05-001 §6，向 1.2.0 过渡）
│   ├── RPT_host_vectors.md       # 运行输出（total=32 PASS=32 FAIL=0）
│   └── RPT_host_cmd.md           # 运行输出（total=21 PASS=21 FAIL=0）
├── logs/
│   └── build_target_20261128_150046.log  # 最终 Clean Build 记录
└── reports/
    ├── RPT-T01-001_O5_v12_implementability.md
    └── RPT-T01-002_delivery.md   # 本报告
```

## 2. 实现说明（对照任务书 Scope 10 项）

| # | Scope | 实现 | 验证 |
|---|---|---|---|
| 1 | Keil 工程 + CubeMX 配置 | .ioc（72 MHz HSE×9、USART1/2、I2C1、TIM4 µs、EXTI0 双边沿、SWD）；headless 生成 MDK-ARM V5 工程 | 目标机 Clean Build PASS；`.ioc` 键名经探针逐一实测校准（§5.1） |
| 2 | DHT22 时序/超时/校验/最小间隔 | EXTI 双边沿 + TIM4 µs 时间戳（ISR 仅存时间戳，解码在主循环）；20 ms 起始低电平；84 边沿解码 + 校验和；≥2000 ms 间隔强制；超时/无应答 → error/2001 | SIMULATED 语义边界由消息套件覆盖；时序项 HARDWARE NOT_RUN |
| 3 | BH1750 I2C/测量模式/错误 | 连续 H-分辨率模式（0x10，0x23@ADDR 低）；上电+复位+模式写；2 字节中断读；NACK→2001、超时→总线恢复；范围外→2002 | 同上；I2C 波形 HARDWARE NOT_RUN |
| 4 | 驱动接口 + Manager | `sensor_driver_t` 函数表（init/kick/poll/force_timeout）；Manager 周期状态机 + 截止时间（500 ms）+ 状态变化回调 | 命令套件经 smgr 桩全语义验证 |
| 5 | 非阻塞调度 | 主循环 poll 模型：kick（非阻塞启动）→ poll（完成/未完成）→ force_timeout；无任何阻塞等待 | 代码结构 + 套件 |
| 6 | UART DMA/中断收发 + 有界缓冲 | RX：每字节中断入 1024 B 环（drop-newest）；TX：4×532 B 槽队列 → DMA1_CH4 normal 模式；溢出事件计数（§6.2 恢复周期归因） | TV-FRAME-016 环模型等效向量 PASS |
| 7 | 帧编解码 + CRC | §2 帧格式、§2.2 CRC（表+逐位双实现，TV-CRC-001 验签 0x4B37 启动强制自检）；§2.3 重同步：读游标回退到 SOF+2、单调前进保证有界迭代 | TV-CRC 8/8、TV-FRAME 001–020 全组 + 021e–024e 全组 |
| 8 | 五类消息 | messages.c 构建器 + §4 各表约束（status≠ok → values={}；RESPONSE.message 必填 1..128 ASCII；applied 仅 set success；HEARTBEAT.stats 全五键；SENSOR_STATUS 无 values） | 命令/消息套件逐字段断言 |
| 9 | 采样周期命令 | 白名单 3 命令；键集精确（多/少键均 1002）；2000–3600000 端点含；整数字面量强制（`"5000"`/`5000.0`/`5e3`/`true` → 1002）；成功 → applied.interval_ms | 套件 cmd_bounds_* / cmd_intliteral_* |
| 10 | 错误计数与诊断 | 五计数器 uint32 回绕；§6.2 归因（一帧一首因）；HEARTBEAT.stats 上报接收侧内部计数 | TV-FRAME-017 组合流 + tx_heartbeat_stats |

## 3. 公共接口（跨模块契约面）

- **UART 线侧**：完全符合 UART_PROTOCOL v1.2 §2–§5（frozen）。无自造扩展。
- **对 Agent 02 的对接假设**：ESP→STM32 仅 COMMAND (0x10)；STM32→ESP 五类；查询命令以**首帧同类型消息**应答（§9），RESPONSE 仅对 set_sampling_interval；重发同 command_id 重新执行（幂等）。
- **错误码**：0/1001/1002/1003/1005（RESPONSE）、2001/2002/2003（sensor），全部来自 DATA_SCHEMA §5 注册表，无未注册码。
- **capabilities**：2000/3600000/5000（frozen，V1.0 不变）。

## 4. 构建命令及结果

| 项 | 值 |
|---|---|
| 工具链 | Keil MDK-ARM Lite 5.24（armcc AC5.06，MDK-Lite 许可证）+ STM32CubeMX 6.18.1 + STM32CubeFW F1 1.8.7 |
| 命令 | `UV4.exe -j0 -b stm32_iot_node.uvprojx -o build_log.txt`（Clean） |
| 结果 | **0 Error(s), 0 Warning(s)**；Program Size: **Code=24220 RO-data=1020 RW-data=120 ZI-data=7112** |
| **R2（MDK-Lite 32 KB 上限）** | Flash = 24220+1020 = **25 240 B ≈ 24.65 KB < 32 KB，PASS**（余量 ≈ 21.6%）；RAM 静态 7 232 B / 20 KB |
| 日志 | logs/build_target_20261128_150046.log |
| 烧录 | 产物 `MDK-ARM/stm32_iot_node/stm32_iot_node.axf/.hex` 就绪；ST-Link 烧录步骤见 BUILD_AND_DEBUG.md。**未执行（无板卡）→ NOT_RUN** |

## 5. 测试命令及结果（全部 SIMULATED）

### 5.1 主机测试台
- 产品 C 源（crc16/frame_decoder/frame_encoder/json_lite/utf8_check/payload_writer/messages/uart_link/app_tx/command_handler）由 MSVC 19.52 直接编译为 `harness.exe`；仅时间源/传感器桩/临界区为替身。**测试对象与目标机为同一份协议实现源码。**
- `python -I -B run_vectors.py --exe harness.exe` → **total=32 PASS=32 FAIL=0**（RPT_host_vectors.md）
- `python -I -B run_cmd_tests.py --exe harness.exe` → **total=21 PASS=21 FAIL=0**（RPT_host_cmd.md）

### 5.2 覆盖明细与状态词汇
| 组 | 条数 | 结果 | 说明 |
|---|---|---|---|
| TV-CRC-001…008（Agent 05 向量集 1.0.0） | 8 | **PASS** | 001 验签 C 实现 0x4B37 + 启动自检；005 计算范围（+SOF/+CRC 反证）；007 双实现互验；008 523 B 满载 |
| TV-FRAME-001…020（同上） | 20 | **PASS** | REVIEW_T05-001 §6 确认 v1.2 下期望不变（011 仅注释）；016 按产品归因差异如实记录（见 §6.2） |
| TV-FRAME-021e…024e（本地补充） | 4 | **PASS** | §2.3 回扫语义（假 SOF×1/×2、overrun 模拟、洪泛+超时恢复）；期望取自 REVIEW_T05-001 §6（024 馈入段 length_errors=37，与参考 ~37 一致） |
| 命令/消息套件 | 21 | **PASS** | 成功/越界端点×4/整数字面量×4/白名单+键集×5/坏 command_id×5/坏 payload×2/查询×2/重复执行×1/message 必填×1/uint32 回绕往返×1 |
| HARDWARE 全部项（TEST_PLAN v1.2，含 R9 overrun 注入实测、传感器实测、24h） | — | **NOT_RUN** | 无板卡；不冒充 |

### 5.3 测试发现并已修复的产品缺陷（测试有效性证据）
| # | 缺陷 | 影响 | 修复 |
|---|---|---|---|
| F1 | `FRAME_MIN_LEN` 误定义 13（实际 11）→ 帧总长虚增 2、CRC 范围错误包含 SOF | TX 侧所有帧非法（帧层向量未覆盖 TX 路径，端到端往返抓到） | 宏改为 11；回归全绿 |
| F2 | whole-frame 拒绝（version/unknown_type）后解码器未复位状态 | 后继帧 CRC 假失败并被错误回扫（TV-FRAME-017 暴露） | 拒绝分支显式 `fdec_reset` |
| F3 | 回扫原点固定 → 孤立超长帧重扫同一 LENGTH_ERROR 无限循环风险 | 违反 §2.3「有界迭代」 | 回扫后原点前移（单调游标） |
| F4 | `record_event` 容量形参 uint8 截断 | 事件上报容量为 0（仅测试台可观测） | 形参加宽 uint16 |

## 6. 未解决问题与风险

### 6.1 遗留 NOT_RUN（全部 HARDWARE）
1. 传感器实测（DHT22 时序波形 / BH1750 NACK）；
2. UART 链路互通与 R9 overrun 注入恢复（对应 TV-FRAME-023e 的真机验证）；
3. 24 h 稳定运行；
4. 烧录与上电序列实机观察。

### 6.2 如实声明的实现决定（不构成协议偏离）
| # | 决定 | 依据 |
|---|---|---|
| D-1 | 收到「注册但方向错误」类型（如 ESP 误发 TELEMETRY）计 `dropped_frames`（不按 unknown_type） | §6.2 语义；RPT-T01-001 D-1 |
| D-2 | 重复 JSON 键取首个 | §5 明文不作规定 |
| D-3 | 采样周期不持久化，重启回默认 5000 ms | 协议无持久化要求 |
| D-4 | TV-FRAME-016 的 `buffer_overflow` 断言差异：Agent 05 模型在传输环上计 0，产品按 §6.2 在接收环上计溢出**事件**=1；套件按产品语义断言并留注释 | §6.2 原文；待向量集 1.2.0 复核时由 Agent 00/05 裁定归因口径 |
| D-5 | DMA 初始化、USART1/I2C1/EXTI0 NVIC 使能、IRQ Handler 强符号在 BSP 代码完成；.ioc 承担时钟/引脚/核心外设 | CubeMX headless 对 F1 DMA 请求表键的导入缺陷（多轮探针实测，见 §5.1）；无功能影响 |
| D-6 | `bsp_dbg_now()` 用 HAL tick 作全应用时间源（命令预算/超时/调度）；SysTick 1 ms | — |

### 6.3 向量集 1.2.0（R11）窗口义务
- 现跑向量集为 1.0.0 + 本地 v1.2 补充（021e–024e）。**向量集 1.2.0 经 Agent 00 复核 ACCEPTED 后，Agent 01 义务：全量复跑并提交补充报告**；差异（若有）按「先判文档/判据缺陷还是实现缺陷」处理。
- 024e 洪泛馈入段的 length_errors 参考值 ~37 与实现值 37 一致（参考值不作硬断言）。

---

## 勘误注记（2026-11-28，REVIEW_M1-001 CR-T01-2；本节为追加注记，上文保留原样）

1. **§4 Flash 口径更正**：原报告算式漏加 RW 映像。正确算式 = Code 24220 + RO-data 1020 + **RW-data 120**（RW 映像占用 Flash）= **25 360 B ≈ 24.77 KB < 32 KB**。结论不变（R2 PASS），余量 ≈22.6%。
2. **D-4 已关闭**：ADR-0005 J1 裁定「双方均无缺陷」——产品按 §6.2 折算正确，向量断言为模型视图，runner 映射为 sanctioned。
3. 后续整改见 **RPT-T01-003**（CR-T01-1 runner 适配 1.2.0 全量复跑、CR-T01-3 栈上调 1536 B、宿主构建补 `/utf-8`）。

### 6.4 风险
| 风险 | 等级 | 缓解 |
|---|---|---|
| R9 DHT22×UART 共存：方案（EXTI+TIM4）已实现，最长临界区 = EXTI ISR 数 µs；但**实机 overrun 注入未做** | 中 | HARDWARE 首测项 |
| AC5 (armcc) 较老，无 C99 部分特性使用限制（已验证全量编译通过） | 低 | — |
| 杀软隔离 host_tests 下新编译 exe（cmd_test.exe 被隔离两次） | 低 | 测试入口统一为 harness.exe（未被隔离）；新 exe 输出到仓库外 stage 目录运行 |

## 7. Definition of Done 自评

| 项 | 状态 |
|---|---|
| 实现符合任务范围和接口 | 达成（SIMULATED 范围内全绿；协议无偏离） |
| 构建/测试有真实记录 | 达成（日志与 RPT 文件齐备，命令可复跑） |
| 文档同步 | 达成（README 更新、报告归档） |
| 通过指定 Reviewer | **未达成——NOT ACCEPTED**：待 Agent 00（架构/协议符合性）+ Agent 02（UART 互审）+ Agent 05（独立测试，向量集 1.2.0 复跑义务保留） |
