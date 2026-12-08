# Qt 上位机部署说明（qt_app.exe）

**版本基准**：M3Finished（9491926）+ CR-T03-7 配置路径修复（工作区）；Windows 10/11 x64。
**维护者**：Agent 06（deploy/** 义务）；适用场景：答辩演示机 / 干净环境部署。

## 1. 部署包清单

```
qt_app.exe                 主程序
Qt6*.dll                   Core/Gui/Widgets/Mqtt/Network/Sql/Svg
D3Dcompiler_47.dll         ANGLE 渲染
platforms/qwindows.dll     平台插件
data/telemetry.db          SQLite 库（首启自动创建，可空分发）
qt-app.ini.example         配置示例（见 §2；**程序不读本目录的 ini**——须复制到 §2 所述的 %LOCALAPPDATA%\stm32-iot\qt-app\ 才生效；凭据不入库）
```

生成方式（源码机）：
```bash
cd desktop/qt-app/build
windeployqt --release --no-translations qt_app.exe   # 注意：须先设 VCINSTALLDIR 或在 VS 环境
```
已知告警：`Cannot find Visual Studio installation directory`——不影响 Qt DLL 部署，但 **MSVC 运行库（vcruntime140.dll 等）须另行确认**（干净机器缺它时程序无法启动，报"找不到 VCRUNTIME140.dll"）。

## 2. 配置文件（qt-app.ini）

**读取位置（无 `--config` 时）**：`%LOCALAPPDATA%\stm32-iot\qt-app\qt-app.ini`
（Qt `AppConfigLocation` 在 Windows 的实测解析；每用户独立，不漫游。）

**最小内容示例**：
```ini
[broker]
host=192.168.0.102
port=1883
username=desktop_app
password=<deploy/emqx/.env 的 DESKTOP_PASSWORD>

[reconnect]
initialMs=1000
multiplier=2
maxMs=30000

[database]
path=data/telemetry.db

[command]
timeoutMs=5000

[logging]
level=info
; file= 留空或不写 → 默认落 %LOCALAPPDATA%\stm32-iot\qt-app\logs\qt-app.log
```

**三种提供配置的方式**（缺一即用其一）：
1. 把 qt-app.ini 放到 `%LOCALAPPDATA%\stm32-iot\qt-app\`（推荐，双击启动即用）；
2. 启动带 `--config <ini路径>` 显式指定（多配置并存/测试用）；
3. 环境变量注入凭据：**同时提供四个** `SIO_BROKER_HOST` / `SIO_BROKER_PORT` / `SIO_BROKER_USERNAME` / `SIO_BROKER_PASSWORD`——缺任一个（或 PORT 非 1–65535 整数）都会报"配置错误"并在文案中**指出缺/无效的是哪一个**；四个齐全时程序不读 INI 直接以环境变量启动（CI/现场场景，凭据不入盘）。

**找不到配置文件时的行为**：启动即弹出**"配置错误"**对话框并退出（不静默回退默认值），弹窗正文含：
- 完整期望路径（如 `C:\Users\<user>\AppData\Local\stm32-iot\qt-app\qt-app.ini`）；
- 三种处置（同上 1/2/3）；
- 错误码 5003（ConfigInvalid）。

**database/path 语义**：相对路径一律按**可执行文件目录**解析（CR-T03-7 根因修复，与工作目录无关）——双击/快捷方式/命令行各自启动都写同一份库。

## 3. 启动方式

| 场景 | 命令 |
|---|---|
| 标准部署（ini 已在 %LOCALAPPDATA%） | 双击 `qt_app.exe` 或 `qt_app.exe` |
| 显式配置 | `qt_app.exe --config <ini路径>` |
| 查看命令行帮助 | `qt_app.exe --help` |

**注意事项**：
- **不要同时运行两个实例**（SQLite 库与 MQTT clientId 冲突）。
- 控制台窗口默认不显示（GUI 程序）；排障看 `%LOCALAPPDATA%\stm32-iot\qt-app\logs\qt-app.log`。
- Broker 地址禁用 localhost/127.0.0.1（R7：须用局域网 IP，网关与 PC 分属两机）。

## 4. 部署验证清单

- [ ] 双击启动无"配置错误"弹窗（= ini 就位）
- [ ] 无 Windows 缺 DLL 弹窗（= 运行库齐全）
- [ ] 界面设备页显示 `stm32_001` 且在线（= Broker 连接 + 订阅正常）
- [ ] Dashboard 出现实时温湿度/照度（= 遥测入库）
- [ ] data/telemetry.db 存在且 telemetry_messages 增长（= 持久化正常）
- [ ] 命令页下发 `set_sampling_interval` 返回 success（= 命令链路）
