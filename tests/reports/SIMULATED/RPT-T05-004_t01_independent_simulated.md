# RPT-T05-004 — T-01（STM32）独立测试报告（验收前置条件履行，SIMULATED）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T05-004 |
| **执行者** | Agent 05（独立测试义务：REVIEW_M2-001 §5 T-01 行"仅余 Agent 05 独立测试"） |
| **被测对象** | T-01 STM32 固件——宿主 harness（产品 C 源 + stub 替身，同一份协议实现源码） |
| **日期** | 2026-12-02 |
| **基线** | UART_PROTOCOL v1.2.0 / 官方向量集 1.2.0（已 ACCEPTED）/ DATA_SCHEMA v1.2.1 |
| **模式** | **SIMULATED**（无硬件） |
| **状态词汇** | 仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE |
| **隔离原则** | Agent 01 目录只读；我的 exe 输出到仓库外 stage（杀软曾隔离 host_tests 新 exe）；Agent 01 的 runner 仅被执行未修改 |

## 1. 结论

| 步骤 | 结果 | 证据 |
|---|---|---|
| 宿主 harness 重建（MSVC cl /W4 /utf-8 /O2，产品源 11 个 .c + harness.c + stub_target.c） | **PASS**：0 error；11 条警告（C4100×8/C4210/C4996 等 stub 类提示，非协议路径；Agent 00 复核口径同源）；**exe 恰 184,832 字节** | `tests/reports/SIMULATED/t01_indep_run_a05/a05_t01_build.log` |
| 二进制同源性 | **184,832 B = Agent 00 重建值 = 交付值**（三方字节级一致） | 同上 + RPT-T01-002 §5.1 |
| 官方向量集 1.2.0 全量（TV-CRC 8 + TV-FRAME 24，Agent 01 runner） | **PASS：total=32 PASS=32 FAIL=0** | `t01_indep_run_a05/a05_t01_vectors_report.md` |
| ——TV-CRC-001 验签 | PASS：C 实现 0x4B37，selftest=0 | 同上 |
| ——TV-FRAME-021~023（回扫） | 全 PASS | 同上 |
| ——TV-FRAME-016（ADR-0005 J1 sanctioned 映射） | PASS（runner 断言传输环视角 bo=0；产品接收环计 1 次溢出事件——裁决口径如实记录于报告 Notes） | 同上 |
| ——TV-FRAME-024（已知局限） | PASS；首喂 length_errors=**37**（参考 37，精确一致） | 同上 |
| 命令套件（run_cmd_tests.py：UART §4.4/§4.5/§7 + MQTT §8 + DATA_SCHEMA §1/§5） | **PASS：total=21 PASS=21 FAIL=0** | `t01_indep_run_a05/a05_t01_cmd_report.md` |

**总判定：T-01 独立测试 PASS（32/32 + 21/21，与 Agent 01 整改报告及 Agent 00 复核戳完全一致）。** 验收标记权在 Agent 00——REVIEW_M2-001 §5 T-01 行的剩余条件就此履行。

## 2. 方法与命令（可复现）

```bash
# 1) 重建（产品源清单按 RPT-T01-002 §5.1；含 sensors/sensor.c——messages.c 依赖
#    sensor_status_str，首次编译 LNK2019 后补入，如实记录）
call vcvars64 && cl /nologo /W4 /utf-8 /O2 <11 个产品 .c> harness.c stub_target.c ^
     /Fe:C:\Windows\TEMP\t05_indep\a05_t01_harness.exe      # cwd = host_tests

# 2) 官方向量集（Agent 01 runner，只读消费 tests/vectors/**）
python -I -B run_vectors.py --exe <stage>\a05_t01_harness.exe --out <stage>\a05_t01_vectors_report.md
# 3) 命令套件
python -I -B run_cmd_tests.py --exe <stage>\a05_t01_harness.exe --out <stage>\a05_t01_cmd_report.md
```

独立观察（非缺陷，如实记录）：
1. 首次编译 LNK2019（缺 sensor.c）——runner 文档（RPT-T01-002 §5.1）源清单未列 `sensors/sensor.c`，属**文档清单遗漏**（非代码缺陷）；补入后 0 error。
2. /W4 下 11 条警告（C4100 未用参数/C4210/C4996 fopen 安全提示）——均出自 stub/宿主台，非产品协议源；与 Agent 00 "/utf-8 零告警"口径的差 = 告警等级基准（Agent 00 记录的 66 条 C4819 修复后，其复核以产品源零告警计）。不构成整改要求，登记为观察。
3. Keil 目标 Clean Build 未重跑（Agent 00 已两次独立复现 0/0，REVIEW_M1-001 §2/§9；宿主与目标同源，本测试对象为宿主协议实现，重复 Keil 构建不增加独立信息量）——如 Agent 00 认为需要第三方 Keil 复跑，另行安排（NOT_RUN，非本报告范围）。

## 3. HARDWARE 项

全部 NOT_RUN（无板卡；R9 overrun 注入实测挂 M1/M3 硬件窗口——RPT-T01-003 口径不变）。

## 4. 变更记录

| 版本 | 日期 | 变更 |
|---|---|---|
| 1.0.0 | 2026-12-02 | 首版：T-01 独立测试 PASS——重建 exe 184,832 B（三方同源），官方 1.2.0 向量 32/32 + 命令套件 21/21；登记 2 条独立观察（文档清单遗漏 sensor.c、/W4 stub 警告 11 条） |

— Agent 05，2026-12-02
