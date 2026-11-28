# Tests — Agent 05 测试资产

**所有权：** Agent 05（QA & Test Engineer）| **向量集版本：** 1.2.0（与协议 v1.2 同号；REVIEW_T05-001 CR-05 整改完成） | **状态词汇：** NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE

## 目录结构

```
tests/
├── vectors/            # TV-* 测试向量集（TEST_PLAN v1.1 规范；六域全覆盖）
│   ├── README.md       #   向量文件格式规范与索引
│   ├── TV-CRC/         #   CRC 验签 0x4B37、范围、字节序（8 条）
│   ├── TV-FRAME/       #   帧层：分片/粘连/噪声/坏CRC/五计数器/超时/回扫重同步（24 条）
│   ├── TV-PAYLOAD/     #   六类 payload 校验/位宽上限/整数字面量（39 条）
│   ├── TV-MQTT/        #   envelope 必填矩阵/schema_version/限频/幂等范围/LWT/看门狗（37 条）
│   ├── TV-CMD/         #   命令矩阵 1001–1006/ESP 顺序/缓存/串行/时序（25 条）
│   └── TV-DB/          #   迁移/幂等/UPSERT/仅ok入库/复合主键/查询计划（19 条）
├── runners/
│   └── run_vectors.py  # 向量执行器 → report.json + report.md
├── db_fixture/
│   └── migration_001_reference.sql  # 测试 fixture（非产品代码；产品迁移属 Agent 03）
├── qt/                 # Qt 测试骨架（NOT_RUN；待 Agent 03/04 交付）
├── scripts/
│   └── integration_mqtt.py  # 集成场景（Broker 重启/重复/乱序；待 O2）
└── reports/
    ├── latest/         # 最近一次 run_vectors.py 输出
    ├── SIMULATED/      # 正式 SIMULATED 报告（RPT-T05-001 + 附件）
    └── deferred_tests.json  # 已声明未执行清单（强制 NOT_RUN）
```

## 快速使用

```bash
# 执行全部向量（SIMULATED；输出 JSON+MD 双报告）
python -I -B tests/runners/run_vectors.py

# 单域 / TV-DB 切换产品实现（Agent 03 交付后）
python -I -B tests/runners/run_vectors.py --domain TV-CRC
python -I -B tests/runners/run_vectors.py --impl product
```

模拟器见 `tools/simulators/README.md`。

## 规则（约束力重申）

1. 向量与实现不符：先判定文档缺陷（ADR→Agent 00）或实现缺陷（缺陷流程）；**禁止为通过测试私改向量或协议**。
2. 模拟器结果一律标注 SIMULATED，不冒充硬件结果；未执行的测试必须 NOT_RUN（`deferred_tests.json` 统一管理）。
3. 跨模块断言以协议文档 v1.1 为唯一权威；带 `interpretation` 的向量对应报告 Q 清单，Agent 00 裁决后随向量集升版回填。
4. 本目录不存放凭据；集成脚本凭据经环境变量传入。
