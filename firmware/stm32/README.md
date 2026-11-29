# STM32 Firmware — Agent 01

STM32F103C8T6 采集节点固件：DHT22 + BH1750 采集，UART 帧协议 v1.2 与 ESP8266 网关通信。

## 目录

```
├── stm32_iot_node.ioc      # CubeMX 工程（72 MHz, USART1/2, I2C1, TIM4 µs, EXTI0）
├── Core/                   # CubeMX 生成代码（main.c USER CODE 挂接 APP_Init/APP_Run）
├── Drivers/                # HAL F1 1.8.7 + CMSIS（CubeMX 拷贝）
├── MDK-ARM/                # Keil MDK-ARM V5 工程（AC5，MDK-Lite 32 KB 内，≈25 KB）
├── app/                    # 业务代码（全部所有权在 Agent 01）
│   ├── app_config.h        # 冻结参数单一来源
│   ├── protocol/           # crc16 / frame_decoder / frame_encoder / json_lite /
│   │                       #   utf8_check / payload_writer / messages
│   ├── bsp/                # bsp_uart(RX中断+DMA TX) / bsp_dht(EXTI+TIM4) /
│   │                       #   bsp_i2c / bsp_dbg / uart_link(环形缓冲+§2.3回扫+五计数器)
│   ├── sensors/            # sensor 接口 / dht22 / bh1750 / sensor_manager(非阻塞调度)
│   └── commands/           # 白名单命令处理器（1001/1002/1003/1005，1000 ms 预算）
├── host_tests/             # SIMULATED 测试台（产品 C 源直编 host exe，判据=向量集 1.2.0）
├── logs/                   # 目标机构建日志
└── reports/                # RPT-T01-001 开工确认 / RPT-T01-002 交付 / RPT-T01-003 CR 整改
```

## 构建（Keil MDK 5，本机验证环境）

```
E:\keil5\UV4\UV4.exe -j0 -b MDK-ARM\stm32_iot_node.uvprojx -o build_log.txt
```

最近记录：0 Error / 0 Warning，Code=24220 RO=1020 RW=120 ZI=7624；Flash = 25 360 B ≈ 24.77 KB < 32 KB（MDK-Lite 上限，含 RW 映像）；栈 1536 B（`logs/`）。

重新生成 CubeMX 代码（headless）：`.ioc` 可在 CubeMX GUI 打开，或：

```
E:\STM32CubeMX-6.18.1\jre\bin\java -jar E:\STM32CubeMX-6.18.1\STM32CubeMX.exe -q <script.txt>
# script: config load <ioc> / project toolchain MDK-ARM / project generate / exit
```

注意：重新生成会保留 USER CODE 区（KeepUserCode=true）；BSP 代码（app/bsp/）不受影响。

## 主机侧 SIMULATED 测试（无需板卡）

产品协议源码由 MSVC 直接编译（无硬件桩介入协议路径）：

```
cd host_tests
python -I -B run_vectors.py   --exe harness.exe   # 32 条：TV-CRC + 官方 1.2.0 TV-FRAME 全组（含 021–024 回扫）
python -I -B run_cmd_tests.py --exe harness.exe   # 21 条：命令/消息语义矩阵
```

重建 harness（MSVC）：

```
cl /nologo /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I.. harness.c stub_target.c ^
  ..\app\protocol\crc16.c ..\app\protocol\frame_decoder.c ..\app\protocol\frame_encoder.c ^
  ..\app\protocol\json_lite.c ..\app\protocol\utf8_check.c ..\app\protocol\payload_writer.c ^
  ..\app\protocol\messages.c ..\app\bsp\uart_link.c ..\app\sensors\sensor.c ^
  ..\app\app_tx.c ..\app\commands\command_handler.c /Fe:harness.exe
```

最近结果：32/32 + 21/21 PASS（`RPT_host_vectors.md` / `RPT_host_cmd.md`；向量集 1.2.0，CR-T01-1 已关闭）。

## 烧录（需硬件，NOT_RUN）

ST-Link → SWD（PA13/PA14）；产物 `MDK-ARM/stm32_iot_node/stm32_iot_node.hex`。
上电序列：自检（CRC 验签失败停机）→ DEVICE_INFO → SENSOR_STATUS → 5 s 周期采样；心跳 10 s。
调试台：USART2 PA2 115200 8N1（ASCII 日志）。

## 状态

- M1 实现：完成（SIMULATED 全绿）
- HARDWARE 全部项：**NOT_RUN**（无板卡）
- 模块验收：**NOT ACCEPTED**（待 Agent 00 / Agent 02 / Agent 05 审查）

审查入口：`reports/RPT-T01-002_delivery.md`（含 CR-T01-2 勘误注记）与 `reports/RPT-T01-003_CR_resolution.md`（CR-T01-1/-3 整改）。
