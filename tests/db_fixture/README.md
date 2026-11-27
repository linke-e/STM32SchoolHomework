# tests/db_fixture — 数据库测试 fixture

| 文件 | 性质 | 所有权 |
|---|---|---|
| `migration_001_reference.sql` | **测试 fixture**（镜像 DATABASE_SCHEMA.md v1.1 §2–§3/§6），非产品代码 | Agent 05 |

## 定位（避免所有权/角色混淆）

- 产品迁移脚本属于 **Agent 03**：`desktop/qt-app/src/infrastructure/database/migrations/`。
- 本 fixture 让 TV-DB-* 向量在 M0/M1（产品代码尚不存在时）即可执行，
  验证**向量与文档语义自洽**；全部结果标注 SIMULATED。
- Agent 03 交付后，`tests/runners/run_vectors.py --impl product` 将同一向量组
  重放到产品迁移 + Repository 上——那才是对 Agent 03 交付物的测试，
  本 fixture 结果**不构成**对产品数据库实现的验收。
- 若产品迁移与 fixture 语义不一致：以 DATABASE_SCHEMA.md 为唯一权威判定，
  属文档缺陷走 ADR，属实现缺陷走缺陷流程（TEST_PLAN 规则）。

## fixture 写入规则（与产品 §4 一致，由 runner 的 DB 执行器实现）

1. 任何合法 telemetry/status/response：device/sensor 不存在则 INSERT（display_name
   默认 = ID；status 消息 → online/offline，其他 → unknown），存在则 UPSERT 更新。
2. 自动注册与首条遥测同一事务。
3. `message_id` 主键冲突 → 整条跳过，幂等统计 +1。
4. 仅 `status=ok` 且数值在 DATA_SCHEMA §2 范围内的 metric 写入 telemetry_values
   （status 列恒 ok）；错误信息留 raw_json。
5. 序列间隙只做丢失检测统计，不插补。
