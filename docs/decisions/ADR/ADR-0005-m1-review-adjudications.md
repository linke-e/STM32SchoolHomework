# ADR-0005：M1 交付审查裁决（T-01/T-02/T-03/向量集 1.2.0）

- **Status:** Accepted
- **Date:** 2026-11-28
- **Author / Decision Owner:** Agent 00
- **Approvers:** Agent 00（M1 交付审查，REVIEW_M1-001）；各交付 Owner 的解释性判定随本 ADR 追认
- **Related:** REVIEW_M1-001_t01_t02_t03.md；ADR-0001/0002/0003/0004；RPT-T01-002、DELIVERY_T02、RPT-T03-001、RPT-T05-002；协议/数据库/契约 v1.2.x

## 1. Context
M1 三份交付（T-01 STM32 固件、T-02 ESP8266 网关、T-03 Qt 基础设施）与向量集 1.2.0（T-05 O1′）提交审查。Agent 00 独立复现了全部构建与测试（临时副本、仓库零写入），并对三家协议实现做了对抗性探针。审查产生若干需裁决的解释性判定、口径分歧与基线偏差。注：三个并行审查子代理因用量配额未产出结论，本 ADR 全部裁决基于 Agent 00 直接取证。

## 2. Decisions

| # | 议题 | 裁决 |
|---|---|---|
| J1 | **TV-FRAME-016 / `buffer_overflow` 归因**（T-01 D-4） | 协议计数器语义 = 接收环溢出"事件"数（UART §6.2 字面）。**T-01 产品实现（把环溢出折入 counters.buffer_overflow）符合协议**；向量集的 counters 与 ring_overflow_events 双字段是判据模型视图（其 notes 已声明），实现方经等价映射断言（T-01 runner 现行做法即 sanctioned）；T-02 保持内部分列、诊断行同时上报两者——ESP 从不发布 stats，无协议面，可接受。**双方均无缺陷**，D-4 关闭 |
| J2 | **Qt 基线偏差**（T-03 U-2） | ADR-0001 的"Qt 6.0 Widgets"修订为 **"Qt 6.x（≥6.2，LTS 优先）；当前锁定 6.11.2 + 自构建 QtMqtt 6.11.2"**。理由：6.0.x EOL 且不可获得；所用 API 面全部在 Qt 6 兼容承诺内。MSVC 工具集锁定 14.52.36725（O3 §3 坑位）。API_USAGE/O3 记录中的版本声明随之合法 |
| J3 | **错误码 5003/5004/5005 登记**（T-03 U-1） | 正式注册进 DATA_SCHEMA §5（本次随本 ADR 增补，文档升 1.2.1）：`5003 config_invalid`、`5004 mqtt_publish_failed`、`5005 migration_failed`（对外事件仍记 5002）。Owner：Agent 03 |
| J4 | **PENDING 公共头文件审批**（T-03 提交稿） | **转 FROZEN**：`common/AppError.h`、`common/Result.h`、`common/Page.h`（含 kDefaultPageLimit=1000 / kMaxPageLimit=10000 钳制、复合游标语义）、`domain/DomainModels.h`（namespace `sio` + Q_DECLARE_METATYPE + operator== 打包方式批准）；`MqttService` 三方法/六信号形状核验通过（构造器注入 DatabaseManager& 属实现细节）；Repository 方法集与查询语义按 API_USAGE §2/§6 冻结。INTERFACE_CONTRACTS 升 1.2.1 落地 |
| J5 | **维护者指派**（T-03 U-3） | `desktop/qt-app/CMakeLists.txt` → Agent 03；`src/main.cpp` → Agent 04（接管应用装配时起）；根 `AGENTS.md` 锚点文件 → Agent 00 |
| J6 | **schema_version 主版本比较 = 字符串精确**（T-03 U-6） | 追认为裁决（"01.0" 拒绝），与 TV-MQTT-029 一致；DATA_SCHEMA §6 语义不变 |
| J7 | **sensor_error 事件口径**（T-03 U-5） | 事件生成 = （sensor status≠ok）或（status=ok 且存在越界 metric）；未注册 metric 键仅 WARNING 日志、不入库（对齐 DATA_SCHEMA §2 / DB §4.3）。`rejectedMetricCount` 计数含两类。INTERFACE_CONTRACTS 措辞随 1.2.1 修正；Agent 03 现行实现即正确 |
| J8 | **T-02 心跳看门狗启动起臂**（T-02 U-3） | 接受为 V1.0 行为（STM32 晚于 ESP >30 s 启动才会出现一对启动期 lost/recovered，影响为事件流噪音）。可选优化（不强制）：改为首帧合法 UART 后起臂，单点修改 |
| J9 | **T-02 传感器状态变化不发布 event**（T-02 U-4） | 确认：V1.0 注册表冻结、无对应类型，不发布是正确行为；如需事件走新 ADR 扩注册表 |
| J10 | **T-02 观察项** | ① 规范遥测触发 1 条来源不明 WARN（复现 `docs/reports/evidence` 之外，见 REVIEW_M1-001 §3 与 t02_probe_raw.txt）→ CR-T02-2 定位/修复/说明；② "零告警"表述更正：本项目源码零告警，第三方 PubSubClient 有 1 条 -Wsign-compare |
| J11 | **T-01 观察项** | ① Flash 口径更正：25,240+1,020+120（RW 映像）≈ **25,360 B**，报告遗漏 RW 项（结论不变）；② 静态栈深最坏 ≈680 B / 栈 1024 B（--callgraph 实测：主路径 572、命令链 388、IRQ 最坏叠加 ≈280）→ 建议（不强制）栈上调至 1536 B；③ 宿主构建命令建议补 `/utf-8`（66 条 C4819 代码页提示） |
| J12 | **T-03 构建文档勘误**（T-03 U 之外新发现） | RPT-T03-001 §4 的构建命令**不可复现**（Agent 00 实测 cmake 崩溃 0xC0000409）；以 `API_USAGE.md` §1（显式 cl + 相对路径 + 14.52）为唯一有效配方。CR-T03-1：Agent 03 在报告追加勘误注记 |

## 3. Consequences
- 正面：三家交付的架构/协议审查全部有据可依；J1 终结 016 归因分歧；J2/J3/J4 解除 Agent 04 的对接阻塞（PENDING→FROZEN）；文档口径三处对齐。
- 负面/义务：CR-T01-1 / CR-T02-1（runner 适配 1.2.0 并复跑）成为 **M1 Gate 判据缺口**；CR-T02-2/-4、CR-T03-1/-2 为低等级整改项。

## 4. Revisit Trigger
- M3 硬件实测推翻 J8/J11 的假设（启动期噪音、栈余量）→ 新 ADR。
- Qt 官方发布影响 6.11.2 锁定的安全补丁 → 经 minor ADR 升版。

## 5. Decision Record
- 决定：Accepted（2026-11-28，Agent 00）
- 通知：Agent 01（J1/J11 + CR-T01）、Agent 02（J8–J10 + CR-T02）、Agent 03（J2–J7/J12 + CR-T03）、Agent 04（J4/J5 解除对接阻塞）、Agent 05（O1 ACCEPTED + 复跑入口）
