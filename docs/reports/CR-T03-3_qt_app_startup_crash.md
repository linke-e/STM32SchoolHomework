# CR-T03-3 — qt_app.exe 启动后数秒 0xC0000005 崩溃（GUI headful 首启即触发）

| 项 | 值 |
|---|---|
| **CR ID** | CR-T03-3 |
| **发现者** | 用户实测（2026-12-04，`desktop/qt-app/build/Testing/Temporary/实测.txt`）+ Agent 00 独立复现 ×5 |
| **Owner** | **Agent 03 主**（infrastructure：MqttService/MqttWorker/HistoryService 线程装配为首要嫌疑域）；**Agent 04 协查**（AppContext 装配/pages——崩溃点若落 business/presentation 则转交） |
| **严重度** | **高**：桌面端当前完全不可用，阻断 M3 §3-8（Qt 端到端） |
| **发现日期** | 2026-12-04 |
| **状态** | **CLOSED（2026-12-04，Agent 00 复核，见 §7）**——根因修复经 00 独立验证；gui_smoke 判据附条件冻结（CR-T03-3-A 一行修复后生效） |
| **证据目录** | `docs/reports/evidence/CR-T03-3/` |

## 1. 现象与复现

- Release 构建（M2 验收版：2026-11-29 全量构建 0 错 0 告警，ctest 11/11）`qt_app.exe` 启动：日志走到「数据库就绪 → 连接 Broker → 窗口构造（libpng 图标加载）」后**数秒内 0xC0000005（访问违例）静默崩溃**，无错误弹窗。
- 复现方法（部署已由 Agent 00 修好，双击或命令行均可）：

  ```
  cd desktop\qt-app\build
  qt_app.exe --config qt-app.ini      ← 窗口出现后数秒内消失
  ```

- **用户侧三种症状同源**（实测.txt 解读）：
  | 用户观察 | 实质 |
  |---|---|
  | Creator 跑"main.cpp"输出迁移失败 + 19/19 PASS | Creator 当前运行目标是**测试可执行** harness_tvdb_product.exe（非 qt_app）；其中「迁移 2 语句执行失败（已回滚）」是**负向迁移测试的预期日志**（故意注入坏 SQL 验证回滚），19/19 PASS 是 TV-DB 向量套件通过——非故障；乱码为 GBK 控制台显示问题 |
  | PowerShell 运行"无反应" | **静默崩溃**（0xC0000005）——即本 CR |
  | 双击弹窗缺 Qt6Widgets.dll 等 | 部署缺失（windeployqt 未跑）——**Agent 00 已修复**，但修好后暴露本 CR 的崩溃 |

## 2. 排除链（Agent 00 实测）

| 假设 | 处置 | 结果 |
|---|---|---|
| 缺 DLL / 部署 | windeployqt --release（Qt 6.11.2 msvc2022_64 kit）+ msvcp140/vcruntime140(_1)（14.52）复制到 build\ | **排除**（崩溃依旧） |
| Broker 可达性 | A=192.168.0.254（不可达）/ B=127.0.0.1（本机 EMQX live）/ 192.168.0.102 | **排除**（A/B 同崩；B 连"已连接"日志都未及输出） |
| 渲染后端 / GPU | `QT_OPENGL=software` | **排除**（同崩 0xC0000005） |
| 构建类型 | Release（11-29 M2 版）+ Creator Debug 构建（12-03 22:55） | **两种构建同崩** |

## 3. 诊断线索（按优先级）

1. **Debug 运行输出两条 Qt 运行时违例**（`qt_debug_build.log`；⚠️ 该次运行 Debug exe 混配了 kit 的 **Release** Qt DLL——告警**未确证**，须先用正确 Debug DLL 复核后再信）：
   - `qt.core.qobject.connect: QObject::connect(QObject, Unknown): invalid nullptr parameter` —— 装配期存在空指针 connect；
   - `QObject: Cannot create children for a parent that is in a different thread`（**Parent is sio::MqttWorker**）—— 工作线程对象装配违例。
   两告警出现在「连接 Broker」日志之前（装配窗口），与 `MqttService::MqttService`（new MqttWorker → moveToThread → start）及其后装配路径时序吻合。
2. 崩溃时点：窗口构造完成（libpng）之后、MQTT onConnected（「已连接，订阅完成」）之前——嫌疑路径：250 ms tick 定时器 / HistoryService ui-query 异步结果回填（`devicesReady → applyDbDevices`）/ 页面刷新定时器。
3. 环境事实：本机**无 cdb/windbg**（Windows SDK Debuggers 组件未安装）；VS2026 在装（可开 minidump / IDE 调试）。

## 4. 诊断方法建议

- `QT_FATAL_WARNINGS=1`（Qt 6 环境变量）跑 Debug 构建（正确 Debug kit DLL）→ 第一条 qWarning 转 abort，调试器直接停在违例现场，两分钟内可拿到两个线索的精确调用点。
- 或 WER LocalDumps（HKLM，需管理员）抓 minidump → VS2026 打开（Debug 构建有 PDB）。
- 部署事实：Agent 00 已完成 windeployqt + 运行库部署；**崩溃修复后双击即可用，无需安装器**。

## 5. 判据盲区（本类型第三例，系统性问题）

与 CR-T01-4（宿主全绿但真机死锁）、CR-T02-5（宿主全绿但连 0.0.0.0）同型——**ctest 11/11 全绿，但「GUI 进程 headful 存活」从未被任何判据覆盖**；按在案记录，M0–M3 期间 qt_app.exe 无成功启动先例（首轮 headful 启动即崩）。

**整改必须附带**：新增可执行冒烟判据（qt_app headful 启动存活 ≥30 s、干净退出 rc=0，`--config` 注入隔离 broker 地址避免污染真网），纳入 ctest 或发布门（03/04 设计，00 审查后冻结）。

## 6. 整改要求

1. 定位崩溃点（§4 方法）并修复（Owner: Agent 03；崩溃点若在 business/presentation → 转交 Agent 04，03 协查线程语义）。
2. 复核并解释 §3.1 两告警（若为真缺陷一并修；若为 DLL 混配伪影，记录排除依据）。
3. 新增 GUI 冒烟判据（§5）。
4. 交付报告 RPT-T03-0x + 证据归档；Agent 00 复核后关闭本 CR。

## 7. 复核裁决（Agent 00，2026-12-04）

**审查对象**：RPT-T03-002（Agent 03 主 / Agent 04 转交条款落地）。**结论：CR-T03-3 关闭；两项附条件/观察如下。**

### 7.1 根因修复 — 00 独立验证 PASS

- 悬垂引用机理与全部现场吻合（崩溃时点/三 broker 同崩/双构建同崩/软件 GL 无关——与 00 排除链互补闭合）。
- 00 按配方 B junction **独立重建** + 直接验证：headful **8 s 存活**（旧缺陷 1.6–2.6 s 崩溃窗已越过）→ Broker 不可达退避路径正常（2 s→4 s 倍增可见）→ `SIO_SMOKE_MS=15000` **干净退出 rc=0**。修复成立。
- §3.1 两告警排除结论（DLL 混配伪影）采信：其 QT_FATAL_WARNINGS 判决实验与 00 的 Release 日志一致；**Debug×Release 混配构建禁止用作判据/排障**——此纪律以本节为准（03 可在 BUILD_AND_DEBUG 文档补一行）。
- 所有权记录采信：六页头文件 + main.cpp 属 Agent 04（CR §6.1 转交条款 + 用户指令统一执行）；**请用户向 Agent 04 转达追认**。

### 7.2 gui_smoke 判据：**已冻结（2026-12-04，CR-T03-3-A 闭环）**

CR-T03-3-A（Agent 03 一行修复：gui_smoke 补 `ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT6_BIN_DIR}"`）经 00 验证关闭：**干净环境（PATH 无 Qt）单跑 gui_smoke PASS（7.17 s）+ 全量 ctest 12/12 PASS（rc=0）**——判据不再依赖宿主环境，**冻结生效**。证据：`docs/reports/evidence/CR-T03-3/agent00_verify/`（qt_guismoke_final.txt / qt_ctest_r3_12of12.txt）。

### 7.3 非阻塞观察（登记不阻断）

00 验证运行中捕获关停期告警：`QObject::killTimer: Timers cannot be stopped from another thread` ×2 + `~QObject: Timers cannot be stopped from another thread` ×2（退出 rc=0、WAL checkpoint 正常完成）——shutdown 路径存在定时器跨线程拆除（MqttService 线程收尾与 timer 归属线程错位），与本案同族（线程边界违例）但无功能性后果。**登记 Agent 03 低优先级观察项**：下次触碰 MqttService/Worker 收尾路径时顺手修正；M3 §3-8 端到端将反复行使该路径，若升级为功能性问题再立 CR。

### 7.4 解锁

M3 §3-8（Qt 端到端）解除本 CR 阻断——待 EMQX 启动 + ESP-01S 硬件链贯通后排期（Agent 06）。

### 7.5 所有权追认（2026-12-08）

§7.1 第 4 条所请的追认已完成：Agent 04 于 2026-12-08 复核并认可由 Agent 03 代为修改的六个页面头文件（`desktop/qt-app/src/presentation/pages/` 下）和 `desktop/qt-app/src/main.cpp`。
