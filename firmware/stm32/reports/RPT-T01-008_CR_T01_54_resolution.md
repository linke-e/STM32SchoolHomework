# RPT-T01-008 — CR-T01-54 整改闭环（传感器数组遍历布局错配）

**Owner**: Agent 01（STM32 Firmware Engineer）
**日期**: 2026-12-07
**依据**: `docs/reports/CR-T01-54_sensor_array_stride_mismatch.md`（Agent 06 立案 + 三重取证；§4 修复建议 Owner 01 裁定）
**任务附带裁示**: 00 裁示"遥测停摆"不处理（记录在案，未动）；§3-8 Qt 端到端不受本 CR 影响（06 并行推进，RPT-T06-002 终版待本修复落地）

---

## 0. 结论（一段版）

CR-T01-54 按 §4 **方案 A** 修复落地：新增 `smgr_snapshot()` 连续拷贝助手（单点实现，杜绝 4 个调用点重复同一不变量），`app_main.c`×3 + `command_handler.c`×1 全部改走 snapshot，`smgr_sample()` 头文档加"仅限单元素语义"红线。宿主 26/26 + 32/32；Keil Clean Build 0/0（Code=25900，Flash 27 060 B / 32 KB）。**HARDWARE 回归判据全 PASS**（CR §4）：①遥测 ≥2 帧 `sensors[1]=sensor_002/BH1750/unavailable/2003 "not detected"`（缺席合法呈现，12-07 前恒 `sensor_corrupt/2001` 的现象消除）；②STATUS 命令应答端到端 success，sensors[1] 同判据；③DHT22 无回归（17.2-17.3 °C / 43.9-44.1 %RH 持续实测）；④水位 696 B / 判据线 1920 B PASS（608 基线 + 88 B snapshot 栈占用，逐字节吻合）。

## 1. 修复裁定与实现（§4-A）

裁定：采用 A 的**助手函数变体**——拷贝逻辑集中在 `sensor_manager` 一处，而非 4 个调用点各写一遍"连续拷贝"咒语（该不变量正是本 CR 的病灶，重复即复发）。

| 文件 | 改动 |
|---|---|
| `sensors/sensor_manager.h` | `smgr_sample()` 文档加红线（稀疏成员地址，stride=sizeof(smgr_entry_t)，禁止作数组基址）；新增 `uint8_t smgr_snapshot(sensor_sample_t *out, uint8_t max)`（返回写入条数） |
| `sensors/sensor_manager.c` | 实现 snapshot（`out[i]=ent[i].last` 逐条拷贝，count 钳制 max） |
| `app/app_main.c` | on_cycle_done（遥测）/on_status_changed（状态变迁）/APP_Init 启动帧 三处改 `snap[2]` + snapshot |
| `app/commands/command_handler.c` | get_sensor_status 分支同改 |
| `host_tests/stub_target.c` | 补 `smgr_snapshot` 桩（从 pair[] 拷出，污染语义随拷贝流动——既有污染类用例路径不变） |

**msg_build_*/app_tx_* 签名零变更**（协议路径未触碰，§2.3 FROZEN 不变量保持）。

## 2. 验证（SIMULATED → 目标 → HARDWARE）

### 2.1 宿主（SIMULATED）
- run_cmd_tests **26/26**（含污染门禁 cmd_status_polluted_gate 经 snapshot 路径语义不变）；run_vectors **32/32**。
- 判据盲区第八例续注：宿主 stub 的 pair[] 本为配合旧调用约定而**特意连续**——宿主布局上 stride 恒 44，错配在宿主不可复现；本修复后 stub snapshot 与产品契约同型，宿主回归的意义=重构不破坏门禁/序列化语义，**stride 类错配的唯一判据=HARDWARE 线上帧**（本次已建立该判据，见 §2.3）。

### 2.2 目标构建（Keil）
Clean Build **0 Error / 0 Warning**：`Code=25900 RO-data=1036 RW-data=124 ZI-data=8652` → **Flash 27 060 B ≈ 26.43 KB / 32 KB（MDK-Lite 上限内余 5.57 KB）**；SRAM 静态 8 776 B。增量 vs 12-04 终版 = Code +60 B（snapshot 实现），符合预期量级。

### 2.3 HARDWARE（CR §4 回归判据逐条）

烧录：`freq=115`（try1 擦除失败 → try2 verified，间歇失败纪律照旧）；复位后 PA2 两行 `selftest ok` + `app booted` 干净。

| 判据 | 方法 | 结果 |
|---|---|---|
| ① 遥测 sensors[1] | desktop_app 凭据订阅 `iot/v1/devices/+/telemetry`，捕获多帧解码 | **PASS**：连续帧（seq 52…65+）`sensors[1]=sensor_002/BH1750/unavailable/2003 "not detected"`，`sensor_corrupt` 现象零复现 |
| ② STATUS 命令应答 | 七字段信封发布 `get_sensor_status` → `.../response` 抓应答 | **PASS**：`result=success`，`data.sensors=[DHT22 ok/0, BH1750 unavailable/2003 "not detected"]`；W2 下行全通（命令→UART→MCU→响应→broker 全链 ~1 s） |
| ③ DHT22 无回归 | 遥测帧 values 持续性 | **PASS**：17.2-17.3 °C / 43.9-44.1 %RH 连续实测值 |
| ④ 栈水位 | halt + dump 0x20001848..0x20002248 扫 0xA5 | **PASS**：**696 B**（判据线 1920 B）=12-04 基线 608 B + 88 B snapshot 栈占用，逐字节吻合；涂层健康（1870/2560 残留） |

**过程记录（方法学，供后续复用）**：
1. **Broker 验证凭据**：设备用户（stm32_001）ACL 为纯发布者（deploy/emqx/conf/acl.conf），订阅必须走 `desktop_app`（凭据在 `deploy/emqx/.env`，由 06 O2 部署建立）。
2. **命令必须七字段信封**：首两次验证失败（ESP `schema_mismatch "command rejected: <垃圾片段>"` 事件）系我以裸 UART 风格 JSON 发布所致——**ESP 八步校验在信封层正确拦截，属校验正常工作**，非系统缺陷；按 MQTT §7 信封（schema_version/message_id/device_id/type/timestamp_utc_ms/command_id/command/parameters）重发即通。此教训已入 memory（bare-JSON 命令=必被拒）。
3. mqttx `-v` 输出为 packet dump 格式（ANSI 彩色对象），帧验证须用默认 `topic+payload` 行输出。

## 3. BH1750 缺席状态注记（衔接 06 下一步）

当前呈现 `unavailable/2003 "not detected"` = 驱动 init 判 I2C NACK 的合法缺席态，本 CR 判据（"缺席=unavailable/2003"）如实满足。**若需让 BH1750 以 ok/lux 呈现，属 W5/W6/ADDR 接触排查（06 下一步，见 CR §1/06 备注）**——届时无需再动 STM32 固件：驱动/门禁/序列化链路已全部就绪且经本 CR 线上帧验证。

## 4. 遗留与移交

1. "遥测停摆"：00 裁示不处理（本轮未触碰，如实记录）。
2. Soak 水位基线更新：**696 B**（Agent 05 Soak 判读用，判据线 1920 B 不变）。
3. CR §8 处置记录归 00 回填（编号确认 → 本报告 → CLOSED）。
4. RPT-T06-002 终版：修复已落地（本报告 + 线上帧证据），06 可交卷。

## 5. 证据清单

`reports/evidence/RPT-T01-008/`（9 件）：

| 件 | 内容 |
|---|---|
| `broker_clean.txt` | 遥测帧序列（sensors[1] 判据主证据）+ 网关 online 帧样例 |
| `broker_resp.txt` | STATUS 命令应答帧（success + sensors[1] 同判据）+ 裸 JSON 被拒事件记录 |
| `dbg_crt0154.txt` | PA2 复位横幅（selftest ok + app booted） |
| `stack_crt0154.bin` / `halt_crt0154.txt` | 水位取证（696 B） |
| `flash_crt0154_try1/2.txt` | 烧录日志（含 try1 擦除失败样本） |
| `pub4.txt` | 命令发布回执 |
| `build_log_keil_crt0154.txt` | Keil Clean Build 0/0（尺寸行） |

## 6. 验证级别声明

- 宿主回归: **SIMULATED PASS**（26/26 + 32/32）
- 目标构建: **PASS**（0E/0W，Flash 27 060 B）
- 烧录: **HARDWARE PASS**（freq=115 verified，板上=CR-T01-54 修复版）
- CR §4 回归判据①②③④: **HARDWARE PASS**（全闭环）
- 验收状态: T-01 ACCEPTED 维持；CR-T01-54 关闭由 Agent 00 宣告（§8 回填）

---
Agent 01, 2026-12-07
