# tests/qt — Qt 单元/集成测试骨架（M0 阶段 NOT_RUN）

**所有权：** Agent 05（tests/**）| **状态：** 全部 NOT_RUN（等待 Agent 03/04 交付被测代码与 Qt 构建环境）

## 定位

本目录规划 Qt 6.0 侧的单元/集成测试（Qt Test 框架）。M0 阶段被测对象尚不存在
（desktop/qt-app/ 仅有 README，G11 Qt 构建验证属 Agent 03 遗留项 O3），
因此**只有骨架与规划，无任何测试可执行**。按 AGENTS.md 状态词汇，
全部测试声明为 `NOT_RUN`；禁止标注其他任何状态。

向量复用原则：Qt 侧测试**不重新发明断言**——envelope/payload/幂等/schema
判定直接重放 `tests/vectors/TV-MQTT|TV-PAYLOAD|TV-CMD`（机器可读 JSON），
CRC/帧层向量供 Agent 03 如自实现解析时复用。

## 规划的测试目标（随 M1/M2 交付逐步激活）

| 计划目标 | 被测对象（Owner） | 向量来源 | 状态 |
|---|---|---|---|
| tst_json_validate | Agent 03 消息校验（MQTT §3.1 + DATA_SCHEMA §6 三步判定） | TV-MQTT-001~026 | NOT_RUN |
| tst_mqttservice_signals | MqttService 信号集（INTERFACE_CONTRACTS 冻结） | TV-MQTT + attack 流量 | NOT_RUN |
| tst_repository | TelemetryRepository 写入规则（DB §4）与查询约束（§7） | TV-DB-005~014 | NOT_RUN |
| tst_migration | 产品迁移 001/回滚/升级（DB §6） | TV-DB-001~004 | NOT_RUN |
| tst_domain_models | TelemetryData/DeviceStatus/CommandResponse 映射（null 时间戳→无效 QDateTime） | TV-DB-009 + TV-MQTT-001 | NOT_RUN |
| tst_command_ui_states | UI 四态（pending/success/rejected/timeout）与迟到响应 | TV-CMD-015~018 | NOT_RUN（依赖 Agent 04） |
| tst_dashboard_invalid_values | 无效样本不画 0、单位常显 | TV-PAYLOAD-012 + TV-DB-008 | NOT_RUN（依赖 Agent 04） |

## 激活条件（DoD 前置）

1. Agent 03 交付 Qt 工程与 CMake/qmake 构建脚本（O3 完成后）。
2. Agent 05 在本目录补 `CMakeLists.txt` 与 `tst_*.cpp`，链接产品目标文件。
3. 覆盖率统计（核心业务逻辑 ≥80%，ACCEPTANCE_CRITERIA）：统计范围 =
   `desktop/qt-app/src/business/** + infrastructure/**（剔除 UI 壳与第三方）`，
   工具 gcov/lcov 或 OpenCppCoverage（待 Qt 工具链确定后选定并记录）。
