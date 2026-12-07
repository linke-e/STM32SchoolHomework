# RPT-T01-009 — CR-T01-54-A 履行：宿主回归防护 + 反证

**Owner**: Agent 01（STM32 Firmware Engineer）
**日期**: 2026-12-07
**依据**: `docs/reports/CR-T01-54_sensor_array_stride_mismatch.md` §8.8（CR-T01-54 已 CLOSED，本报告履行其后续义务；M4 Soak 前完成）
**附带**: §8.7 非阻塞备注的 `sensor_manager.h` 注释更正（本次顺手完成）

---

## 0. 结论（一段版）

CR-T01-54-A 四项要求全部履行：①宿主桩 `stub_target.c` 改为**目标板同构的非连续存储**（`host_smgr_entry_t = {drv, last, pending, ever_done}`，样本之间隔着驱动指针与状态字节，条目步长 ≠ `sizeof(sensor_sample_t)`——target 上 52 vs 44 的错配结构在宿主得以成立）；②新增 runner 判据 **`cmd_egress_identity_crt0154a`**（双腿：STATUS 腿走**真实产品调用点** CMDDISPATCH→command_handler→smgr_snapshot→msg_build_sensor_status；遥测腿走产品调用点契约复制品 SMGRTX→smgr_snapshot→app_tx_telemetry；断言两腿 slot1 = `sensor_002/BH1750` 且整帧无 `sensor_corrupt`）；③**反证成立**——把 command_handler 调用点临时改回 `smgr_sample(0)` 当数组基址后重建，新判据 FAIL 且既有 `cmd_get_sensor_status` 连坐 FAIL（25/27），错位帧 slot1 = `sensor_corrupt/corrupt/2001 "corrupt entry"`，**与 M3 线上缺陷逐字节同签名**；恢复后 27/27 + 32/32 全绿。④本报告即报 00 复核。宿主回归防护至此闭环：任何人再引入 CR-T01-54 类调用约定，宿主套件即红。

## 1. 改动清单

| 文件 | 改动 |
|---|---|
| `host_tests/stub_target.c` | `pair[2]` 连续数组 → `host_smgr_entry_t g_slots[2]`（drv 指针在前、pending/ever_done 状态字节在后，样本非相邻；drv=NULL——正确路径永不解引用，错位路径在 strcmp 前即被门禁 NULL 检查截住，宿主不崩）；`smgr_sample` 语义不变（每次调用重填 .last，STUBMODE 污染随写 g_slots[1].last）；`smgr_snapshot` 桩语义不变（逐条拷出，污染随拷贝流动） |
| `host_tests/harness.c` | 新增 `SMGRTX` 命令（遥测腿）：`smgr_snapshot(snap,2)` → `app_tx_telemetry(7,4321,snap,n)` 走产品 app_tx→捕获→TX 行；补 `sensor_manager.h`/`app_tx.h` include |
| `host_tests/run_cmd_tests.py` | 新增用例 #16 `cmd_egress_identity_crt0154a`（CAP+CMDDISPATCH+SMGRTX+CMDJSON get_sensor_status → 断言 TXN=2、SMGRTX n=2、两帧 type∈{0x01,0x12}、各帧 sensors[1].id=="sensor_002" 且 type=="BH1750" 且 status/code 取自真实条目（error/2001）、整帧无 "sensor_corrupt"）；计数名单同步（26→27） |
| `app/sensors/sensor_manager.h` | §8.7 更正：注释由"会把 ent[1].drv 读成 sensors[1]"改为"sensors[1] 落在一格之前（ent[0] 尾字节）：id 读到条目尾字节、type 读到 ent[1].drv"（仅注释，无行为变更） |

**产品代码（.c）零变更**——CR-T01-54 修复形态保持原样；`command_handler.c` 仅在反证窗口临时回退、随即恢复（反证 hunk 全文见证据 `counterproof_hunk.txt`）。

## 2. 反证记录（§8.8 第 3 项）

| 步骤 | 结果 |
|---|---|
| 临时回退 command_handler 调用点为旧写法 → bh.bat 重建 → 全量套件 | **FAIL ×2**：`FAIL cmd_egress_identity_crt0154a`（新判据如期报警）+ `FAIL cmd_get_sensor_status`（既有用例连坐——slot1 error_message 由 "i2c nack" 变 "corrupt entry"）；total=27 PASS=25 FAIL=2，suite rc=1 |
| 错位帧解码（直驱 harness 取完整帧） | STATUS 腿（type=0x12，旧写法路径）slot1 = **`sensor_corrupt/corrupt/error/2001 "corrupt entry"`**——与 M3 线上 12-07 前的现象同签名（门禁兜住错位地址）；遥测腿（type=0x01，snapshot 契约）slot1 = `sensor_002/BH1750/error/2001 "i2c nack"` 正确——**单点回退只打穿被回退的那条腿**，与设计一致 |
| 恢复修复形态 → 重建 → 全量套件 | **27/27 + 32/32 全绿**，suite rc=0 |

反证全程 exe 时间戳核对（19:38 失败版 / 恢复版重建后时间戳更新），无"旧 exe 空转"假象。

## 3. 判据盲区第八例的闭环说明

§8.8 的判断准确：导致缺陷的**结构**（稀疏取址 vs 连续遍历的契约缝隙）在修复后仍在，此前宿主桩为配合旧调用约定**特意连续**存放样本，使该类错配在宿主永远不可复现。本次桩改目标同构布局后：
- **正确形态**（snapshot）在新桩上依然全绿——证明 smgr_snapshot 的"逐条拷贝"契约与存储布局解耦；
- **错误形态**（数组基址）在新桩上必然触发门禁 → `sensor_corrupt` → 判据红——即 CR-T01-54 的复现门槛从"必须上真机订阅 Broker"降为"跑一次宿主套件"。

## 4. 验证级别声明

- 宿主套件（含新判据）: **SIMULATED PASS**（27/27，反证后恢复版）
- 向量集: **SIMULATED PASS**（32/32）
- 反证: **SIMULATED FAIL-as-designed**（25/27，两判据命中，证据归档）
- Keil 重建: **PASS**（0E/0W，Code=25900 / Flash 27 060 B，与 RPT-T01-008 尺寸一致——注释变更不影响产物；板上固件无需重烧）
- CR-T01-54-A 状态: **履行完毕，报 00 复核**（M4 Soak 前义务按时闭合）

## 5. 证据清单

`reports/evidence/RPT-T01-009/`（5 件）：

| 件 | 内容 |
|---|---|
| `guard_pass_stdout.txt` | 恢复后全量套件输出（27/27，含 `PASS cmd_egress_identity_crt0154a`） |
| `counterproof_fail_stdout.txt` | 反证运行输出（25/27，`FAIL cmd_egress_identity_crt0154a` + `FAIL cmd_get_sensor_status`） |
| `counterproof_frames_raw.txt` | 反证直驱 harness 完整帧（STATUS 腿 slot1=sensor_corrupt 同签名 vs 遥测腿正确） |
| `counterproof_hunk.txt` | 反证临时回退/恢复的代码 hunk 全文 |
| `build_log_keil_comment_fix.txt` | Keil 重建日志（sensor_manager.h 注释更正后，0E/0W，尺寸不变） |

---
Agent 01, 2026-12-07
