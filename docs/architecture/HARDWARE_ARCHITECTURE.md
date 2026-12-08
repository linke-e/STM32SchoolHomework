# 硬件架构与接口

> **M3 接线与装配总表**：端到端 pin-to-pin 接线、供电/共地、烧录期差异、实物核对清单见 [M3_WIRING_ASSEMBLY.md](M3_WIRING_ASSEMBLY.md)（2026-12-02 起为接线文档入口；引脚权威 = `firmware/stm32/stm32_iot_node.ioc`）。带图片的接线说明另见 `firmware/运行态接线表.md`、`firmware/测试态接线表A.md`、`firmware/测试态接线表B.md`。

## 1. 组成
STM32F103C8T6、ESP8266 ESP-01S + 转接底板、DHT22、BH1750FVI、ST-Link、USB 转串口模块（CH340）。供电方式按实测确定：ESP 底板由 STM32 开发板的 5V 引脚供电（底板自带的稳压器把 5V 降到 3.3V），3.3V 只供给两个传感器。

## 2. 硬件框图

```mermaid
%%{init: {"theme":"base","themeVariables":{"background":"#000000","primaryColor":"#000000","primaryTextColor":"#ffffff","primaryBorderColor":"#ffffff","lineColor":"#ffffff","secondaryColor":"#000000","secondaryTextColor":"#ffffff","secondaryBorderColor":"#ffffff","tertiaryColor":"#000000","tertiaryTextColor":"#ffffff","tertiaryBorderColor":"#ffffff","clusterBkg":"#000000","clusterBorder":"#ffffff","edgeLabelBackground":"#000000","titleColor":"#ffffff"}}}%%
flowchart TB
    P["5V 供电（经底板稳压器）"] --> ESP["ESP-01S adapter + ESP8266"]
    P3["3.3V"] --> MCU["STM32F103C8T6"]
    P3 --> DHT["DHT22"]
    P3 --> BH["BH1750 module"]
    DHT["DHT22"] -->|"GPIO data"| MCU
    BH["BH1750 module"] <-->|"I2C"| MCU
    MCU <-->|"3.3V UART"| ESP
    ST["ST-Link"] <-->|"SWDIO / SWCLK"| MCU
    G["Common GND"] --- MCU
    G --- ESP
    G --- DHT
    G --- BH
```

## 3. 初始引脚规划

| 功能 | STM32 引脚建议 | 说明 |
|---|---|---|
| ESP UART TX | PA9 / USART1_TX | 接 ESP RX |
| ESP UART RX | PA10 / USART1_RX | 接 ESP TX |
| BH1750 SCL | PB6 / I2C1_SCL | I2C 上拉 |
| BH1750 SDA | PB7 / I2C1_SDA | I2C 上拉 |
| DHT22 DATA | PB0 | GPIO 双向时序，固件已启用内部上拉 |
| 调试串口 TX | PA2（USART2_TX） | 115200，只发送日志，用来观察启动自检结果 |
| ESP RST（可选） | PB1（规划，未实现） | 固件没有配置这个引脚，ESP 的复位由底板负责 |
| SWDIO | PA13 | ST-Link |
| SWCLK | PA14 | ST-Link |

最终以实物板卡、CubeMX 配置和传感器模块为准。

## 4. ESP-01S 电气注意事项
1. ESP8266 I/O 为 3.3V 逻辑；确认转接板后再直连 UART。
2. ESP8266 射频发射有瞬态电流峰值，建议为模块提供稳定 3.3V 电源并预留至少约 500mA 供电能力，模块附近放置去耦电容。
3. 不要默认 STM32 开发板 3.3V LDO 足以给 ESP 供电。
4. 商品图标注的稳压/电平转换能力必须通过实物检查确认；不同底板版本可能不同。
5. 禁止 5V UART TX 直接接 ESP8266 RX。
6. 正常启动时 GPIO0、GPIO2、EN/CH_PD、RST 必须满足启动绑带要求；正常启动通常 GPIO0、GPIO2、EN、RST 为高。下载模式另行处理。
7. 转接板接口针脚顺序依版本而异，按丝印和万用表核对，不能只凭商品图推断。

**实物联调中遇到的问题（2026-12-07）：**

8. ESP-01S 没有防呆结构，可以反向插入 180°，插入后模块发热、指示灯不亮。插入前核对引脚顺序。
9. BH1750 模块的引脚顺序要以模块丝印为准，曾把电源和地接反，纠正后模块仍然正常。
10. USB 转串口模块接在供电不足的 USB 集线器上时，会在 ESP 发射无线信号时反复掉线。要接到电脑主板的 USB 口上，跳线选在 3.3V 一侧。
11. 杜邦线和排针的接触不良会造成串口数据时断时续，表现为网关反复重启或者收不到数据。排查时先检查接线，再怀疑程序。

## 5. 传感器要求
### DHT22
遵守数据手册最小采样间隔；初始按不低于 2 秒设计。驱动实现微秒时序、超时、校验和；失败标记无效，不得用 0 代替。裸传感器需按数据手册上拉 DATA，模块可能已集成。

### BH1750FVI
确认模块供电、I2C 上拉电压、ADDR 地址脚。实现初始化、测量模式、读取、超时和错误状态。测量模式与积分时间配置必须可测试。

## 6. 上电调试顺序
1. STM32 时钟、SWD、UART。
2. DHT22 单独验证。
3. BH1750 I2C 单独验证。
4. UART 回环/USB-UART 验证。
5. ESP-01S 独立供电、启动日志和绑带状态。
6. UART 联调。
7. Wi-Fi 与 EMQX 联调。
