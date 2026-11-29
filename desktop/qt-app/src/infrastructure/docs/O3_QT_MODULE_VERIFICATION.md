# O3 记录 — Qt 6 + Qt MQTT + SQLite driver 兼容性验证（M0 遗留项 / 风险 R1 / G11）

| 项 | 值 |
|---|---|
| **记录 ID** | REC-T03-O3-001 |
| **义务来源** | M0_GATE_REVIEW §6 O3；风险登记册 R1（qtmqtt 非随附模块）；G11 |
| **执行人** | Agent 03 |
| **日期** | 2026-11-28 |
| **结论** | **PASS**——Qt 6.11.2（msvc2022_64）+ 自构建 Qt6Mqtt 6.11.2 + QSQLITE（SQLite 3.53.4）全链路构建、运行、测试通过 |

## 1. 环境实测清单

| 组件 | 版本/路径 | 验证方式 |
|---|---|---|
| Qt | **6.11.2** msvc2022_64（`D:\BuildRequire\Qt\6.11.2\msvc2022_64`） | Qt6ConfigVersion / modules/*.json |
| 编译器 | MSVC **19.52.36725**（VS2026 18.10.2 工具集 14.52.36725，x64）+ Windows SDK 10.0.28000.0 | `cl /?`；Mqtt.json 记录 Qt 模块本身由同代编译器（19.51/19.52 系）构建 |
| CMake / Ninja | 3.30.5 / 1.12.1（Qt Tools 自带） | cmake --version |
| **Qt6Mqtt** | **6.11.2，自构建**（官方 tag `v6.11.2`，code.qt.io/qtmqtt.git；编译器 MSVC 19.51.36260，见 modules/Mqtt.json） | git log `12144d3 Update dependencies on '6.11.2'`；构建/安装日志 `D:\BuildRequire\Qt\_src\build-logs\` |
| QSQLITE driver | qsqlite.dll/qsqlited.dll（随 kit）；运行时 **SQLite 3.53.4** | `SELECT sqlite_version()`（harness report.json environment） |
| MQTT-over-WebSocket | qtmqtt 构建时 Qt6WebSockets 缺失 → 该传输自动禁用（**不影响 TCP broker 路径**，本项目用 TCP 1883） | configure.log 提示 + 安装清单无 WS 组件 |

### Qt MQTT 安装位置（对 kit 的增补）

安装到 Qt kit 内（`D:\BuildRequire\Qt\6.11.2\msvc2022_64\`）：`bin/Qt6Mqtt.dll`、`lib/Qt6Mqtt.*`、`include/QtMqtt/**`、`lib/cmake/Qt6Mqtt(-Private)`、`mkspecs/modules/qt_lib_mqtt*.pri`、`modules/Mqtt.json`。完整清单见构建树 `install_manifest.txt`。**回退方式**：删除上述文件即可（不影响 kit 自带组件）；源码树保留在 `D:\BuildRequire\Qt\_src\qtmqtt-6.11.2`（v6.11.2，官方 tag 校验）。

> 说明：项目基线写"Qt 6.0"。Qt 6.0.x 已 EOL 且在线安装器不再提供；本机可用 kit 为 6.11.2。Qt 6 大版本内源码兼容承诺覆盖本项目使用的 API 面（Widgets/Sql/Network/Core + std::optional/QDateTime），未使用任何 6.0 之后新增的接口。**该偏差已作为待裁决项列入 RPT-T03-001（Agent 00 确认或以 ADR 追认）**。

## 2. 验证证据（全部可复跑）

| 验证 | 命令/位置 | 结果 |
|---|---|---|
| qtmqtt 独立构建 | `cmake -G Ninja -DCMAKE_PREFIX_PATH=<kit> -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF` + build + install（VS2026 vcvars x64） | exit 0；Qt6Mqtt.dll 产出并安装 |
| MqttClient API 冒烟 | QMqttClient::setCleanSession(true)/setProtocolVersion(MQTT_3_1_1)/subscribe(filter,1)/publish(topic,payload,1,false) 编译链接并运行 | qt_app.exe 冒烟：MQTT 服务启动、配置掩码日志、连接尝试与退避重连日志正常（Broker 未部署时按策略退避，非崩溃） |
| SQLite driver | 全部仓储测试（迁移/写入/查询/事务）经 QSQLITE 执行 | ctest 7/7 PASS；PRAGMA 四项（WAL/NORMAL/FK/busy_timeout=5000）逐项断言 |
| 查询计划 | EXPLAIN QUERY PLAN（分页/曲线/事件/命令） | 全 SEARCH 无 SCAN（60000×3 批量） |
| WAL + 异常退出 | tst_wal_recovery：子进程持续提交，父进程 kill 后重开 | integrity_check ok、foreign_key_check 空、已提交前缀完好、journal_mode 仍 wal、可继续写 |
| 产品版 TV-DB | harness_tvdb_product（--impl product 桥） | **14/14 PASS**（1.0.0 向量 + v1.2 裁决覆盖，报告见 `docs/reports/TVDB_PRODUCT/`） |

## 3. 环境工程备忘（复现构建必读）

1. **中文路径 × MSVC 环境**：在 vcvars 环境下，中文绝对路径作为 `-S/-B` 参数曾触发 cmake 启动崩溃（0xC0000409，无输出）；规避：`cd` 到工程目录后用相对路径，或经 Python `subprocess(shell=True)` 传递（后者为本次实际用法，脚本 `D:\BuildRequire\Qt\_src\run_qtapp.py`）。
2. **cmake 编译器探测崩溃规避**：统一显式 `-DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl`（隐式探测在同一环境崩溃；显式后 try_compile 正常）。
3. **工具集必须用 14.52**：vcvars 默认 14.51 会让 Qt 6.11 的 `qtmochelpers.h` 模板报上百个 constexpr 错误；14.52.36725 与 Qt 构建同代，全部正常。
4. **MSVC 19.52（preview）解析缺陷**：一行式 `QFile f(QLatin1String(<constexpr const char*>))` 误判对象类型（C2228）；字面量或两步构造正常。MigrationRunner 已用两步写法规避并注释。
5. **静态库 qrc**：资源挂在 `iot_infrastructure` 上时必须 `Q_INIT_RESOURCE(infra_migrations)`（MigrationRunner 内），否则链接器裁剪资源对象，测试可执行报"迁移脚本不存在"。
6. **增量构建 regen 崩溃**：仓库内 build 目录一旦触发 ninja `--regenerate-during-build`（CMakeLists 变更等），会以内嵌中文绝对路径重跑 cmake → 崩溃 0xC0000409（同①）。规避：ASCII junction（`mklink /J D:\BuildRequire\qtapp_src <qt-app 目录>`）后经 junction configure/build；junction 构建跑 ctest 前须设 `SIO_REPO_ROOT` 环境变量指向真实仓库根——**cmake 的 `get_filename_component(... REALPATH)` 实测不解析 Windows junction**（`..` 先被词法归一越过 junction 根），故编译期宏与 cmake 侧解析均不可用，只有测试进程的运行时环境变量生效（`tests/CMakeLists.txt` 有注释说明）。
7. 构建/测试完整命令见 `docs/API_USAGE.md` §构建与测试（配方 A=审查复现 / 配方 B=增量开发）。

## 4. 对 M0 Gate 的输入

- O3 判据"构建产物 + 驱动版本记录"满足：产物 = `iot_infrastructure.lib` + `qt_app.exe` + 7 个测试可执行；驱动版本 = SQLite 3.53.4（运行时）、QtMqtt 6.11.2、Qt 6.11.2、MSVC 19.52.36725。
- R1（qtmqtt 缺失）状态建议：**已缓解/关闭**（自构建路线实证 + 复现步骤与源码留存）。
- R5（WAL 异常退出）状态建议：**部分验证**——进程级 kill 恢复 PASS（SIMULATED）；OS 崩溃/断电级仍属 HARDWARE/Soak，NOT_RUN。
