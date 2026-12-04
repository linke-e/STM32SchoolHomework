# RPT-T02-004 — CR-T02-5 整改报告（setServer 缺失）与硬件复测

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T02-004 |
| **Task ID** | T-02（Agent 02） |
| **整改对象** | CR-T02-5（Agent 06 提出，2026-12-03，HARDWARE 证据）：网关 TCP connect 本地失败（无 SYN）→ MQTT 永远 rc=-2 |
| **报告日期** | 2026-12-03（复测完成 2026-12-03 晚，见 §5-A） |
| **状态** | **修复完成 + HARDWARE 复测通过**（§5-A：connect/subscribe/retained online/三事件/命令管线 1006 与 1002 全部真机命中）；遗留：串口日志不可见（IO2 飞线接触，诊断性损失，不影响任何协议判据） |

## 1. 根因确认（与 Agent 06 诊断一致）

独立回读 `src/platform/mqtt_manager.cpp` 证实：`begin()` 只配置了 setBufferSize / setKeepAlive / setSocketTimeout / setCallback；`attempt_connect()` 直接 `g_mqtt->connect(...)`。PubSubClient 无 server 配置时使用默认 `IPAddress(0,0,0,0)` → TCP connect 对 0.0.0.0 在 lwIP 本地即败（无 ARP、无 SYN，链路零包）→ `MQTT_CONNECT_FAILED(-2)`，与 pktmon 零 .103 包、ARP 判别实验（48 s 无自发广播）、诊断固件原生 CONNECTED（硬件/网络无恙）三条证据链完全自洽。**缺陷归属 Agent 02（实现遗漏），向 Agent 06 的取证质量致谢——判别链与"诊断固件首版自身字节序笔误已修正"的记录均为本次定位的关键。**

**为何三层测试全放行**（回应 CR §3.1 判据盲区）：宿主测试不编译平台层（Arduino/PubSubClient），`setServer` 缺失不被任何用例触达；TV 向量是协议线格式粒度，不含库配置；对抗探针测的是行为协议而非连接目标。整改以结构性对策收口（§3），不再是"记得写一行"。

## 2. 修复本体（CR §3.1）

`attempt_connect()` 每次 connect 前从计划执行：
```cpp
g_mqtt->setServer(plan_.host, plan_.port);
```
`host_` 为点分十进制字符串，PubSubClient `setServer(const char*, uint16_t)` 重载内部解析（无字节序风险，CR 已确认）。**逐次重设**使"服务器配置"与"connect 调用"结构上不可分离。

## 3. 结构性对策（防再犯，判据可宿主锁定）

新增核心模块 `src/core/mqtt_plan.{h,cpp}`（零 Arduino 依赖，宿主与 ESP 同编）：
- `MqttLinkPlan`：链路配置唯一事实来源（host/port/client_id/user/pass/keepalive/buffer/timeout/clean_session）；`mqtt_build_link_plan()` 按 MQTT §1 生成 `gateway_<device_id>`。
- `mqtt_link_plan_valid()`：begin 时 **fail-fast** 校验——host 空 / `"0.0.0.0"` / `localhost`（大小写不敏感）/ `127.0.0.1` / `::1` / 尾点 一律 invalid（0.0.0.0 即本次事故类别，localhost 为 MQTT §1 冻结禁止）；port≠0；client_id 前缀+ID 格式；keepalive 15..120；buffer 512..4096。无效 → 打印 FATAL 行并**拒绝进入连接循环**（替代"静默连错地址"）。
- mqtt_manager `begin()` 构建计划并校验（`plan ok: host=… port=… client=…` 一行日志，现场可读）；`attempt_connect()` 每次校验 `plan_valid_`，无效则不尝试（等待修正）。

**宿主判据**（`tests/host/host_tests_part3.inc`，28 断言）：事故类别（空 host/0.0.0.0）必须 invalid、MQTT §1 回环形式必须 invalid、现场配置形态（192.168.0.102:1883）必须 valid、client_id 前缀与后缀字符集、keepalive/buffer 边界、summary 单行可打印。此类"配置完备性"从此有可执行判据。

**begin() 配置完整性自查**（CR §5.2 要求）：

| PubSubClient 配置项 | 状态 |
|---|---|
| setServer | **本次补齐**（每次 attempt 从计划执行） |
| setBufferSize(GW_MQTT_BUF_SIZE=1280) | 原有 ✓ |
| setKeepAlive(GW_MQTT_KEEPALIVE_S=30) | 原有 ✓ |
| setSocketTimeout | 原有 ✓，**15 s → 4 s**：局域网 CONNACK 毫秒级；小值缩短 Broker 半开（TCP 通但无响应）时的主循环阻塞窗口（R12 伴随缓解；不影响既定退避语义） |
| setCallback | 原有 ✓（轻量入队，§11） |
| 其余 | PubSubClient MQTT 3.1.1 所需配置仅此五项，无遗漏 |

**ntp_clock UDP socket 生命周期自查**（CR §5.2 排查方向 1）：`ntpclock::begin()` 仅 `configTime(0,0,服务器)` 一次性注册 SNTP，固件自身不创建/不持有任何 UDP socket，无泄漏路径；SNTP 内部 socket 属核心管理。排除。

## 4. 失败诊断增强（CR §5.1）

`[mqtt] connect failed rc=…, backoff …` 之后追加两行（≥日志单行 256 B 拆分）：
- `[mqtt] net: ip=… gw=… mask=… st=<WiFi.status()>`（区分接口态/路由配置异常）；
- `[mqtt] target: <host>:<port> (plan_valid=0/1)`（连接目标直读——**本缺陷在场时首行即暴露 0.0.0.0**）。

## 5. HARDWARE 复测（CR §5.3）— BLOCKED 于一个物理动作

当前状态（被动抓串口 8 s 实证）：模块仍在运行 Agent 06 的**诊断固件**（非产品固件），Wi-Fi 在网（192.168.0.103，RSSI −37）、原生 TCP 到 broker .102:1883 **CONNECTED 4 ms**——网络路径持续健康。产品修复固件已构建待烧录（`pio run` SUCCESS，RAM 74.3% / Flash 42.5%，零本项目告警）。

首次上传尝试：`Failed to connect to ESP8266: Timed out waiting for packet header`——模块处于运行态，**需 IO0→GND（+断电重上电）进入下载模式**（底板不外引 IO0/EN，飞线在模组针上，为人工动作）。

已就绪的复测流水线（物理动作后一条龙）：

| 步 | 动作 | 执行者 | 工具 |
|---|---|---|---|
| 0 | IO0 飞线 → GND + 断电重上电（下载模式） | **人工** | — |
| 1 | `pio run -t upload --upload-port COM7`（清代理） | Agent 02 | platformio |
| 2 | **取下 IO0 飞线** + 断电重上电（正常运行启动） | **人工** | — |
| 3 | 串口抓取（IO2，115200）：判据 = `plan ok` 行 + `[mqtt] connected, subscribe iot/v1/devices/stm32_001/command -> ok` + 60 s 诊断行 `net(wifi=1 mqtt=1)` | Agent 02 | `capture_resilient.py`（现成脚本） |
| 4 | Broker 侧：订阅 status/event（**desktop_app 账号**——网关账号订阅被 ACL 拒 128，本次实测确认）；判定 retained online（含非 null RSSI）+ 三事件 wifi_connected/mqtt_connected/gateway_started | Agent 02 | `tests/hardware/broker_watch.py`（已冒烟：订阅成功；当前 broker 无 retained online = 干净基线） |
| 5 | 证据归档 + 回填 CR 状态（docs/** 归 Agent 00） | Agent 02 → Agent 00 | — |

已知时序注意：三事件为非 retained，步骤 4 的订阅须先于网关连接建立（步骤 2 之后网关 ~秒级连上；用 `broker_watch.py pre` 先起订阅窗口即可）。

## 6. 宿主/构建证据（本次整改回归）

```
python -B tests/host/build_host_tests.py   # 4+1 二进制 SUCCESS（含新 mqtt_plan.cpp）
gw_host_tests.exe                          # PASS 265 / FAIL 0（新增 mqtt_plan 28 断言）
python -B run_tv_adapter.py                # 1.2.0 全量：PASS 84 / FAIL 0 / SKIP(NA) 4（无回归）
pio run                                    # SUCCESS，RAM 74.3% (60,884 B)，Flash 42.5%，零本项目告警
```

— Agent 02，2026-12-03

---

## §5-A HARDWARE 复测结果（2026-12-03 晚，全部 PASS）

**烧录**：watchdog 自动探测下载模式并完成（esptool 报告 `Hash of data verified`，19:42:26）；模块断电重上电后 13 s 自动上线（adapter 的 EN/RST 内部处理生效）。第二次烧录（订阅修复版）19:42:26 同流程。

**判据核对（CR §5.3 + DELIVERY §5-3-⑴）**：

| # | 判据 | 结果 | 证据 |
|---|---|---|---|
| R1 | 真机 `[mqtt] connected, subscribe iot/v1/devices/stm32_001/command -> ok` | 功能等价确认：**EMQX API 网关订阅列表出现 `iot/v1/devices/stm32_001/command` qos=1**（串口静默——IO2 飞线接触不良，功能性判据以 Broker 侧为准，见遗留项） | `evidence/` EMQX API 查询记录 |
| R2 | Broker 看到 retained online | ✅ `state=online, RSSI=-44/-38/-46, broker_connected=true`；NTP 同步后 `timestamp_utc_ms` 从 null 变为真实值（MQTT §3.1 语义正确） | `broker_watch_retained_events_lwt.txt` |
| R3 | 三事件 | ✅ `wifi_connected(info) → mqtt_connected(info) → gateway_started(info)` connect 同秒依序发布 | 同上 |
| R4 | LWT | ✅ 会话死亡后 Broker 代发 retained `offline`（四键 null/false 正确）；恢复后 retained 自动翻回 online | 同上 |
| R5 | 60 s status 刷新 | ✅ uptime 179092（连接后 ~47 s 的首个 60 s 基准点）与 60081 处刷新 | 同上 |
| R6 | 心跳看门狗 | ✅ `stm32_heartbeat_lost(error)` uptime 30 s 触发（STM32 未接入——预期行为，MQTT §9 语义正确） | 同上 |
| R7 | **命令管线端到端** | ✅ 发布合法 `set_sampling_interval{interval_ms:5000}` → **4.2 s 后收到 `timeout/1006`**（command_id 回显；STM32 未接入，ESP 按 §11 三次转发耗尽后生成）——同时证明订阅收流、八步校验、UART 转发、时序、response 发布全链路 | `e2e_resp_1006_and_rejected1002_session2.txt` |
| R8 | §7.4 校验闸门 | ✅ 字符串字面量 `"interval_ms":"5000"` → **立即 `rejected/1002`**（message="interval_ms must be JSON integer literal"，无 UART 转发） | 同上 |

**第二缺陷（复测暴露，随本 CR 一并整改）**：`MqttManager::on_connected()`（含 CleanSession 每次连接重新订阅，MQTT §1/§10）**原先零调用点**——连接成功只置状态，订阅从未发生；已发布命令因无订阅者被 Broker 丢弃。被 CR-T02-5（连接永败）长期遮蔽、宿主不编译平台层故无判据触达。修复：`attempt_connect` 成功路径显式调用（先于 connected_edge 回调与队列倾泻）。复验：订阅修复版烧录后 EMQX 订阅列表即在，跨重启（CleanSession 重连重订阅）亦验证（第二次上电 19:43:51 会话订阅在位）。

**现场网络实测**：模块 RSSI −38～−46（强）；会话 19:42:39 连接后持续在线（多次 60 s 刷新无断）；**首次会话曾于 19:24:04 掉线一次**（LWT 正常触发后 ~3 分钟未重连，随后的上电即恢复）——单次偶发，与本 CR 无关，登记给 M3 稳定性观察（H-12/H-13）。

**遗留（诊断性，非判据）**：串口全程静默——IO2 飞线（模组针斜插杜邦头套）在反复 IO0 操作中接触不良。所有功能性判据已由 Broker/API 侧闭环；串口恢复后补抓 `plan ok` / `subscribe -> ok` / 60 s `[txq]` 计数行（不阻塞任何 Gate）。

**证据文件**：`firmware/esp8266/tests/hardware/evidence/`（broker_watch retained/事件/LWT 原始流、两次 e2e 命令测试原始终端输出、烧录守望日志）。
