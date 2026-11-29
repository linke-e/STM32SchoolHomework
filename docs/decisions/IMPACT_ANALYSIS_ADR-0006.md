# 接口变更影响分析（Impact Analysis）

- **Related ADR:** ADR-0006（T-04 M2 装配 — 构建集成、main.cpp 接管与 UI 测试目标）
- **Author:** Agent 04
- **Date:** 2026-11-29
- **变更摘要：** 纯增量构建集成（business/presentation 新目标 + 4 个 UI 测试目标 + 可选抓图工具）与 main.cpp 完整装配接管；**零 FROZEN 接口变更**。

## 1. 变更清单
| 接口 | 变更前 | 变更后 | 变更类型 |
|---|---|---|---|
| UART 帧/字段 | v1.2 | 不变 | 无 |
| MQTT Topic/QoS | v1.2 | 不变 | 无 |
| MQTT JSON 字段 | v1.2 | 不变 | 无 |
| 错误码/枚举注册表 | v1.2.1（含 5003/5004/5005） | 不变（仅消费） | 无 |
| 数据库表/主键/迁移 | user_version=1 | 不变（仅查询/既有写入路径消费；启动恢复调 `timeoutAllPending` 系头文件文档化用法） | 无 |
| Qt 公共 API（FROZEN 项） | MqttService 三方法/六信号、Repository 方法集、Result/Page/AppError/DomainModels | 不变；业务头文件内对冻结类型**追加** Q_DECLARE_METATYPE 特化声明 + qRegisterMetaType（不改冻结头文件内容，元类型注册属 Qt 排队投递机制所需，ADR-0005 J4 已批准同款打包方式） | 仅文档级（特化声明） |

## 2. 受影响方矩阵
| 受影响 Agent | 目录 | 影响说明 | 需要的改动 | 是否阻塞其当前任务 |
|---|---|---|---|---|
| Agent 01 | firmware/stm32/** | 无 | 无 | 否 |
| Agent 02 | firmware/esp8266/** | 无 | 无 | 否 |
| Agent 03 | qt-app/src/infrastructure/** | 公共 API 被消费（按 FROZEN 语义，无改动）；F1（timeoutAllPending 由装配层调用）等文档措辞建议见 XR-T04-T03-001 | 可选：API_USAGE 措辞补充 | 否 |
| Agent 04 | qt-app/src/presentation\|business/** | 本变更主体 | 新增文件与目标 | — |
| Agent 05 | tools/simulators/**, tests/** | qt-app/tests 新增 4 个可执行测试（Review 对象）；UI 测试复跑义务 | 无（复跑 ctest 即覆盖） | 否 |
| Agent 06 | deploy/**, release/** | `qt_app` 从最小冒烟入口升级为完整应用；打包入口/依赖（Qt6::Widgets 等）随 ADR-0006 生效 | 打包清单按需更新 | 否（M4 前） |

## 3. 兼容性矩阵（发送方 × 接收方）
| 组合（旧→新） | 行为 | 结果可接受？ |
|---|---|---|
| 旧 qt_app（冒烟入口）→ 新构建 | 无外部消费方；同工程内替换 | ✅ |
| 新 qt_app → 既有 SQLite 库（user_version=1） | 只读迁移闸门跳过 + 正常读写 | ✅ |
| 新 qt_app → EMQX v1.2 协议 | Topic/QoS/JSON 不变 | ✅ |
| 业务层 worker → UI 线程 | 新增业务结果包裹体经 qRegisterMetaType 排队投递；类型均默认可构造 | ✅ |

结论：无 schema_version 升级、无 migration、无灰度顺序要求；Agent 05 复跑 ctest 即回归验证。

## 4. 文档与向量同步义务
| 文档 | 需更新内容 | Owner |
|---|---|---|
| docs/protocol/*.md | 无 | — |
| docs/database/DATABASE_SCHEMA.md | 无 | — |
| docs/agents/INTERFACE_CONTRACTS.md | 无 FROZEN 变更；1.2.x 可选：Repository 建议节措辞与 API_USAGE §2 对齐（F2，Agent 00 裁量） | Agent 00 |
| 测试向量 TV-* | 无新增/作废（UI 测试为模块级 Qt Test，非 TV-* 向量） | — |
| shared/protocol 生成物 | 不涉及 | — |

## 5. 上线顺序（Rollout Order）
ADR-0006 裁决 → 根 CMakeLists/tests/CMakeLists 追加生效 → 配方 A 全新构建 0 告警 + ctest（7+4）→ Agent 05 独立复跑归档 → RPT-T04-001 报 Agent 00 审查。各步无跨模块阻塞。

## 6. 回滚策略（Rollback）
构建层回滚 = 撤销根 CMakeLists 两行 add_subdirectory 与 qt_app 链接行（业务/呈现目标不被任何外部目标依赖，删除无涟漪）；main.cpp 回退至 M1 最小引导即可恢复冒烟行为。无数据回退。

## 7. 风险与未解决问题
| 风险/问题 | 等级 | 处置 | Owner |
|---|---|---|---|
| 根 CMakeLists 出现两方共同改动 | 低 | 本 ADR 留痕授权；改动仅 2 行 + 1 行链接变更 | Agent 00 裁决 |
| 自绘曲线正确性（断线/降采样） | 低 | tst_presentation_widgets 像素/分段级断言 | Agent 04 |
| offscreen 渲染环境差异 | 低 | 抓图工具默认 OFF，仅文档引用时手动启用 | Agent 04 |
