# ESP-01S 烧录与运行说明（T-02）

**适用**：`firmware/esp8266`（PlatformIO 工程，board=esp01_1m，1 MB Flash / dout）。
**依据**：BUILD_AND_DEBUG.md、HARDWARE_ARCHITECTURE.md §4、本目录 `ESP8266.jpg`（实物转接底板）。

## 1. 环境准备

1. PlatformIO Core 6.2（本机已装：VSCode PlatformIO IDE 3.3.4，`pio.exe` 在
   `%USERPROFILE%\.platformio\penv\Scripts\`）。
2. 平台与工具链版本**锁定**（风险 R6，不得改动）：
   - `espressif8266 @ 3.2.0`
   - `framework-arduinoespressif8266 @ 3.30102.0`（= ESP8266 Arduino Core **3.1.2**，
     与 SYSTEM_ARCHITECTURE §2 基线一致；platform 3.2.0 默认锁 3.0.2，已在
     platformio.ini 用 `platform_packages` 覆盖）。
3. 网络注意：本机代理（127.0.0.1:7897）不可用时，清空 `HTTP_PROXY/HTTPS_PROXY`
   环境变量后 pio 可直连 registry（2026-11-28 实测）。

## 2. 配置密钥（烧录前必做）

```text
firmware/esp8266/include/
├── gw_secrets.sample.h   ← 模板（入库）
└── gw_secrets.h          ← 复制模板填写（.gitignore，严禁提交）
```

必填项：`GW_WIFI_SSID / GW_WIFI_PASS / GW_MQTT_HOST / GW_MQTT_PORT / GW_MQTT_USER / GW_MQTT_PASS`。
- `GW_MQTT_HOST` 必须是运行 EMQX 的 **PC 局域网 IP**（如 192.168.1.100），
  **禁止** localhost/127.0.0.1（MQTT §1）。
- 账号使用 deploy/emqx 规划的专用业务账号（带 Topic ACL），不是 Dashboard 管理账号。
- 无 `gw_secrets.h` 时工程仍可构建（占位符 + 启动日志提示 `[NO SECRETS - will not connect]`），
  便于无密钥分发与宿主测试，但**不得**以此配置连网。

## 3. 构建

```bash
cd firmware/esp8266
pio run                      # 或 %USERPROFILE%\.platformio\penv\Scripts\pio.exe run
```

2026-11-28 实测结果：**SUCCESS**，RAM 76.5%（62.6 KB / 81.9 KB），Flash 42.2%
（321 KB / 762 KB），零告警。RAM 报告即 R10 内存预算的构建级验证。

## 4. 接线与烧录（UART0 = GPIO1 TX / GPIO3 RX，与 STM32 链路共用）

实物为 ESP-01/01S 转接底板（载 3.3V LDO + 电平转换，见 `ESP8266.jpg`），对外引出
约 5 pin（VCC / GND / TX / RX / RST 或 CH_PD，**以丝印和万用表实测为准**——
HARDWARE_ARCHITECTURE §4.6 明确不得凭商品图推断针脚顺序）。

烧录接线（USB-UART 适配器 3.3V TTL）：

| USB-UART | 转接底板 |
|---|---|
| TX  → | 底板 RX |
| RX  ← | 底板 TX |
| GND --- | GND（共地） |
| 3.3V/5V → | VCC（**按底板 LDO 输入范围**，实物图标注 4.5~3.3V 输入） |

**烧录模式进入**（ESP-01S 启动绑带）：
1. 断开 STM32 与底板 RX/TX 的连接（避免 STM32 TX 干扰下载；上电调试顺序
   HARDWARE_ARCHITECTURE §6 也要求联调期分离）。
2. **GPIO0 接 GND** 后上电/复位 → 进入下载模式。本转接底板照片未引出 GPIO0，
   处理方案（按实物核对后二选一）：
   - a) 若底板带 BOOT/IO0 按键或跳线 → 按住/短接后复位；
   - b) 从 ESP-01S 模组引脚（8 pin 小板，GPIO0 为其中一枚）飞线到 GND——
     仅烧录时需要，正常运行时 GPIO0 必须为高（悬空+模块上拉通常可行，但
     建议接底板 3.3V 上拉）。
3. 正常运行模式：GPIO0/GPIO2/EN(CH_PD)/RST 为高。转接底板通常已内部处理
   EN/RST；**实物核对**。

烧录命令：

```bash
pio run -t upload            # 自动探测串口；或 -p/--upload-port 指定，如 COM5
```

## 5. 诊断日志（GPIO2 / Serial1）

- 固件诊断日志走 **UART1 TX-only（GPIO2）**，115200 8N1——UART0 与 STM32
  帧流共用，固件绝不向 UART0 打印日志（避免污染帧流；开工记录 O6）。
- 观察 GPIO2 日志：USB-UART 适配器 RX 飞线接模块 GPIO2，GND 共地。
- 开发期也可临时用 `pio device monitor` 看 UART0 的启动输出（74880 baud 的
  Boot ROM 信息在 115200 下是乱码噪声，STM32/ESP 双侧解析器按"噪声不计数"
  处理，无害；联调期 UART0 必须接 STM32，勿挂监视器）。
- 每 60 s 输出统计行（命令/网络/队列计数 + UART 五计数器 + 环缓冲溢出）。

## 6. 上电自检与运行验证

上电后 GPIO2 日志应看到：
1. `crc16 self-test (TV-CRC-001): PASS (0x4B37)` —— 失败则固件自锁（fatal）。
2. `setup complete; mqtt=<host>:<port> keepalive=30s`
3. `[mqtt] connected, subscribe iot/v1/devices/<device_id>/command -> ok`
4. EMQX 侧（MQTTX 订阅 `iot/v1/devices/+/status`）应看到 retained `online`；
   事件 Topic 出现 `wifi_connected / mqtt_connected / gateway_started`。
5. LWT 验证：直接断电 ESP → Qt/MQTTX 收到 retained `offline`（status Topic）。

## 7. 与 STM32 联调（M3）

- UART 115200 8N1，3.3V 电平；**禁止 5V TX 直连 ESP RX**（底板带电平转换时
  以实测为准，HARDWARE §4.5）。
- 供电：ESP 射频峰值电流大，转接底板独立供电能力 ≥500 mA（HARDWARE §4.2）；
  不要默认由 STM32 开发板 LDO 供电。
- 联调顺序按 HARDWARE_ARCHITECTURE §6；UART 互审注记见
  `docs/DELIVERY_T02.md` §对 Agent 01 的互审要点。
