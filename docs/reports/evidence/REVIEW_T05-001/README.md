# 证据附件：REVIEW_T05-001（Agent 00 对 Agent 05 O1 交付的审查）

**归属：** Agent 00（docs/**） | **日期：** 2026-11-27 | **对应报告：** `docs/reports/REVIEW_T05-001_o1.md`、ADR-0003

本目录是审查报告中设计缺陷结论的可复现实证。全部脚本**只读**访问仓库：仅导入 Agent 05 的参考实现（`tools/simulators/protocol/`）与 DB fixture（`tests/db_fixture/`），不修改任何文件。请务必带 `-B` 运行：`python -I -B <脚本>`（纯标准库，无需第三方包）。`-B` 禁止写字节码——否则 Python 会在 `tools/simulators/protocol/` 下生成 `__pycache__/`，侵入 Agent 05 的所有权目录（审查中本人首次复跑即犯此误，已清理）。数据库实验在系统临时目录建库，约需 1–2 分钟。

| 脚本 | 验证内容 | 输出 |
|---|---|---|
| `ev_oracle_probes.py` | 对 Agent 05 判据的只读探测：正则锚点、error_code 不变式、位宽、重同步、JSON 细节、envelope 形态、遗嘱×幂等、命令严格性、限频 | `oracle_probe_out.txt` |
| `ev_db_v11_evidence.py` | 实验 E1：`sensors` 单列主键的跨设备污染；实验 E2：v1.1 索引集下的查询计划与计时 | `db_probe_out.txt` |
| `ev_db_v12_candidate.py` | v1.2 候选结构（复合主键 + 外键）在 E1 输入下的正确性与查询计划。注意其 DDL 仍含被否决的 4 列索引，仅作历史候选记录 | `db_probe2_out.txt` |
| `ev_db_index_necessity.py` | 4 列查询索引是否必要：仅外键子键索引 vs 另加 4 列索引（三次取最优） | `db_probe3_out.txt` |
| `ev_resync_prototype.py` | 重同步"回扫"规则在 Agent 05 字节状态机之上的原型与场景输出 | `resync_prototype_out.txt` |
| `ev_resync_ab_compare.py` | "跳整帧"（规则 A）与"回扫"（规则 B）在 8 个场景下的对照（含 60 s 后新帧的恢复情况） | `resync_compare_out.txt` |
| `ev_doc_validation.py` | 从 `DATABASE_SCHEMA.md` §8 原样抽取 DDL 执行；校验文档引用目标、Markdown 链接、版本头、章节锚点 | `final_validation_out.txt` |

## 读数须知
- **计时类数据逐次有 ±5% 左右波动**；报告正文中的引用均为约值，以本目录输出为准。计划（`EXPLAIN QUERY PLAN`）与事件/计数类输出是确定性的。
- 实验 E2 在单设备 6 万条消息 × 3 值上测 v1.1；实验 E4 在 2 设备 × 12 万条 × 3 值（4 倍数据量）上测 v1.2——v1.2 的结论因此偏保守。
- `ev_oracle_probes.py` 与 `ev_resync_ab_compare.py` 的结果对应 Agent 05 **向量集 1.0.0 交付时**的判据状态；Agent 05 完成 CR-05 整改后，这些探针的预期结果会改变（例如 P1 应变为 False），届时可作为整改回归检查使用。

## 对 Agent 05 整改的复用建议（非强制）
- CR-05-12（回扫）：`ev_resync_prototype.py` 给出一种在既有字节状态机上的实现思路与 4 组新向量的期望事件序列。
- CR-05-14（fixture 重建）/ CR-05-18（查询计划向量）：`ev_db_index_necessity.py` 中的两条查询与 `EXPLAIN QUERY PLAN` 断言写法可直接参考。
- CR-05-01/02/03（判据缺陷）：`ev_oracle_probes.py` 的 P1/P2/P6 即回归检查项。
