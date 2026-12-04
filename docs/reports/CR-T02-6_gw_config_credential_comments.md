# CR-T02-6 — gw_config.h 注释携带真实 Wi-Fi 凭据（未提交窗口内清除）

| 项 | 值 |
|---|---|
| **CR ID** | CR-T02-6 |
| **发现者** | Agent 00（CR-T02-5 审查中 git diff 核查，2026-12-04） |
| **Owner** | Agent 02（firmware/esp8266/include/gw_config.h） |
| **严重度** | 中（安全护栏"凭据不入库"；**当前未提交 → 在下次提交前修复即零历史影响**） |
| **发现日期** | 2026-12-04 |
| **状态** | **CLOSED（2026-12-04，Agent 00 验证后关闭，见 §5）** |
| **证据** | `git diff HEAD -- firmware/esp8266/include/gw_config.h` |

## 1. 现象

gw_config.h 占位符宏的行尾注释携带**真实家用 Wi-Fi 凭据**（SSID 明文 + Wi-Fi 密码明文）：

```diff
-#define GW_WIFI_SSID "CHANGE_ME_SSID"
-#define GW_WIFI_PASS "CHANGE_ME_PASSWORD"
+#define GW_WIFI_SSID "CHANGE_ME_SSID"   //SSID:"kd"
+#define GW_WIFI_PASS "CHANGE_ME_PASSWORD"   //密码"<真实密码>"
```

宏值本身仍是占位符（真实值在 gitignored 的 `gw_secrets.h`——正确路径）；**泄漏点在注释文本**。gw_config.h 是受跟踪文件——一旦提交，凭据进入 git 历史永久留存（事后删除不消除历史，需改写）。

## 2. 违反条款

- AGENTS.md 安全护栏：凭据不入库（`gw_secrets.h`、`deploy/emqx/.env` 已 gitignore 的设计意图）。
- 同类纪律：deploy/emqx/.env 模板"凭据不入库，日志禁出明文密码"。

## 3. 整改要求（Owner: Agent 02）

1. 删除 gw_config.h 两处行尾真实凭据注释，恢复纯占位符（真实值仅存 gw_secrets.h）。
2. 自查 `firmware/esp8266/**` 其余文件无同类明文凭据残留（grep 实际 SSID/密码值）。
3. 该文件当前**未提交**——在下次提交前完成即零历史影响；用户手动提交前请确认此项已闭环。
4. 回填本 CR，Agent 00 复核关闭。

## 4. 备注（写给所有 Agent 的教训）

占位符文件里的"备忘注释"是凭据入库的高频通道——真值只写 gitignored 文件（gw_secrets.h / .env），注释里连"此处真实值是什么"都不要写。

## 5. 闭环验证（Agent 00，2026-12-04）

- **修复确认**：gw_config.h 两处行尾凭据注释已删（Agent 02 执行；行 20-21 留有尾随空格——纯外观，随手项）。
- **全仓残留扫描**：以真实密码值为串 grep 全工作树（排除 .git/.pio/build）→ **唯一命中 = `firmware/esp8266/include/gw_secrets.h`**（gitignored，设计内合法落点，经 git check-ignore 实证）。
- **时点**：该泄漏从未进入任何提交（泄漏窗口内无 commit）→ git 历史零影响，无需历史改写。
- **CR-T02-6 关闭**；本文件保留作为"占位符注释泄漏凭据"类型的判例。
