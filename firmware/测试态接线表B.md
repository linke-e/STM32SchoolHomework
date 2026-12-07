## 系统接线表B（测试态）

| # | 网络 | 从（源） | 到（目的） | 说明 |
|---|------|----------|------------|------|
| W1 | UART1_TX | STM32 PA9（USART1_TX） | ESP01S 底板 RX | 115200 8N1，3.3V 电平，帧协议 v1.2 |
| W2 | UART1_RX | ESP01S 底板 TX | STM32 PA10（USART1_RX） | 两点直连；3.3V 电平（PC 监视 ESP 回包时才需三点共节点） |
| W3 | ESP01S ⇄ 底板 | ESP01S 全部引脚 | 底板对应插针 | EN 上拉 3.3V；IO0/IO2 运行态悬空或高（拉低＝烧录模式，起不来） |
| W4 | DHT_DATA | DHT22 DATA | STM32 PB0（EXTI0 双边沿） | PB0 内部上拉 ≈40kΩ 可短接用；建议外接 4.7–10kΩ 上拉至 3.3V |
| W5 | I2C_SCL | STM32 PB6 | BH1750 SCL | 100 kHz 标准模式 |
| W6 | I2C_SDA | STM32 PB7 | BH1750 SDA | 上拉 4.7kΩ×2 至 3.3V |
| W7 | BH_ADDR | BH1750 ADDR | GND（或悬空） | 地址 0x23；接 3.3V 变 0x5C，与固件不符 |
| W8 | SWDIO | ST-Link SWDIO | STM32 PA13 | 烧录/调试 |
| W9 | SWCLK | ST-Link SWCLK | STM32 PA14 | 烧录/调试 |
| W10 | DBG_TX | STM32 PA2（USART2_TX） | CH340 RX | 固件日志经 CH340 上 PC；PA2 的 3.3V 高电平满足 CH340 VIH，可直连 |
| W11 | PWR_5V | STM32 5V | ESP01S 底板 VCC（5V 输入端） | 底板自带 AMS1117 LDO，5V 严禁直入裸 ESP01S；STM32 须 USB 供电；USB 源按 ≥500mA 峰值预留 |
| W12 | PWR_3V3 | STM32 3V3 | DHT22 VCC ＋ BH1750 VCC | 3V3 轨仅带 DHT22＋BH1750 |
| W13 | GND | 全部模块（含 CH340） | 公共地 | STM32 / ESP 底板 / CH340 / DHT22 / BH1750 / ST-Link 全共地，星形一点更佳；CH340 只共地、电源独立 |
| W14 | USB-MON | CH340 USB 口 | PC | CH340 由 PC USB 自供电；CH340 TX 悬空（只听不说）；任何时候勿接 ESP 底板 RX（5V 会烧 RX）；跳线选 3.3V 更稳 |
| W15 | HSE | 板载 8MHz 晶振 | PD0-OSC_IN / PD1-OSC_OUT | 8MHz × 9 ＝ 72MHz；板上无晶振则无法运行 |

### 和接线状态A的区别

CH340 RX 接 STM32 PA2 ，与 ESP01S底板 TX断开