# RPT-T04-002 — T-04R 界面配色与控件尺寸刷新交付报告

| 项 | 值 |
|---|---|
| **Task ID** | T-04R（界面配色与控件尺寸刷新，Agent 00 派工 2026-12-08） |
| **Owner** | Agent 04 |
| **Dependencies** | 无新增依赖；T-03 公共 API 不变 |
| **日期** | 2026-12-08 |
| **任务书** | `docs/agents/tasks/TASK_04_UI_REFRESH.md` |
| **状态词汇** | 仅 NOT_RUN / PASS / FAIL / NOT_APPLICABLE；全部测试 **SIMULATED**（offscreen 渲染 + 单元/冒烟测试，无硬件依赖——本项目界面本身无 HARDWARE 项） |
| **验收声明** | 外观验收权在用户，代码/测试复核权在 Agent 00；本报告不自行宣布验收通过 |

## 1. 修改文件清单（完整）

**新增（4）**：
- `desktop/qt-app/src/presentation/theme/Theme.h`
- `desktop/qt-app/src/presentation/theme/Theme.cpp`
- `desktop/qt-app/src/presentation/theme/theme.qss`
- `desktop/qt-app/src/presentation/theme/theme.qrc`

**修改（12 代码 + 1 构建 + 截图）**：
- `desktop/qt-app/src/presentation/CMakeLists.txt`（主题目标接入，未动根构建文件）
- `desktop/qt-app/src/main.cpp`（+1 include，+1 行 `theme::apply(&app)`）
- `desktop/qt-app/src/presentation/MainWindow.cpp`
- `desktop/qt-app/src/presentation/widgets/PageFeedback.cpp`
- `desktop/qt-app/src/presentation/widgets/LineChartWidget.h`（+`setLineColor` 声明与成员）
- `desktop/qt-app/src/presentation/widgets/LineChartWidget.cpp`
- `desktop/qt-app/src/presentation/pages/DashboardPage.cpp`
- `desktop/qt-app/src/presentation/pages/DevicesPage.cpp`
- `desktop/qt-app/src/presentation/pages/HistoryPage.cpp`
- `desktop/qt-app/src/presentation/pages/CommandsPage.cpp`
- `desktop/qt-app/src/presentation/pages/EventsPage.cpp`
- `desktop/qt-app/src/presentation/pages/SettingsPage.cpp`
- `desktop/qt-app/src/presentation/demo/screenshot_tool.cpp`（截图工具与产品同主题）
- `desktop/qt-app/tests/tst_presentation_widgets.cpp`（renderSmoke 断言随曲线主色更新，见 §6）
- `desktop/qt-app/src/presentation/docs/screenshots/`（8 张 PNG 全部覆盖：01_dashboard / 02_devices / 03_history / 03_history_queried / 04_commands / 05_events / 05_events_queried / 06_settings）

**未触碰**：`business/**`、`infrastructure/**`、部署位 `desktop/qt-app/build/`、全部页面头文件（仅 `LineChartWidget.h` 增加了内部组件方法）、`PageServices`、类名、信号与槽、函数签名（现有签名零变化；`LineChartWidget::setLineColor` 为内部组件**新增**方法，不改变既有签名）。

## 2. 实现说明

1. **唯一主题来源**（任务 §2-1）：
   - `theme/theme.qss`：应用级样式表，`main.cpp` 中 `theme::apply(&app)` 一次装载（字体 + QSS）。静态外观（窗口/卡片/导航/按钮/输入框/表格表头/状态栏/滚动条/提示气泡）全部由 QSS 选择器承担，选择器锚点为 objectName（`cardFrame`/`cardValue`/`pageTitle`/`hintLabel`/`connLabel`/`errorLabel`/`statsLabel`/`gateReason`/`primaryButton`/`liveList`/`navList` 等）。
   - `theme/Theme.h`：颜色角色 `constexpr QRgb` 常量 + `c(QRgb)` 工厂。**必须**在 C++ 取色的三处使用它：① `LineChartWidget` 全部绘制颜色；② `PageFeedback` 的 severity/deviceState/commandStatus 状态色（表格项前景、覆盖层文字）；③ `OverlayLabel::showText` 动态文字色（底色/字号/内边距改由 QSS `OverlayLabel` 规则提供）。
   - 随状态变色的控件改用 **QSS 动态属性选择器** + `theme::setPropertyState()`（值变化才 unpolish/polish）：连接指示 `conn=up/down`、错误行 `isInfo`、入库计数 `alert`、发送闸门 `gate=ok/warn`、卡片数值 `dataState=normal/invalid/error/online/offline/unknown`、命令卡标题 `cmdState=pending/success/fail/timeout`。属性选择器需要宿主 objectName → 上述 objectName 即此用途。
   - 尺寸助手：`theme::styleTable()`（行高 32px ≥30 + 交替行）、`theme::styleNavList()`（导航项 sizeHint 46px ≥44——QSS 对 `::item` 的 height 支持不可靠，故走代码保证）。
2. **字体**（§4）：`QFont("Microsoft YaHei UI", 11)` 应用级统一；缺字体时 Qt 自动回退。
3. **尺寸落地**（§4）：按钮 `min-height:36px; padding:4px 18px`（QSS）；输入/下拉/日期 `min-height:34px`；表格行高 32px；导航项 46px；卡片圆角 8px；页面内容边距 16px、间距 8/16（8 的倍数）；卡片数值 22pt 加粗（QSS）；页面标题 14pt 加粗（`pageTitle`）。Dashboard 顶部新增"仪表盘"页标题（其余五页原有标题统一挂 `pageTitle`）。
4. **曲线配色**（§3 角色）：Dashboard 三条曲线按指标分色——温度=主色 `#003153`、湿度=`#3E7CA6`、光照=`#B5651D`（`LineChartWidget::setLineColor`，新增内部方法）；历史页曲线=主色。
5. **R1 达成方式**：批量移除约 40 处散落 `setStyleSheet` 与全部十六进制字面量；§6-1 自检见 §5。

## 3. 实际采用的颜色角色表（与任务书 §3 的差异）

| 用途 | 任务书值 | 实际值 | 差异 |
|---|---|---|---|
| 主色（导航背景/主按钮/页面标题/表头/第一条曲线） | `#003153` | `#003153` | 一致 |
| 主色悬停 | `#0B4A70` | `#0B4A70` | 一致 |
| 主色按下/导航当前项 | `#00243D` | `#00243D` | 一致 |
| 主色上的文字 | `#FFFFFF` | `#FFFFFF` | 一致 |
| 窗口背景 | `#E5DDD7` | `#E5DDD7` | 一致（冻结基色未动） |
| 卡片/输入框/表格底色 | `#F6F1ED` | `#F6F1ED` | 一致 |
| 边框/分隔线/网格线 | `#CFC3BA` | `#CFC3BA` | 一致 |
| 正文文字 | `#003153` | `#003153` | 一致 |
| 次要文字 | `#4A5A67` | `#4A5A67` | 一致 |
| **成功、设备在线** | `#1E7A3C` | **`#1B7038`** | **加深**（对比度不足，见 §4；命令"成功"与设备"在线"同用此色） |
| **警告、命令等待中** | `#9A6200` | **`#825400`** | **加深**（同上；超时亦用此色，与等待中同色——靠文字区分，任务 §3"不能只靠深浅"允许） |
| 错误、设备离线 | `#B3261E` | `#B3261E` | 一致 |
| 第二/三条曲线 | `#3E7CA6` / `#B5651D` | 同 | 一致（图形非文字，信息性对比度 4.04 / 3.87，满足可视需求） |

**新增派生色（任务书未列，均为 QSS 内的辅助底色）**：默认按钮悬停 `#EFE6E0`、默认按钮按下/禁用底 `#E5DDD7`（=窗口色复用）、表格交替行 `#F1E9E3`、滚动条滑块悬停 `#4A5A67`（=次要色复用）、提示气泡底=卡片色（rgba 205 透明度）、表头分隔线 `#0B4A70`（=悬停色复用）。无独立新色值。

## 4. 文字对比度计算（WCAG 2.x 相对亮度，判据 ≥4.5:1）

计算脚本：四舍五入至两位小数；正文/次要文字在其**实际出现**的所有背景上取最差值。

| 前景（角色） | 背景 | 对比度 | 判据 |
|---|---|---|---|
| 正文 `#003153` | 卡片 `#F6F1ED` | **11.97** | PASS |
| 正文 `#003153` | 窗口 `#E5DDD7` | **10.01** | PASS |
| 次要 `#4A5A67` | 卡片 / 窗口 / 交替行 | **6.35 / 5.31 / 5.93** | PASS |
| 白 | 主色 / 悬停 / 按下-导航选中 | **13.43 / 9.43 / 15.91** | PASS |
| 成功（任务书原 `#1E7A3C`） | 卡片 / 交替行 / 窗口 | 4.80 / **4.48 ✗** / **4.01 ✗** | 触发加深 |
| 成功（实际 `#1B7038`） | 卡片 / 交替行 / 窗口 | **5.47 / 5.12 / 4.58** | PASS |
| 警告（任务书原 `#9A6200`） | 卡片 / 交替行 / 窗口 | 4.54 / **4.25 ✗** / **3.80 ✗** | 触发加深 |
| 警告（实际 `#825400`） | 卡片 / 交替行 / 窗口 | **5.82 / 5.44 / 4.87** | PASS |
| 错误 `#B3261E` | 卡片 / 交替行 / 窗口 | **5.83 / 5.45 / 4.87** | PASS |
| 禁用按钮文字 `#4A5A67` | 禁用底 `#E5DDD7` | 5.31 | PASS |
| 曲线 2/3（图形，非文字） | 卡片 | 4.04 / 3.87 | 信息性 |

加深依据：成功/警告文字同时出现在**交替行**（表格状态列）与**窗口底**（横幅、闸门说明原布局）上，任务书原值在此两底上 <4.5；属任务 §3 允许的"派生色微调"，已在 §3 列出。另将命令闸门说明改为**卡片底胶囊**样式（`QLabel#gateReason`），使状态文字恒落在 ≥4.5 的底色上。

## 5. 任务 §5"不能变的东西"逐项检查（结论表）

| 项 | 结论 | 依据 |
|---|---|---|
| 函数签名/信号槽/PageServices/类名不变 | **PASS** | 仅新增内部组件方法 `setLineColor`；grep 复核无签名变更 |
| 界面层不直接访问 MQTT/SQL | **PASS** | 本任务未新增任何 infrastructure include（M2 Gate 边界保持；IngestStats 例外语于 CR-T03-7 既有批准范围，本次未触碰） |
| 不引入第三方库、不用 Qt Charts | **PASS** | 仅 Qt 自带资源系统（qrc）+ QPainter |
| 单位恒显示；无效样本≠0；曲线不画 0 | **PASS** | 逻辑零改动（仅颜色）；截图 01 显示"无效"+文字说明；曲线断线逻辑（buildSegments/decimate）未触碰，`tst_presentation_widgets` 全过 |
| 命令四态可辨 | **PASS** | 文字（等待中/成功/失败/超时）+ 颜色双通道；等待中/超时同色但文字与详情行区分 |
| 离线/pending 时发送按钮禁用并显示原因 | **PASS** | 闸门逻辑零改动；胶囊样式后原因文字仍清晰（截图 04） |
| 空数据/加载中/错误三态提示 | **PASS** | OverlayLabel 机制不变，配色走主题常量 |
| 状态栏计数（收/丢弃/入库/失败） | **PASS** | 逻辑零改动；alert 态红字属性化（截图未含状态栏——DemoShell 不渲染 QStatusBar，由 `gui_smoke`/`broker_smoke` 真机窗口覆盖，运行正常） |
| 不改部署位 | **PASS** | 全部构建/截图在 junction 构建目录，`desktop/qt-app/build/` 零触碰 |

## 6. 构建命令及结果（SIMULATED）

配方 B（junction；CMakeLists 变更经 junction regen 规避坑位④），补 `-DSIO_BUILD_UI_TOOLS=ON` 重建截图工具：

```bat
cd /d D:\BuildRequire
cmake -G Ninja -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH=D:/BuildRequire/Qt/6.11.2/msvc2022_64 ^
      -DSIO_BUILD_UI_TOOLS=ON -S qtapp_src -B Qt/_src/qtapp-build
cmake --build Qt/_src/qtapp-build --parallel 8
```

结果：configure OK；build **0 错误 0 告警**（/W4 /permissive- /utf-8；零告警基线保持）。日志：会话临时区 `/tmp/t04r_build*.log`（可按上述命令复现）。

## 7. 测试命令及结果（SIMULATED）

```bat
set SIO_REPO_ROOT=E:\Cache\RemoteStore\基于STM32的物联网数据采集上位机系统
D:\BuildRequire\Qt\Tools\CMake_64\bin\ctest.exe --output-on-failure ^
    --test-dir D:\BuildRequire\Qt\_src\qtapp-build
```

结果：**15/15 全 PASS（exit=0）**——含 `gui_smoke`（真实加载新 QSS 的 headful 启动冒烟）与 `broker_smoke`（完整应用含主题的 33 s 冒烟），`tst_presentation_widgets` 全过。

**测试侧唯一改动**：`tst_presentation_widgets::renderSmoke` 的曲线像素断言随主色更新（`#1f6feb`→`#003153` 特征：`blue>70 && red<40 && green<80`，扫描起点跳过同色标题区 y≥30）——断言强度不降（仍验证"曲线上有主题色像素"）。

**R1 自检**：`grep -rnE "#[0-9A-Fa-f]{6}" --include=*.cpp --include=*.h pages MainWindow.cpp widgets` → **零匹配**（theme/、demo/、docs/ 之外）。

## 8. 验收标准自评（R1–R7）

| 编号 | 判据 | 04 侧自评 | 留给复核方 |
|---|---|---|---|
| R1 | 主题外无写死 hex | **PASS**（§5/§7 自检） | Agent 00 复跑 grep |
| R2 | 配色符合 §3；两基色被使用 | **PASS**（§3 表；两基色大量使用） | 用户看实际效果 |
| R3 | 尺寸/字体符合 §4 | **PASS**（QSS/助手常量即依据） | 用户看实际效果 |
| R4 | Release 0 错 0 警 | **PASS** | Agent 00 复跑 |
| R5 | 15 项测试全过 | **PASS** | Agent 00 复跑 |
| R6 | Broker 连接后行为一致 | **NOT_RUN**（04 无活 Broker；`broker_smoke` 覆盖应用启动+连接路径） | Agent 00 实测 |
| R7 | 六页 100% 截图齐全 | **PASS**（8 张已覆盖 screenshots/，offscreen SIMULATED） | 用户查看 |

125% 缩放：控件均按"最小高度+统一字体"构造，理论上无截断/重叠；**未实测**（NOT_RUN），交由用户在真机确认。

## 9. 未解决问题（交 Agent 00 裁决）

| # | 事项 | 建议 |
|---|---|---|
| U-1 | QSS 微调箭头（SpinBox/ComboBox 的 CSS 三角形）在 100% 渲染偏小（截图 06 可见端口/Keep Alive 的上下箭头很小） | 观感项；若用户不满意，可换 `::down-arrow { image: url(...) }` 加两枚小图标进主题资源（不影响 R1） |
| U-2 | 仪表盘顶部新增"仪表盘"页标题（布局空间允许） | 属外观新增；若不需要可一键移除（DashboardPage.cpp 两行） |
| U-3 | `DashboardPage` 卡片最小高度 92→112、行高 32、内容边距 16 后，小窗口（<720px 高）下仪表盘需滚动 | QMainWindow 主尺寸 1180×760 未变；答辩投影场景无影响，记录备查 |
| U-4 | 无 | — |

## 10. 风险

- QSS 属性选择器依赖 `setPropertyState` 重抛光——若未来新增动态状态漏调用，表现为"颜色不刷新"（功能性无碍，视觉缺陷级）。
- 字体依赖 `Microsoft YaHei UI`（Win10/11 自带）；非 Windows 或删字体环境自动回退，无功能影响。
- `Q_INIT_RESOURCE` 采用与 `infrastructure/MigrationRunner.cpp` 相同的全局命名空间模式（匿名命名空间触发 C5046，已在实现时修正）。

## 11. 声明

本报告为 Agent 04 交付记录；**T-04R 的 ACCEPTED 由 Agent 00 在代码复核（R1/R4/R5）+ 用户外观验收（R2/R3/R7）+ 实测（R6）全部完成后标记**；部署位 `desktop/qt-app/build/` 由 Agent 00 在验收通过后同步。

## 12. 第二批整改与用户追加指示（2026-12-08，Agent 00 复核 REVIEW_T04-002 后）

**性质**：外观整改第二批；**按 Agent 00 指示本批次未构建、未测试，由 Agent 00 统一执行**——§8 中 R4/R5 因此回到 NOT_RUN（待 00 复跑），R6 不变。

### 12.1 Agent 00 复核整改（REVIEW_T04-002 §3）
| 编号 | 事项 | 落实 |
|---|---|---|
| D-1 | `pages/EventsPage.cpp` 第 225/245/267 行 `QColor(0x6b, 0x77, 0x86)` → `theme::c(theme::kTextSecondary)` | **已改**（3 处）。根因：首批 R1 自检 grep 只匹配 `#RRGGBB` 字符串形式，漏了 `QColor(0x…)` 数字形式——对应 00 的"搜索要完整"教训；本批次已对 presentation 全量做**两种形式**复扫（`QColor(0x` 与 `#RRGGBB`），theme/docs/demo 之外均归零 |
| D-2 | 主按钮禁用态文字不可读（原 `#CFC3BA` 底 + `#E5DDD7` 字 ≈1.7:1） | **已改**：`QPushButton#primaryButton:disabled` → 底 `#E5DDD7` + 文字 `#4A5A67`（**5.31:1**），与默认按钮禁用态外观一致 |

### 12.2 用户追加指示（2026-12-08 口头，任务书 TASK_04_UI_REFRESH 尚未更新——偏差记录，任务书属 Agent 00 所有权）
| # | 指示 | 落实 |
|---|---|---|
| U-A | 卡片、输入框、表格的底色背景色改成 `#E5DDD7` | `theme.qss`：`cardFrame` / 输入框四件套 / `QComboBox` 弹出列表 / `QTableWidget`（交替行 `#F1E9E3` 保留，状态文字在其上 ≥4.5）/ `liveList` / 闸门胶囊；`Theme.h kCard` 常量同步 → `0xE5DDD7`（曲线图 plot 底随常量自动变更）。**连带统一**：默认按钮底同步改 `#E5DDD7`（按钮与输入框同排出现，保留米色会割裂；如用户不要此连带，回退 theme.qss 两条规则即可） |
| U-B | 字体默认使用微软雅黑 | `Theme::appFont()`：`"Microsoft YaHei UI"` → **`"Microsoft YaHei"`（微软雅黑）**，正文 11pt 不变 |

**米色 `#F6F1ED` 的仅存两处**（用户指示未含，作浮层与内容区分）：状态栏底、QToolTip 底（均带注释）。

### 12.3 颜色角色表增量（覆盖 §3 相应行）
| 用途 | 原值（首批） | 现值 | 来源 |
|---|---|---|---|
| 卡片/输入框/表格底色 | `#F6F1ED` | **`#E5DDD7`**（=kWindow） | 用户指示 U-A |
| 默认按钮底 / 悬停底 / 按下底 | `#F6F1ED` / `#EFE6E0` / `#E5DDD7` | **`#E5DDD7` / `#DCCFC3`（新增派生）/ `#CFC3BA`（复用边框色）** | U-A 连带 |
| 应用字体 | Microsoft YaHei UI 11pt | **Microsoft YaHei（微软雅黑）11pt** | 用户指示 U-B |
| 成功/警告 | `#1B7038` / `#825400` | 不变 | §4 对比度加深维持 |

### 12.4 对比度更新（底色统一为 #E5DDD7 后；计算方法同 §4）
| 前景 | 背景 `#E5DDD7` | 判据 |
|---|---|---|
| 正文 `#003153` | **10.01** | PASS |
| 次要 `#4A5A67` | **5.31** | PASS |
| 成功 `#1B7038` | **4.58** | PASS |
| 警告 `#825400` | **4.87** | PASS |
| 错误 `#B3261E` | **4.87** | PASS |
| 禁用主按钮文字 `#4A5A67` | **5.31** | PASS（D-2 落点） |
| 悬停按钮文字 `#003153` | `#DCCFC3` 上 **8.80** | PASS |
| 交替行 `#F1E9E3`（成功/警告/错误/次要） | 5.12 / 5.44 / 5.45 / 5.93 | PASS |

### 12.5 连带修正（底色统一后的可辨性）
- `LineChartWidget` 悬停读数框：底=plot 底（同为 `#E5DDD7`）后改靠**边框**（`kBorder`）保持可辨。
- `demo/screenshot_tool.cpp`：DemoShell 底色显式=主题窗口色（plain QWidget 默认调色板偏冷灰，保证截图代表性）。

### 12.6 截图状态
`docs/screenshots/` 当前 8 张为**第一批外观**（米色卡片+YaHei UI），对本批次已过时——待 Agent 00 构建测试通过后，由 00 或其授权方重跑 `ui_screenshot_tool --out <screenshots 目录>` 覆盖（工具已在 junction 构建中启用 `SIO_BUILD_UI_TOOLS=ON`）。

### 12.7 本批次修改文件（增量）
`pages/EventsPage.cpp`（D-1，3 处）、`theme/theme.qss`（D-2 + U-A 连带）、`theme/Theme.h`（kCard 常量与注释）、`theme/Theme.cpp`（字体）、`widgets/LineChartWidget.cpp`（读数框边框）、`demo/screenshot_tool.cpp`（外壳底色）。未构建、未测试、未触碰部署位。

