# 构建、烧录与调试

## STM32
1. 安装 Keil MDK 5 和 STM32F1 Device Family Pack。
2. 安装 STM32CubeMX，核对时钟、GPIO、USART、I2C、DMA。
3. 生成 Keil 工程并选择正确芯片/编译器。
4. Clean Build，通过 ST-Link 下载。
5. 串口终端查看日志。
6. 核实 Keil 许可证/编译器限制；不得假定所有 MDK-Lite 版本均可编译完整项目。

## ESP8266
1. 安装 PlatformIO。
2. 核对 platformio.ini 的 ESP-01S 板型和 Flash 参数。
3. Wi-Fi、EMQX 地址和凭据放本地配置，不提交 Git。
4. Build、按 ESP-01S 启动绑带要求进入下载模式并烧录。
5. UART 日志检查 Wi-Fi/MQTT/重连。

## EMQX
- ESP 使用 PC LAN IP，不是 localhost。
- MQTT TCP 开发端口 1883；Dashboard 端口按实际版本核实（常见 18083）。
- 配置专用用户和 Topic ACL。
- 防火墙只开放必要局域网访问。
- 不在公网暴露无认证 MQTT。

## Qt
- 安装与项目匹配的 Qt 6.0 Kit。
- 安装/构建 Qt MQTT。
- 验证 Qt SQL SQLite driver。
- 如使用 Qt Charts，核实单独安装。
- CMake configure/build；在目标环境验证 SQL/platform plugins。

## 调试顺序
STM32 传感器 → UART 模拟器 → ESP Wi-Fi → ESP MQTT/EMQX → MQTTX → Qt 接收/入库 → Qt 命令 → 真实硬件端到端。
