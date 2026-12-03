# RPT-T05-005 — T-02（ESP8266）独立测试报告（验收前置条件履行，SIMULATED）

| 项 | 值 |
|---|---|
| **Report ID** | RPT-T05-005 |
| **执行者** | Agent 05（独立测试义务：REVIEW_M2-001 §5 T-02 行"仅余 Agent 05 独立测试"） |
| **被测对象** | T-02 ESP8266 网关固件——宿主四二进制（与 ESP 相同的 src/core C++ 产品源） |
| **日期** | 2026-12-02 |
| **基线** | MQTT/UART/DATA_SCHEMA v1.2.x / 官方向量集 1.2.0（已 ACCEPTED）/ ADR-0004 修正案 A1/A2/A3 |
| **模式** | **SIMULATED**（无硬件、无真实 ESP；EMQX 未涉及——宿主层不依赖 Broker） |
| **状态词汇** | 仅 NOT_RUN / PASS / FAIL / BLOCKED / NOT_APPLICABLE |
| **隔离原则** | Agent 02 目录只读（build_host_tests.py/run_tv_adapter.py 被执行未修改；build/ 内产物为脚本自身工作目录行为） |

## 1. 结论

| 步骤 | 结果 | 证据 |
|---|---|---|
| 宿主四二进制重建（build_host_tests.py：gw_host_tests / parser_cli / payload_cli / cmd_cli，MSVC /std:c++17 /utf-8） | **PASS：[OK] all host binaries built**（ArduinoJson 依赖就位；编译输出无本项目 error） | `tests/reports/SIMULATED/t02_indep_run_a05/a05_t02_combined_output.txt`（本次重跑并存档 stdout） |
| 单元断言套件（gw_host_tests.exe，含 A1/A2/容差修复回归） | **PASS=237 FAIL=0** | 同上 |
| ——024 判定内嵌点 | `first-feed length_errors=37 (judgement: >0, reference 37)`（与官方向量参考值一致） | 同上 |
| 官方向量集 1.2.0 适配器全量（run_tv_adapter.py：TV-FRAME 24 + TV-PAYLOAD 39 + TV-CMD 25） | **PASS=84 FAIL=0 SKIP(NA)=4**（SKIP = TV-CMD-015~018 Qt 命令生命周期域，ESP 无此对象——口径经 Agent 00 受理） | 同上 |
| ——TV-CMD-023（幂等缓存重发同 message_id + LRU 16） | PASS（data 池重构后的关键语义） | 同上 |
| ——TV-CMD-024（时序 4200<5000 常量） | PASS | 同上 |
| ——TV-CMD-025（串行丢弃） | PASS | 同上 |

**总判定：T-02 独立测试 PASS（237/0 + 84/0/4NA，与 Agent 02 整改报告 RPT-T02-003 及 Agent 00 复核戳、Agent 01 互审时点复跑三方完全一致）。** 验收标记权在 Agent 00——REVIEW_M2-001 §5 T-02 行的剩余条件就此履行。

## 2. 方法与命令（可复现）

```bash
cd firmware/esp8266/tests/host
python -I -B build_host_tests.py        # 四二进制重建（vcvars 经脚本内部字符串命令加载）
./build/gw_host_tests.exe               # 单元套件 → PASS=237 FAIL=0
python -I -B run_tv_adapter.py          # 官方 1.2.0 适配器 → PASS=84 FAIL=0 SKIP(NA)=4
```

适配器口径（经 Agent 00 REVIEW_M2-001 R2 受理的映射，未改向量、未弱化断言）：error_must_include 中文短语→英文正则 PHRASE_MAP；TV-PAYLOAD-038 mqtt_data 层等价映射；TV-CMD worker→产品完成路径 + message_id one-shot 注入；TV-CMD-015~018 → NOT_APPLICABLE（ESP 不实现 Qt 侧对象）。

独立观察（非缺陷，如实记录）：
1. 单元套件与适配器对官方向量集 1.2.0 的断言值（含 024 参考 37、023 缓存语义、024 时序常量表）与我方 ACCEPTED 的向量集逐点一致。
2. ESP 目标固件 `pio run` 构建未重跑（Agent 00 已独立复现 SUCCESS RAM 74.0%=60,596 B 逐字节一致，REVIEW_M2-001 §R2 证据；宿主与 ESP 共享同一 src/core 源，本测试对象为宿主协议实现）——如需第三方 pio 复跑另行安排（NOT_RUN，非本报告范围）。

## 3. HARDWARE 项

维持 NOT_RUN/BLOCKED 登记（RPT-T02-002 H-01～H-13；H-12 挂 ADR-0004 A3 实测门——正常连接态空闲堆 <12 KB 实测后才能调阈值；H-13 R12 环溢出）。

## 4. 变更记录

| 版本 | 日期 | 变更 |
|---|---|---|
| 1.0.0 | 2026-12-02 | 首版：T-02 独立测试 PASS——宿主四二进制重建 + 单元 237/0 + 官方 1.2.0 适配器 84/0/4NA，三方基线一致 |

— Agent 05，2026-12-02
