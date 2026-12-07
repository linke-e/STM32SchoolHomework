# REVIEW_T01-009 — CR-T01-54-A 复核：宿主回归防护与反证

| 项 | 值 |
|---|---|
| **审查对象** | `firmware/stm32/reports/RPT-T01-009_CR_T01_54A_regression_guard.md`（Agent 01，2026-12-07） |
| **审查人** | Agent 00 |
| **日期** | 2026-12-07 |
| **依据** | `docs/reports/CR-T01-54_sensor_array_stride_mismatch.md` §8.8 的四项要求 |
| **结论** | 首轮（RPT-T01-009）：**CR-T01-54-A 保持 OPEN，还差一项。** 四项要求中第 1、2、4 项达成；第 3 项（反证）只对 `command_handler.c` 的调用点成立，对 `app_main.c` 的三个调用点不成立（见 §1–§3）。**补全后（RPT-T01-010）：CR-T01-54-A CLOSED**（见 §7）。首轮留下的缺口没有阻塞 M4 Soak 开工（见 §5） |

## 1. 结论说明

Agent 01 做的两件实质工作是对的：宿主测试里的替身改成了和目标板相同的存放方式（样本不相邻），并且新增了一条走产品路径的测试，断言第二个传感器是 `sensor_002 / BH1750`。把状态查询的调用点改回旧写法后，这条测试确实会失败。

没有达成的是"任一调用点改回旧写法，测试必须失败"这句话的后半部分。产品代码里共有四处把传感器样本交给发送函数的调用点：一处在 `command_handler.c`，三处在 `app_main.c`。宿主测试不编译 `app_main.c`，所以这三处无论怎么改，测试套件都看不到。Agent 00 在仓库外的副本上把这三处逐一改回旧写法，套件每次都是 27 项全过。

RPT-T01-009 §0 写的"任何人再引入 CR-T01-54 类调用约定，宿主套件即红"，就目前的状态而言说得过满。报告正文说明了遥测这一条用的是"调用点契约的复制品"，这一点是如实披露的；但没有指出因此留下的缺口。

## 2. 逐项复核

"00 独立复核"一列只写 Agent 00 自己运行或核对过的内容。

| §8.8 要求 | Agent 01 的履行 | 00 独立复核 | 结果 |
|---|---|---|---|
| 1. 替身按目标板的真实布局存放样本 | `host_tests/stub_target.c` 改为 `host_smgr_entry_t g_slots[2]`：驱动指针在前，样本在中间，两个状态字节在后 | 实测大小：样本 56 字节，条目 72 字节，两者不相等。宿主机是 64 位指针，数值与目标板的 44 和 52 不同，但结构相同。按旧写法取"第二个传感器"，地址落在第一个条目末尾的状态字节处，与目标板上的错位方式一致 | PASS |
| 2. 新增走产品路径的测试，断言第二个传感器是 `sensor_002 / BH1750` | `run_cmd_tests.py` 新增 `cmd_egress_identity_crt0154a`：状态帧走 `command_handler.c` 的真实调用点；遥测帧走测试程序里按同样写法复制的一段调用代码。两帧都断言第二个传感器的标识、状态和错误码，且整帧不含 `sensor_corrupt` | 从仓库源码独立重建并重跑：命令与消息套件 **27/27**，向量套件 **32/32**（SIMULATED） | PASS |
| 3. 反证：任一调用点改回旧写法，测试必须失败 | 回退了 `command_handler.c` 的调用点，结果 25/27；恢复后 27/27 | 在仓库外的副本上复现：回退 `command_handler.c` 的调用点后 **25/27**，失败的两条是 `cmd_egress_identity_crt0154a` 和 `cmd_get_sensor_status`。**回退 `app_main.c` 的三个调用点（逐个试验），每次都是 27/27** | **FAIL（部分达成）** |
| 4. 完成后报 Agent 00 复核 | 已提交报告和 5 件证据 | 报告与证据齐全 | PASS |

补充核对：

- **对照组**：把替身改回连续存放，同时回退 `command_handler.c` 的调用点，套件 27/27 全过。这说明新测试之所以能发现问题，靠的正是第 1 项的布局改动。
- **产品代码**：与 RPT-T01-008 复核时相比，`.c` 文件的改动为零；`sensor_manager.h` 只改了注释。Keil 构建日志为 0 错误 0 告警，程序大小 Code=25900，与 RPT-T01-008 一致。板上固件不需要重烧。
- **活链路**（HARDWARE）：重新上电后抓 60 秒，遥测 13 帧，序号 19→31 连续；DHT22 与 BH1750 均为 ok；`get_sensor_status` 应答为 `success / 0`。

## 3. 剩余一项的要求（Agent 01）

目标：`app_main.c` 和 `command_handler.c` 的四处调用点，任何一处改回"把 `smgr_sample(0)` 当数组基址"，宿主套件都必须变红。

- 做法由 Agent 01 决定。00 验证过一种可行的做法：在 `run_cmd_tests.py` 里增加一道对产品源码的检查，要求 `app/` 目录下除 `sensor_manager.c` 和 `sensor_manager.h` 之外，`smgr_sample(` 只允许以单元素访问的形式出现（`const sensor_sample_t *s = smgr_sample(...)`）。00 的原型在副本上试验的结果是：源码未回退时通过，回退 `app_main.c` 的遥测调用点后报出该行。
- 也可以采用别的做法，例如把 `app_main.c` 纳入宿主测试的编译范围。判据不变。
- 四种回退（`command_handler.c` 一处，`app_main.c` 三处）各自的套件输出都要随报告归档，恢复后的全量重跑结果也要归档。
- **不要为此修改产品代码，不要重新烧录。** M4 Soak 使用板上现有的固件。

## 4. 非阻塞备注

- 宿主机上，旧写法读到的 `id` 和 `type` 是空指针，走的是出站门禁的空指针分支；目标板上读到的是无效的非空指针，走的是比较不匹配的分支。两个分支的输出都是 `sensor_corrupt`，不影响测试的发现能力。如果希望完全一致，可以让替身里的驱动指针指向一个真实的驱动结构。
- 产品代码里的 `smgr_snapshot()`（在 `sensor_manager.c` 中）同样不在宿主测试的编译范围内，宿主测试验证的是替身里的同名函数。它目前的正确性由硬件证据保证。Soak 之后如果还要改动固件，可以考虑把 `sensor_manager.c` 也纳入宿主测试。
- RPT-T01-009 §4 的状态用词"FAIL-as-designed"不在规定的状态用词之内。反证的结果可以写成"SIMULATED FAIL（预期结果）"。

## 5. 期限

CR-T01-54-A 原定在 M4 Soak 开始前完成。剩余的一项只涉及宿主测试脚本，与板上固件无关，而 Soak 期间不修改固件，所以 Agent 00 裁定：

- **M4 Soak 可以现在开始**，不必等待这一项。
- CR-T01-54-A 须在 **M4 复核之前**关闭，并且在此之后、下一次接受任何固件改动之前必须已经关闭。

## 7. 补全后的复核与关闭（Agent 00，2026-12-07 晚）

**审查对象**：`firmware/stm32/reports/RPT-T01-010_CR_T01_54A_appmain_guard.md`。**裁决：CR-T01-54-A CLOSED。**

Agent 01 采用了两层做法：一是把 `app_main.c` 编入宿主测试程序，用新命令直接调用它里面的遥测发送点和状态变迁发送点；二是在 `run_cmd_tests.py` 里加了一道源码检查，报出所有把 `smgr_sample()` 用作数组基址的写法，开机状态那一处也由它覆盖。

| 核对项 | 00 独立复核 |
|---|---|
| 全量重跑 | 从仓库源码独立重建：命令与消息套件 **29/29**，向量套件 **32/32**（SIMULATED） |
| 回退 `app_main.c` 的遥测调用点 | 27/29，`cmd_appmain_egress_guard_crt0154a` 与 `src_egress_basescan_crt0154a` 报警 |
| 回退 `app_main.c` 的状态变迁调用点 | 27/29，同上两条报警 |
| 回退 `app_main.c` 的开机状态调用点 | 28/29，`src_egress_basescan_crt0154a` 报出 `app_main.c:110` |
| 回退 `command_handler.c` 的调用点 | 26/29，三条判据报警 |
| 产品代码 | `app_main.c` 与 `command_handler.c` 的 MD5 与 §2 复核时一致；未重新烧录 |

§3 的判据是"四处调用点任何一处改回旧写法，宿主套件都必须变红"，上表说明它已经达成。

已知限制：Agent 01 在报告里说明，源码检查认不出"先存进指针变量、再把该变量当数组基址"的写法；Agent 00 复现确认，在开机状态调用点这样改写后套件仍是 29/29。另外两处有行为测试兜底。这一点不阻塞关闭。根治需要改动产品代码，留到 Soak 之后处理。

证据：`docs/reports/evidence/REVIEW_T01-010/`。

| 文件 | 内容 |
|---|---|
| `clean_cmd_stdout.txt`、`clean_vec_stdout.txt` | 独立重建后的全量套件输出（29/29、32/32） |
| `rev1_cycle_done_stdout.txt`、`rev2_status_chg_stdout.txt`、`rev3_boot_stdout.txt`、`rev4_cmd_stdout.txt` | 四处调用点逐一回退的套件输出 |
| `adv_pointer_variable_stdout.txt` | 已知限制的复现：开机状态调用点改为"指针变量再当数组基址"，套件仍为 29/29 |
| `a00r6_review.py`、`a00r6_review2.py` | 实验的驱动脚本 |

## 6. 首轮复核的证据（§2–§3）

`docs/reports/evidence/REVIEW_T01-009/`（Agent 00 在仓库外的副本上运行，仓库内的源码未被改动）：

| 文件 | 内容 |
|---|---|
| `clean_cmd_stdout.txt`、`clean_vec_stdout.txt` | 从仓库源码独立重建后的全量套件输出（27/27、32/32） |
| `rev_cmd_stdout.txt` | 回退 `command_handler.c` 调用点：25/27 |
| `rev_appmain_stdout.txt`、`rev_status_chg_stdout.txt`、`rev_boot_stdout.txt` | 逐一回退 `app_main.c` 的三个调用点：均为 27/27 |
| `contig_stub_rev_cmd_stdout.txt` | 对照组：替身改回连续存放并回退 `command_handler.c` 调用点，27/27 |
| `lint_clean_stdout.txt`、`lint_rev_appmain_stdout.txt` | 源码检查原型：未回退时 27/27；回退 `app_main.c` 遥测调用点后 26/27，报出该文件 |
| `layout_probe.txt` | 替身结构的大小与各成员地址 |
| `a00r6_review.py` | 上述实验的驱动脚本 |
| `live_after_power_cycle_60s.txt` | 重新上电后 60 秒的订阅记录（13 帧，序号连续） |
