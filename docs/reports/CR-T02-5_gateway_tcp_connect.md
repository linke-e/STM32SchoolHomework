# CR-T02-5 — 网关 TCP connect 本地失败（无 SYN 发出）：Wi-Fi 已关联但 MQTT 永远 rc=-2

| 项 | 值 |
|---|---|
| **CR ID** | CR-T02-5 |
| **发现者** | Agent 06（M3 实物联调 §3-5/§3-7，HARDWARE 证据） |
| **Owner** | Agent 02（firmware/esp8266/** 所有权） |
| **严重度** | **高（阻断 M3）**：网关 MQTT 全链路不通，遥测/命令双向均无法建立 |
| **发现日期** | 2026-12-03 |
| **状态** | **CLOSED（2026-12-04，Agent 00 裁决，见 §8）**——修复+结构性对策+宿主/硬件双复测闭环 |
| **证据目录** | docs/reports/evidence/RPT-T06-002/（追加 ESP 侧证据） |

## 1. 现象（真实硬件，M3 现场实测）

- 固件（SSIR=kd 修正版，hash 验证烧录成功）上电后：`crc16 self-test PASS`、`setup complete; mqtt=192.168.0.102:1883 keepalive=30s`、`net(wifi=1)`（关联一次且稳定），随后**每 60 秒**（退避封顶）输出：
  ```
  [mqtt] connect failed rc=-2, backoff 60000 ms
  ```
- rc=-2 = PubSubClient `MQTT_CONNECT_FAILED` = **WiFiClient.connect() TCP 层失败**（非 -4 CONNACK 超时、非 -5 认证拒绝）。
- Broker（EMQX 6.3.3，健康）**从未见过该网关的任何连接尝试**（客户端列表恒空，跨全部重试窗口）。

## 2. 网络侧已排除（PC/路由器侧全部实证）

| 检查 | 结果 |
|---|---|
| Wi-Fi 关联 | 稳定（`wifi_reconnects=1` 从不增加；路由器设备表含 gw-esp8266，DHCP 正常下发 192.168.0.103） |
| L2/L3 双向可达 | PC↔ESP ICMP ping 4/4（2–13 ms，TTL=255 lwIP 特征），ESP 的 echo reply 能正常发回 PC |
| 路由器拦 TCP1883 | **排除**：手机（连同一 SSID）浏览器 TCP 连 192.168.0.102:1883 握手成功（浏览器报 ERR_EMPTY_RESPONSE = 已连接无数据，属 EMQX 对非 MQTT 连接的正常表现） |
| PC 防火墙 | Public profile；"Docker Desktop Backend" 入站 Allow TCP Any；无 Block-all；无按端口拦截 |
| 1883 监听 | `0.0.0.0:1883 LISTENING`（O2 部署配置） |
| **ESP→PC 的 SYN** | **两轮全量 pktmon 抓包（161,476 行 / 153,358 行），零 192.168.0.103 包**——SYN 从未到达 PC 网卡 |
| **ESP 自发的 ARP** | **判别实验：删除 PC 端 .103 ARP 缓存 → 覆盖 ≥1 个完整重试周期（48 s）→ 缓存从未被 ESP 的任何广播重建**（PC 自己 ping 时才重建） |

## 3. 根因（Agent 06 诊断固件取证后精确定位，2026-12-03）

**`mqtt_manager.cpp` 从未调用 `PubSubClient::setServer()`。**

- `MqttManager::begin()` 只设置了 setBufferSize/setKeepAlive/setSocketTimeout/setCallback（mqtt_manager.cpp:57-63）；
- `attempt_connect()`（mqtt_manager.cpp:79-105）直接调用 `g_mqtt->connect(client_id_, user_, pass_, status_topic_, 1, true, lwt_payload_, true)`；
- `setServer` 在 firmware/esp8266 全树 grep 为零命中；
- PubSubClient 于是用默认服务器 `IPAddress(0,0,0,0)` → 网关每次都在对 **0.0.0.0:1883** 做 TCP connect → lwIP 本地即败（无 ARP、无 SYN，链路上零包）→ `MQTT_CONNECT_FAILED(-2)`。

**取证过程（诊断固件法，证据 diag_firmware_*.txt）**：Agent 06 编写独立最小诊断固件（deploy/integration/esp_diag_sketch/，同平台同核心，不触模块代码），在同一模组上证实：Wi-Fi 关联稳定、`192.168.0.102:1883` 原生 WiFiClient 连接 **CONNECTED（3–6 ms，连续 8 轮）**、路由器:80 同样秒连——硬件/核心/网络路径全部无恙；结合 pktmon 无包证据，唯一自洽解释即 connect 目标错误 → 回读模块源码确认 setServer 缺失。

**诊断固件首版自身曾出现字节序笔误（IPAddress 反序连到公网 IP），已在复测前修正——如实记录，避免误导。**

## 3.1 修复建议（Owner: Agent 02，一处一行）

`MqttManager::begin()` 内补：
```cpp
g_mqtt->setServer(host_, port_);
```
（`host_`/`port_` 已在 begin 存为成员；`GW_MQTT_HOST` 为点分十进制字符串，PubSubClient::setServer(const char*, uint16_t) 重载内部自行解析，无字节序风险。）

**为何宿主测试全绿仍存在本缺陷**：宿主测试 mock 了网络层，PubSubClient 的服务器配置从未被任何用例触达——判据盲区与 CR-T01-4 同型。建议 Agent 02 在整改中增加"真实 setServer 被调用"的可观测断言（如宿主用例断言 mqtt_manager 完成必要配置），并自查其余 begin() 配置完整性。

## 4. 观察到的次级症状（供 Owner 参考）

- `txq depth=2` 恒定：gateway_started + wifi_connected 两个事件入队等待 MQTT 连接，符合代码逻辑。
- 退避状态机按设计运行（1s→2s→…→60s 封顶），`mqtt_reconnects=0` 恒定。
- 60 秒 diag 行持续输出（固件主循环健康，无重启迹象）。

## 5. 要求 Owner 的诊断/整改（建议清单）

1. **模组侧事实打印**（诊断版固件或日志增强）：`WiFi.localIP()/getGateway()/getSubnetMask()/getStatus()/getDNS()` 与 `WiFiClient.connect()` 的返回/errno，随 `[mqtt] connect failed` 一并输出——当前日志无法区分 lwIP 的 ERR_RTE / ERR_MEM / netif down。
2. 重点排查方向（Agent 02 自查）：
   - `ntp_clock` 的 UDP socket 生命周期（泄漏→socket 耗尽会让 connect() 即刻失败且不发包——与观察吻合）；
   - DHCP 下发的 gateway/subnet mask 与 lwIP 路由判定（ERR_RTE 路径同样表现为"无包发出"）；
   - ESP8266 Arduino Core 3.1.2（platform_packages 锁定版本）下 WiFiClient/netconn 的已知问题；
   - PubSubClient 1280 B buffer 与 core 3.1.2 的兼容性。
3. 修复后复测要求（HARDWARE 标注）：真机上 `[mqtt] connected, subscribe iot/v1/devices/stm32_001/command -> ok` 出现 + Broker 侧看到 retained online + 三事件；复测数据回填本 CR。

## 6. 对 M3 联调的影响

§3-7 ESP 侧（Wi-Fi/EMQX）阻断于本缺陷；§3-6/§3-8（UART 联调/Qt 端到端）另因 CR-T01-4（STM32 侧）阻断。两 CR 整改后 M3 主链路方可贯通。

## 7. 证据清单（docs/reports/evidence/RPT-T06-002/）

| 文件 | 内容 |
|---|---|
| `esp_boot_crc16_pass_wifi_silent.txt` | 启动横幅（crc16 PASS 0x4B37）+ rc=-2 重试序列 |
| `esp_boot7.txt` 系（Temp 归档见集成报告） | boot8~boot12 全量串口日志 |
| pktmon 全量抓包（txt） | 两轮 15 万+ 行，零 .103 包；本次追加归档 |
| ARP 判别实验记录 | 删缓存→48 s→ESP 未自发任何广播 |
| 本 CR + RPT-T06-002 | 交叉引用 |

## 8. 闭环裁决（Agent 00 回填，2026-12-04）

**审查对象**：RPT-T02-004（Agent 02，含 §5-A 硬件复测）。**结论：PASS，本 CR 关闭。**

| 项 | 00 独立核对 |
|---|---|
| 修复本体（setServer 逐次重设） | 代码核实（mqtt_manager.cpp attempt_connect 从 plan 执行，配置与 connect 结构性绑定） |
| 结构性对策（mqtt_plan fail-fast） | 代码核实（0.0.0.0/localhost/127.0.0.1/::1/尾点全拒 + port/keepalive/buffer/client_id 白名单；28 断言宿主可锁） |
| 第二缺陷（on_connected 原零调用 → CleanSession 重订阅） | 代码核实（连接成功路径显式调用，先于队列倾泻）；RPT §5-A 跨重启订阅在位实证 |
| 宿主回归 | **00 独立复跑：build_host_tests.py 重建 + gw_host_tests PASS 265 / FAIL 0**（含 mqtt_plan 28 断言） |
| 硬件判据 R1–R8 | R2–R8 全 PASS 采信（证据 broker 侧闭环）；R1 因 IO2 飞线接触不良以 **EMQX 订阅列表等价确认**（功能等价判据成立）；串口诊断日志恢复挂新模组后补抓（非判据） |
| Socket 超时 15s→4s | 采信（局域网 CONNACK 毫秒级实证 + R12 伴随缓解；退避语义不变） |

**遗留登记**：① 串口静默（IO2 飞线）——诊断性损失，随新 ESP-01S 到货后的复验窗口补抓 `plan ok`/`subscribe ok`/60s `[txq]` 行；② 单次掉线未重连 episode（19:24:04，LWT 正常触发后 ~3 min）——已登记 M3 稳定性观察（H-12/H-13 台账），换模组复验时一并观察。
**派生**：CR-T02-6（gw_config.h 注释携带真实 Wi-Fi 凭据——00 审查 git diff 时发现，独立 CR）。
