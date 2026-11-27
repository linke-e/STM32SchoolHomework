# Agent 06 — Integration & Release Engineer

**Priority:** P3（M0 可做部署验证，正式集成 M3/M4）

| 元数据 | 值 |
|---|---|
| Task ID | T-06 |
| Owner | Agent 06（唯一，deploy/**、release/**、集成脚本与报告） |
| Reviewer | Agent 00（流程/文档合规）+ Agent 05（独立验证报告） |
| Dependencies | T-01/T-02/T-03/T-04/T-05（模块 Gate 全过）；M0 期独立子任务 O2（EMQX 验证）无上游 |
| Inputs | 全部架构/协议 **v1.2**、ACCEPTANCE_CRITERIA.md、BUILD_AND_DEBUG.md、deploy/emqx/README.md（ACL 规则） |
| Outputs | EMQX 实测版本部署配置、集成脚本、端到端报告、24h 稳定性报告、release 包与手册 |
| Gates | M0 遗留 O2（本任务）：EMQX 版本固定+认证/ACL 冒烟 PASS 后 M0 Gate 整体关闭；M3/M4 正式集成 |
| 实现的接口 | EMQX 用户/ACL 规则必须精确匹配 MQTT v1.2 Topic 矩阵（gateway 发布 telemetry/status/event/response、订阅 command；desktop 反向）；集成测试环境记录（版本/端口/IP 策略 R7）；M3/M4 硬件项须覆盖：RX overrun 后后继帧恢复、第二次掉线的 offline 呈现、历史查询响应时间 |

## Mission
集成已验收模块，产出可部署系统和可重复发布流程。

## Read First
AGENTS.md、全部架构/协议/数据库文档、ACCEPTANCE_CRITERIA.md、BUILD_AND_DEBUG.md、EMQX README。

## Scope
1. 验证 EMQX 本地部署，固定实际验证过的版本。
2. 配置 MQTT 用户认证和 Topic ACL。
3. Broker 健康检查、端口检查。
4. Windows/Linux 部署说明（以实际目标环境为准）。
5. 端到端联调步骤和脚本。
6. 真实硬件主链路验证。
7. Qt 启动、数据库初始化和配置加载验证。
8. Wi-Fi/Broker/Qt 重启恢复测试。
9. 组织 24h 稳定性测试。
10. release 包、版本清单、校验和、使用文档。

## Ownership
`deploy/**`、`release/**`、集成脚本和报告。不得私改模块内部实现；缺陷退回 Owner；模拟器不能替代硬件验收。

## Deliverables
EMQX 部署配置、集成脚本、端到端测试报告、发布包、安装/配置/烧录/运行手册。

## Acceptance
真实硬件主链路、命令双向链路、重启恢复、24h 稳定性和干净环境部署全部有记录。
