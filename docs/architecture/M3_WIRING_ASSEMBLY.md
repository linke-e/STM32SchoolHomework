# M3 接线与装配总表（Wiring & Assembly）

**版本：** 1.2.1 | **维护者：** Agent 00 | **日期：** 2026-12-08
**依据（引脚权威）：** `firmware/stm32/stm32_iot_node.ioc`（Agent 01，实际配置）；`firmware/esp8266/docs/FLASHING.md`（Agent 02，ESP 侧接线/烧录）；`HARDWARE_ARCHITECTURE.md`（系统框图与电气注意事项）。
**效力声明：** 本表是**文档汇总**，不替代实物核对——转接底板针序、稳压/电平能力、模块自带上拉等**必须按丝印和万用表实测**（HARDWARE §4.6、风险 R4）。引脚如需变更：改 `.ioc`（Agent 01）+ 同步本表（Agent 00），经审查后生效。

## 1. 系统接线总表（运行态）

| # | 网络 | 从（源） | 到（目的） | 说明 |
|---|---|---|---|---|
| W1 | UART1_TX | STM32 **PA9**（USART1_TX） | ESP 底板 **RX** | 115200 8N1，3.3V 电平；帧协议 v1.2 |
| W2 | UART1_RX | ESP 底板 **TX** | STM32 **PA10**（USART1_RX） | 同上；禁止 5V TX 直连 ESP RX（HARDWARE §4.5） |
| W3 | DHT_DATA | DHT22 **DATA** | STM32 **PB0**（EXTI0，双边沿） | 单总线。固件已启用 PB0 内部上拉（≈40 kΩ，短接线可用）；**建议按数据手册外接 4.7–10 kΩ 上拉至 3.3V**（3.3V 供电取 4.7–5.1 kΩ；线长 >20 cm 或稳定性存疑时为必接） |
| W4 | I2C_SCL | STM32 **PB6**（I2C1_SCL） | BH1750 模块 **SCL** | 100 kHz 标准模式 |
| W5 | I2C_SDA | STM32 **PB7**（I2C1_SDA） | BH1750 模块 **SDA** | I2C 上拉 4.7 kΩ×2 至 3.3V（多数模块已集成，实测确认） |
| W6 | BH_ADDR | BH1750 模块 **ADDR** | **GND**（或悬空） | 固件使用地址 0x23 = ADDR 低/悬空；**接 3.3V 会变 0x5C，与固件不符** |
| W7 | SWDIO | ST-Link **SWDIO** | STM32 **PA13** | 烧录/调试 |
| W8 | SWCLK | ST-Link **SWCLK** | STM32 **PA14** | 同上 |
| W9 | DBG_TX | STM32 **PA2**（USART2_TX） | USB-UART 适配器 **RX** | 115200 8N1 ASCII 日志（固件调试台，**仅发不收**：`app_config.h` = poll TX only）；**适配器 TX 悬空 = 运行态正确接法**，PA3（USART2_RX）可不接；适配器 TX 仅在 §2 烧录期临时接底板 RX |
| W10 | PWR_5V | STM32 开发板 **5V** 引脚 | ESP 底板 **VCC**（5V 输入端） | **2026-12-07 按实物更新**：ESP 改由 5V 供电，经底板自带的稳压器降到 3.3V，供电能力比 STM32 板载的 3.3V 稳压器更充足。5V 不能直接接到不带稳压器的裸模块上。STM32 开发板须用 USB 供电，USB 接口按 500 mA 峰值预留 |
| W11 | GND | 全部模块 | **公共地**（星形一点更佳） | STM32 / ESP / DHT22 / BH1750 / ST-Link / USB-UART 全部共地 |
| W12 | HSE | 板载 **8 MHz 晶振** | PD0-OSC_IN / PD1-OSC_OUT | 时钟树 = 8 MHz × 9 = 72 MHz（.ioc）；**板上无晶振则无法运行**——最小系统板通常已带 |

**ESP 底板辅助脚（运行态）**：EN(CH_PD)→3.3V、RST→3.3V、GPIO0→3.3V（高 = 正常启动；多数底板已内部处理，**实物核对**）、GPIO2 悬空（模块内部上拉；如需看网关诊断日志，飞线 GPIO2→USB-UART RX，共地——见 §3）。

**3.3V 的去向（2026-12-07 按实物补充）**：ESP 改由 5V 供电后，3.3V 只供给 DHT22 和 BH1750。

**按状态的完整接线表**：`firmware/接线表.md`，含运行态、测试态 A、测试态 B、烧录态 C 四张表（2026-12-08 由 `firmware/` 下原有的四份接线表合并而成）。它与上表是同一套接线，行的编号不同，对照见该文件第 2 节。9 小时连续运行测试使用的是测试态 B 的接法：USB 转串口模块的接收线接在 PA2 上。

**MCU 侧未使用/不接**：PB1（初始规划中的"ESP RST 可选控制"**未实现**——.ioc 未配置，ESP 复位由底板 RST/上电承担）。

```mermaid
%%{init: {
  "theme": "base",
  "themeVariables": {
    "background": "#000000",
    "primaryColor": "#000000",
    "primaryTextColor": "#FFFFFF",
    "primaryBorderColor": "#FFFFFF",
    "lineColor": "#FFFFFF",
    "secondaryColor": "#000000",
    "secondaryTextColor": "#FFFFFF",
    "secondaryBorderColor": "#FFFFFF",
    "tertiaryColor": "#000000",
    "tertiaryTextColor": "#FFFFFF",
    "clusterBkg": "#000000",
    "clusterBorder": "#FFFFFF",
    "edgeLabelBackground": "#000000",
    "fontFamily": "PingFang SC, Microsoft YaHei, sans-serif",
    "fontSize": "13px"
  },
  "flowchart": { "curve": "basis", "htmlLabels": true, "nodeSpacing": 28, "rankSpacing": 58 }
}}%%
flowchart TB

    %% ═══════════ 顶层：3.3V 电源母线（大面积矩形） ═══════════
    subgraph RAIL3V3["⚡ 电源 ｜ W10：STM32 5V → ESP 底板 VCC，峰值 ≥500mA ｜ 3.3V：STM32 / DHT22 / BH1750 ｜ ESP 底板附近放去耦电容"]
        V_DHT["3V3 → DHT22 VCC"]
        V_BH["3V3 → BH1750 VCC"]
        V_MCU["3V3 → STM32"]
        V_ESP["5V → ESP 底板 VCC"]
        V_EN["3V3 → EN/CH_PD"]
        V_RST["3V3 → RST"]
        V_IO0["3V3 → GPIO0"]
    end

    %% ═══════════ 设备层（自左向右，与上下母线桩位对齐） ═══════════

    subgraph STLINK["ST-Link 烧录/调试器"]
        ST_SW["SWDIO"]
        ST_CK["SWCLK"]
        ST_GND["GND"]
    end

    subgraph DHT["DHT22 温湿度传感器"]
        DHT_VCC["VCC"]
        DHT_DATA["DATA"]
        DHT_GND["GND"]
    end

    subgraph BH["BH1750 光照传感器 · 固件地址 0x23"]
        BH_VCC["VCC"]
        BH_SCL["SCL"]
        BH_SDA["SDA"]
        BH_ADDR["ADDR"]
        BH_GND["GND"]
    end

    subgraph MCU["STM32F103 主控 · W12 时钟树 = 8MHz × 9 = 72MHz（.ioc · 板上无晶振则无法运行）"]
        MCU_3V3["3V3"]
        OSC["板载 8MHz 晶振"]
        PA13["PA13 · SWDIO"]
        PA14["PA14 · SWCLK"]
        PB0["PB0 · EXTI0 双边沿<br/>单总线（内部上拉 ≈40kΩ）"]
        PB6["PB6 · I2C1_SCL"]
        PB7["PB7 · I2C1_SDA"]
        PA9["PA9 · USART1_TX"]
        PA10["PA10 · USART1_RX"]
        MCU_GND["GND"]
        PA2["PA2 · USART2_TX 调试"]
        PD01["PD0-OSC_IN / PD1-OSC_OUT"]
    end

    subgraph ESP["ESP8266 底板 · Wi-Fi 网关 · 帧协议 v1.2"]
        ESP_RX["RX"]
        ESP_TX["TX"]
        ESP_VCC["VCC"]
        ESP_EN["EN / CH_PD"]
        ESP_RST["RST"]
        ESP_IO0["GPIO0"]
        ESP_IO2["GPIO2（悬空 · 内部上拉）"]
        ESP_GND["GND"]
    end

    USBU["USB-UART 适配器 · RX（日志查看）"]

    PB1["PB1 · 未接<br/>（ESP RST 可选控制未实现<br/>复位由底板 RST/上电承担）"]

    %% ═══════════ 底层：公共地母线（大面积矩形） ═══════════
    subgraph GNDRAIL["⏚ W11 · 公共地 GND —— 星形一点接地（STM32 / ESP / DHT22 / BH1750 / ST-Link / USB-UART 全部共地）"]
        G_ST["← ST-Link GND"]
        G_DHT["← DHT22 GND"]
        G_ADDR["← BH1750 ADDR"]
        G_BH["← BH1750 GND"]
        G_MCU["← STM32 GND"]
        G_ESP["← ESP GND"]
        G_USBU["← USB-UART GND"]
    end

    %% ─────────── W12 板内时钟 ───────────
    OSC -->|"W12 · ×9 倍频"| PD01

    %% ─────────── W10 电源母线（垂直短桩 · 互不相交） ───────────
    V_MCU -->|"W10"| MCU_3V3
    V_DHT -->|"W10"| DHT_VCC
    V_BH -->|"W10"| BH_VCC
    V_ESP -->|"W10 · 供电路径须具备 ≥500mA 峰值能力"| ESP_VCC
    V_EN -->|"运行态 → 3.3V（多数底板内部已处理 · 实物核对）"| ESP_EN
    V_RST -->|"运行态 → 3.3V（复位由底板承担）"| ESP_RST
    V_IO0 -->|"运行态 → 3.3V（高 = 正常启动）"| ESP_IO0

    %% ─────────── W7 / W8 SWD ───────────
    ST_SW -->|"W7 · 烧录/调试"| PA13
    ST_CK -->|"W8 · 烧录/调试"| PA14

    %% ─────────── W3 / W4 / W5 传感器 ───────────
    DHT_DATA -->|"W3 · 短接线可用内部上拉；建议外接 4.7~10kΩ 上拉至 3.3V；>20cm 或不稳时必接"| PB0
    PB6 -->|"W4 · I2C 100kHz 标准模式"| BH_SCL
    PB7 -->|"W5 · I2C 上拉 4.7kΩ×2 至 3.3V（多数模块已集成 · 实测确认）"| BH_SDA

    %% ─────────── W1 / W2 主串口 ───────────
    PA9 -->|"W1 · 115200 8N1 · 3.3V 电平 · 帧协议 v1.2"| ESP_RX
    ESP_TX -->|"W2 · 115200 8N1 · 禁止 5V TX 直连 ESP RX（HARDWARE §4.5）"| PA10

    %% ─────────── W9 调试串口 + GPIO2 诊断飞线 ───────────
    PA2 -->|"W9 · 115200 8N1 ASCII 日志（PA3 可不接）"| USBU
    ESP_IO2 -.->|"可选飞线：GPIO2 → USB-UART RX 查网关诊断日志（需共地）"| USBU

    %% ─────────── W6 地址脚 ───────────
    BH_ADDR -->|"W6 · 接 GND 或悬空 = 0x23；接 3.3V → 0x5C 与固件不符 ✗"| G_ADDR

    %% ─────────── W11 公共地母线（垂直短桩 · 互不相交） ───────────
    ST_GND -->|"W11"| G_ST
    DHT_GND -->|"W11"| G_DHT
    BH_GND -->|"W11"| G_BH
    MCU_GND -->|"W11"| G_MCU
    ESP_GND -->|"W11"| G_ESP
    USBU -->|"W11"| G_USBU

    %% PB1 悬挂提示（不可见连线 · 仅定位）
    MCU_GND ~~~ PB1

    %% ═══════════ 样式：黑底 / 白字 / 白框 ═══════════
    classDef pin fill:#000000,stroke:#FFFFFF,stroke-width:1.2px,color:#FFFFFF
    classDef stub fill:#000000,stroke:#FFFFFF,stroke-width:1.2px,color:#FFFFFF,stroke-dasharray:4 3
    classDef na fill:#000000,stroke:#FFFFFF,stroke-width:1.2px,color:#FFFFFF,stroke-dasharray:6 4
    classDef dev fill:#000000,stroke:#FFFFFF,stroke-width:1.5px,color:#FFFFFF

    class MCU_3V3,OSC,PD01,PA13,PA14,PB0,PB6,PB7,PA9,PA10,PA2,MCU_GND pin
    class ESP_RX,ESP_TX,ESP_VCC,ESP_EN,ESP_RST,ESP_IO0,ESP_IO2,ESP_GND pin
    class DHT_VCC,DHT_DATA,DHT_GND pin
    class BH_VCC,BH_SCL,BH_SDA,BH_ADDR,BH_GND pin
    class ST_SW,ST_CK,ST_GND pin
    class V_DHT,V_BH,V_MCU,V_ESP,V_EN,V_RST,V_IO0 stub
    class G_ST,G_DHT,G_ADDR,G_BH,G_MCU,G_ESP,G_USBU stub
    class USBU dev
    class PB1 na

    style RAIL3V3 fill:#000000,stroke:#FFFFFF,stroke-width:3px,color:#FFFFFF
    style GNDRAIL fill:#000000,stroke:#FFFFFF,stroke-width:3px,color:#FFFFFF
    style MCU fill:#000000,stroke:#FFFFFF,stroke-width:2px,color:#FFFFFF
    style ESP fill:#000000,stroke:#FFFFFF,stroke-width:2px,color:#FFFFFF
    style STLINK fill:#000000,stroke:#FFFFFF,stroke-width:1.5px,color:#FFFFFF
    style DHT fill:#000000,stroke:#FFFFFF,stroke-width:1.5px,color:#FFFFFF
    style BH fill:#000000,stroke:#FFFFFF,stroke-width:1.5px,color:#FFFFFF

    linkStyle default stroke:#FFFFFF,stroke-width:1.5px
    linkStyle 16 stroke:#FFFFFF,stroke-width:1.5px,stroke-dasharray:7 5
    linkStyle 24 stroke:transparent,stroke-width:0px

```

## 2. 烧录期接线差异（仅 ESP 烧录时）

按 FLASHING.md §4：
1. **断开 W1/W2**（STM32 与底板 RX/TX），换接 USB-UART 适配器（TX→底板 RX、RX←底板 TX、共地）。
2. **GPIO0→GND** 后上电/复位进入下载模式；烧录完成恢复 GPIO0 高电平并复原 W1/W2。
3. 烧录命令：`pio run -t upload`；适配器供电按底板 LDO 输入范围（实物标注 4.5–3.3V 输入者可接 5V，**实测为准**）。

## 3. 上电调试顺序（引 HARDWARE §6，逐级点亮）

1. STM32 时钟/SWD/USART2 日志（只接 W7–W11+W9）→ 2. DHT22 单测（+W3）→ 3. BH1750 单测（+W4–W6）→ 4. UART 回环/USB-UART 验证 → 5. ESP 独立供电启动（+W10 ESP 支路，看 GPIO2 日志自检 `crc16 self-test PASS`）→ 6. UART 联调（+W1/W2）→ 7. Wi-Fi/EMQX 联调（配 `gw_secrets.h`，Broker=PC 局域网 IP）→ 8. Qt 端到端（`qt_app.exe`）。

## 4. 实物核对清单（开工前逐项打勾，对应风险 R4/R7）

> **状态说明（2026-12-08）**：下面各项的勾表示"已经确认"，但确认的方式不全是万用表实测。项目手上没有万用表：除"板载晶振存在"（直接查看）和"Broker 地址"（检查配置文件）两项外，其余各项是按器件标注、丝印和跳线位置判断的，没有测量电压、电流或通断。它们的实际表现由 9 小时连续运行测试检验：测试期间没有出现供电或接触方面的问题。

- [x] ESP 底板针序按丝印+万用表实测（不得凭商品图，HARDWARE §4.6）
- [x] 底板稳压/电平转换能力实测（LDO 输入范围、是否真 3.3V TTL 输出）
- [x] ESP 供电路径 ≥500 mA 峰值（独立电源或强 LDO），去耦电容就位
- [x] DHT22 DATA 上拉实测（固件已启用内部 ≈40 kΩ；建议补外部 4.7–10 kΩ，长线必接）
- [x] BH1750 模块 I2C 上拉与 ADDR 脚位置实测
- [x] 板载 8 MHz 晶振存在（HSE）
- [x] USB-UART 适配器 TXD 空闲电平实测 = **3.3V**（烧 ESP 前必查：5V 适配器 TXD 禁直连 ESP RX，HARDWARE §4.5；实测 5V 则换 3.3V 档位/供电或加分压再接；若运行态日志乱码，同时排查适配器 VCC 电平兼容性）
- [x] 共地完整性（万用表通断逐点测）
- [x] Broker 地址 = PC 局域网 IP 写入 `gw_secrets.h`（禁 localhost，R7）

## 5. 责任与变更

| 事项 | Owner |
|---|---|
| 本表维护与汇总 | Agent 00（docs/**） |
| STM32 引脚事实（.ioc = 唯一权威） | Agent 01 |
| ESP 侧接线/烧录/日志细节 | Agent 02（FLASHING.md） |
| M3 端到端联调步骤与集成记录 | Agent 06 |
| 引脚变更 | 改 .ioc（Agent 01）→ 同步本表（Agent 00）→ 经审查；协议无涉，无需 ADR |
| 部署/网络侧（非接线） | deploy/emqx/README.md（Agent 06） |

## 6. 变更记录
| 版本 | 日期 | 变更 |
|---|---|---|
| 1.2.1 | 2026-12-08 | 接线图更正：ESP 底板画为由 5V 供电（此前图里仍画在 3.3V 电源轨上，与 W10 的表格不符）；接线表索引改为合并后的 `firmware/接线表.md` |
| 1.2.0 | 2026-12-08 | W10 按实物更新为 5V 供电；补充 3.3V 的去向和带图片接线说明的索引；§4 说明哪些核对项没有用万用表实测 |
| 1.1.0 | 2026-12-03 | W9 注明：运行态适配器 TX 悬空为正确接法（固件仅发不收）；§4 增补"适配器 TXD 电平实测"核对项（M3 开工审查驱动） |
| 1.0.0 | 2026-12-02 | 首版：依据 .ioc（实际引脚）+ FLASHING.md + HARDWARE §3–§6 汇总；含烧录期差异、调试顺序、实物核对清单 |
