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
- **QtMqtt 线程模型约束（CR-T03-4 判决，必须遵守）**：`QMqttClient` **禁止"构造后 `moveToThread` 跨线程使用"**——其内部连接对象是私有值成员而非 QObject child，不随 child 树迁移线程亲和；跨线程使用会导致 socket notifier 违例（未定义行为：连接失败循环/偶发崩溃）。**必须在实际使用它的线程内构造并使用**（本项目的做法：worker 槽内首次调用时延迟构造）。
- QObject 析构线程纪律：工作线程亲和的对象必须在其自身线程析构（`QThread::finished → deleteLater`），不得在主线程直接 `delete`。
- **QtMqtt 订阅对象的生命周期纪律（CR-T03-8 教训，必须遵守）**：QtMqtt 6.11.2 有两个容易踩的行为。① 断开连接时，Qt 只清空内部的"活动订阅表"，**不复位 `QMqttSubscription` 对象的状态**，旧对象仍停留在 `Subscribed`。② `QMqttSubscription` 析构时，如果状态仍是 `Subscribed`，会调用 `unsubscribe()`，而它是**按主题**去取消"当前的活动订阅"，不是按对象。两者叠加的后果是：重连后如果先建立新订阅、再销毁旧订阅对象（包括 `deleteLater` 这种延迟销毁），旧对象在析构时取消的正是刚建立的同名新订阅，程序会显示"已连接"却收不到任何消息。**正确做法**（见 `MqttWorker::onConnected()`）：在新连接的 `connected` 信号处理函数里，先同步销毁上一轮的旧订阅对象，再创建新订阅；断开时不要销毁它们。另外，订阅必须等到 SUBACK 确认（状态变为 `Subscribed`）之后才算完成，不能把"已发出订阅请求"记成"订阅完成"；要有超时检查，超过设定时间没有确认就记录警告并重连重订阅。判据：`tst_resubscribe`（全程不得出现 UNSUBSCRIBE；未收到 SUBACK 时必须告警并恢复）。
- 判据：`gui_smoke`（不可达 Broker，headful 存活 + 干净退出）与 `broker_smoke`（进程内假 Broker，CONNECT/CONNACK/订阅/keepalive 级握手）并存；两者都需要交互桌面会话，无人值守环境应显式跳过而非放宽。
- **禁止用"Debug 可执行文件 + Release Qt DLL"的混配构建做判据或排障依据**（会制造伪告警）；调试须用配套的 Debug Qt Kit。

## 调试顺序
STM32 传感器 → UART 模拟器 → ESP Wi-Fi → ESP MQTT/EMQX → MQTTX → Qt 接收/入库 → Qt 命令 → 真实硬件端到端。
