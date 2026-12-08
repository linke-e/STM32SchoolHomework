# 统一验收标准

> **校准记录（2026-12-08，项目负责人决定）**：本项目的定位是课程期末答辩项目，不投入生产；测试条件决定了设备单次最多能连续运行 9 小时。因此，下文所有"24h"的表述，一律按**"单次连续运行不少于 9 小时"**执行。依据：9 小时 Soak 的实测报告 `tests/reports/RPT-T05-006_soak9h_report.md` 与 Agent 00 的复核 `docs/reports/REVIEW_M4-001_soak9h.md`。下文保留"24h"原字样，以说明标准的来历。

## Agent 00
- 架构、协议、接口和目录文档齐全。
- UART 长度、CRC 范围、MQTT Topic/QoS/retain/JSON、命令白名单明确。
- Agent 所有权、依赖、验收和 ADR 流程明确。

## Agent 01 — STM32
- Keil 工程完整编译。
- DHT22 采样周期符合器件要求；BH1750 I2C 读取正确。
- 单传感器故障不阻塞另一传感器。
- UART 半帧、粘连帧、坏 CRC 测试通过。
- 采样周期命令可执行并返回 command_id。
- 24h 硬件运行无不可恢复故障。

## Agent 02 — ESP8266
- PlatformIO 可构建 ESP-01S 固件。
- Wi-Fi 断线可恢复。
- UART parser 通过测试向量，坏 CRC 不发布遥测。
- EMQX 认证、发布、订阅、LWT 通过。
- MQTT 命令转发 STM32，响应反向发布。
- Broker 重启后自动恢复。
- 24h 无持续内存泄漏/不可恢复故障。

## Agent 03 — Qt Infrastructure
- Qt 6.0 + Qt MQTT + Qt SQL(SQLite) 构建。
- JSON 校验和非法输入处理正确。
- QoS 1 重复消息幂等。
- telemetry 事务写入 SQLite。
- 空库初始化、迁移、时间范围查询通过。
- 数据库错误可诊断；UI 线程不阻塞。

## Agent 04 — Qt UI
- Dashboard 展示温度、湿度、光照、更新时间、设备状态。
- 实时曲线、历史筛选/查询、CSV 导出正常。
- 采集周期命令有 pending/success/rejected/timeout。
- 无效样本不画成 0。
- UI 不直接访问 MQTT 或 SQL。

## Agent 05 — QA
- UART 模拟器支持合法/非法/分片/粘连帧。
- MQTT 模拟器支持 telemetry/status/command/response。
- 重复、乱序、断线恢复测试可重复执行。
- 报告区分 SIMULATED 和 HARDWARE。
- 核心业务逻辑覆盖率目标 ≥80%，注明统计范围。
- 未执行测试标记 NOT_RUN。
- 判据（参考实现）与冻结协议逐条一致；向量集版本与协议版本对应并经 Agent 00 复核（TEST_PLAN"判据质量要求"）。

## Agent 06 — Integration
- EMQX 可按文档部署并启用认证/ACL。
- 真实 STM32→ESP8266→EMQX→Qt→SQLite 主链路通过。
- Qt 命令到 STM32 并返回响应。
- MQTTX 可独立观察和发送测试消息。
- Broker/Wi-Fi/Qt 重启场景通过。
- 24h 稳定性报告、发布包、使用文档完成。

## 系统级初始目标（需实测校准）
- 默认采样周期 5000 ms；DHT22 实际读取间隔默认 ≥2000 ms。
- 正常局域网下采样完成至 Qt 收到消息目标 P95 <2s。
- 24h 无崩溃或不可恢复连接故障。
- 报告必须记录环境、版本、数据量、方法和丢失/重复计数。
