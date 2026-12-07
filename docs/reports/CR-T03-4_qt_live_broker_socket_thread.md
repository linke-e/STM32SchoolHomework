# CR-T03-4 — Qt 桌面端无法与活 Broker 保持 MQTT 连接（15s 断开循环 + QSocketNotifier 跨线程违例 = UB，偶发崩溃）

| 项 | 值 |
|---|---|
| **CR ID** | CR-T03-4 |
| **发现者** | 用户实测（2026-12-04 深夜，Administrator 账户裸跑日志）+ Agent 00 三探针定性 |
| **Owner** | **Agent 03**（infrastructure/mqtt：MqttService/MqttWorker 线程与 socket 生命周期） |
| **严重度** | **高（阻断 M3 §3-8）**：即使凭据正确，Qt 端也无法建立/保持真实 Broker 连接；并伴随 UB（偶发进程崩溃，用户侧已实测闪退） |
| **发现日期** | 2026-12-04 |
| **状态** | **CLOSED（2026-12-07，Agent 00 复核，见 §7）**——根因定论 + 修复 + 判据落地；§5 判据 1 的活 EMQX 分支由 00 补测 PASS |
| **证据目录** | `docs/reports/evidence/CR-T03-4/` |

## 1. 现象

- **EMQX live + 正确凭据**（desktop_app）：Qt 客户端从不触发 onConnected（日志无"Broker 已连接，订阅完成"），每轮 connect 后 **15 s** 打"Broker 连接断开"→ 重连 → 循环（探针 B/A 双路径一致）。
- 每轮 connect 周期伴随 **`QSocketNotifier: Socket notifiers cannot be enabled or disabled from another thread`**（每周期一条，与连接动作强相关）。
- **UB 崩溃偶发**：用户（Administrator 桌面会话）同代码裸跑**窗口 10–16 s 闪退**；Agent 00 同代码三探针（A=裸跑复刻/B=凭据/C=全新库迁移）**均不崩**（40s 存活）——崩溃与否取决于时序/会话环境，正是跨线程未定义行为特征。CR-T03-3 修复版（六页值成员）已排除旧根因（旧崩点在 1.6–2.6 s、与 Broker 无关；本缺陷需要**真实 socket 生命周期**才触发）。
- 关停路径另有同族告警（`killTimer`/`~QObject Timers cannot be stopped from another thread`，已在上轮登记为观察项——与本缺陷同根：**MqttService 线程边界纪律**）。

## 2. EMQX 排除（判决性实验）

Agent 00 原始 socket MQTT 3.1.1 握手（绕开 Qt 客户端，`raw_mqtt_probe.py` 归档）：

| 用例 | 结果 |
|---|---|
| 匿名 | **CONNACK rc=5（not authorized），即时** |
| desktop_app 正确凭据 | **CONNACK rc=0（accepted），即时** |
| 错误密码 | CONNACK rc=4，即时 |

1883 监听 = `com.docker.backend.exe`（PID 29828，Docker 端口转发）正常。**Broker/转发无辜；15 s 延迟与连接失败全部发生在 Qt 客户端侧。**

## 3. 00 已排除的假设

| 假设 | 探针 | 结果 |
|---|---|---|
| CR-T03-3 旧根因残留（页面悬垂） | 修复版验证（8s/12s/40s 存活） | 排除（旧崩 1.6–2.6s 与 Broker 无关） |
| 全新库迁移路径 | 探针 C（重置 E:/data 运行库） | 不复现（ALIVE@40s） |
| 账户/APPDATA 差异 | 探针 A（APPDATA 指向空目录=用户裸跑条件） | 不复现崩溃（但 QSocketNotifier 告警与 15s 循环**逐字复现**） |
| 凭据问题 | 探针 B + raw probe | 排除（凭据正确仍连不上） |

## 4. 交给 Owner 03 的定位起点（线索，非结论）

1. **嫌疑域**：QMqttClient/socket 的线程亲和。已知架构：`MqttWorker`（含 m_client/双定时器）在**主线程构造** → `moveToThread`；`startConnect` 经 queued 在工作线程执行。告警指向**某处从非 socket 所属线程 enable/disable notifier**——每 connect 周期恰好一条。
2. **建议隔离实验（预计 10 分钟）**：写最小 QtMqtt 复现台（独立 console 工程：QThread worker + QMqttClient 构造后 moveToThread + connectToHost(127.0.0.1:1883, desktop_app)）——若最小台复现告警/连不上 → QtMqtt 6.11.2 的用法/亲和问题（对照 QtMqtt 文档线程模型修正用法或升级）；若最小台干净 → 违例在 MqttWorker 装配/信号链，二分回产品代码。
3. **15 s 周期的来源**查明并入解释（客户端侧某超时——QtMqtt 无公开 15s 常量；确认是否 CONNACK 等待超时的内部实现）。
4. **关停路径一并修**（同根）：`MqttService::~MqttService` 在主线程 `delete m_worker`（worker 亲和=工作线程）→ killTimer/~QObject 跨线程告警。改 `deleteLater`（投递到工作线程）或 stop→quit→wait 后在正确线程析构。
5. **判据升级（本 CR 关闭条件之一）**：gui_smoke 现用 `127.0.0.1:1`（TCP 立即拒绝）→ **永不产生真实 socket 生命周期**——恰是本缺陷藏身处（冒烟绿、真机坏，判据盲区第六例）。要求新增"真实 CONNACK 级握手"冒烟档：本地 QTcpServer 假 broker（accept 后回 CONNACK rc=0/按需 rc=5），断言 Qt 客户端**能完成握手并触发 connected**；与现有不可达档并存。

## 5. 关闭条件

1. 活 EMQX + 正确凭据：Qt 端 connected + 4 过滤器订阅完成，**≥5 分钟无断开循环、无任何跨线程 QObject/QSocketNotifier 告警**；
2. 崩溃 UB 消除（用户会话复测不再闪退）；
3. 判据升级落地（§4.5）并经 Agent 00 复核；
4. 关停路径跨线程告警清零。

## 6. 证据清单

| 文件 | 内容 |
|---|---|
| `probe_A_bare_live.log` | 裸跑复刻（EMQX live）：QSocketNotifier 每周期一条 + 15s 断开循环，ALIVE@40s |
| `probe_B_live_creds.log` | 正确凭据 + live：同样 15s 断开，无 connected，关停 killTimer 告警，rc=0 |
| `probe_C_freshdb.log` | 全新库迁移 + live：ALIVE@40s（排除迁移路径） |
| `raw_mqtt_handshake.txt` | 原始握手三连：anon rc=5 / creds rc=0 / badpwd rc=4 全即时 |
| 用户日志（Administrator 裸跑，本文 §1 转录） | 15:36 UTC 运行：15s 断开循环 + QSocketNotifier + ~16s 后闪退 |

## 7. 复核裁决（Agent 00，2026-12-07）

**审查对象**：RPT-T03-003。**结论：CR-T03-4 关闭（§5 四条关闭条件全部满足）。**

### 7.1 根因与修复采信
- 根因定论采信：`QMqttClientPrivate::m_connection` 为值成员（非 QObject child），`moveToThread` 不迁移其亲和——最小复现台 A/B 判决（修复前 broker 收到 CONNECT=0；修复后 CONNECT→CONNACK→SUBSCRIBE 全链干净）证据充分。
- 修复采信：`createClient()` 延迟到工作线程构造；关停改 `finished → deleteLater`（规范 worker 模式）；信号形状未变（FROZEN 面无涉，无需 ADR）。

### 7.2 00 独立验证（配方 B junction）
| 项 | 结果 |
|---|---|
| 全量构建 | rc=0，**0 告警** |
| ctest（干净环境，PATH 无 Qt） | **13/13 PASS**（broker_smoke 37.2 s、gui_smoke 7.6 s） |
| **活 EMQX + 正确凭据 ≥5 min（§5 判据 1，原 NOT_RUN）** | **PASS**：连接后 91 ms "Broker 已连接，订阅完成（4 过滤器，QoS1）"→ 稳持 **5 分 21 秒**零断开 → 干净退出 rc=0；**全程零跨线程告警（含关停期）** |
| 部署位同步 | `desktop/qt-app/build/qt_app.exe` 已更新为修复版（768 512 B，12-07 12:48 复制；与构建产物 SHA-256 一致）。注：该可执行文件构建于 12-05 12:50（晚于 12-05 12:47 的修复源码），12-07 的复构建为"已是最新"空操作，上述 ctest 与活连接测试跑的正是这一份 |

证据：`docs/reports/evidence/CR-T03-4/agent00_verify/`（ctest 输出、活连接日志）。

### 7.3 遗留
- 用户 Administrator 会话双击复测：**已完成**——用户于 2026-12-07 下午确认 `qt_app` 不再闪退。§5 关闭条件第 2 条（崩溃消除）就此闭合。
- QtMqtt 线程模型约束已写入 `docs/development/BUILD_AND_DEBUG.md`（Qt 段）；Debug×Release 混配构建禁作判据的纪律一并记录。

### 7.4 解锁
M3 §3-8（Qt 端到端）的 Qt 侧阻断解除；当前 B1 遥测连续性阻断见 CR-T06-1。
