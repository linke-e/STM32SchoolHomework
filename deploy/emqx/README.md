# 本地 EMQX 部署说明

| 项 | 值 |
|---|---|
| **固定版本** | **`emqx/emqx:6.3.3`**（Docker 镜像，2026-11-29 由 Agent 06 实测；镜像标签、Dashboard/API、ACL 形式均按本版本验证，见 [docs/reports/RPT-T06-001_emqx_o2.md](../../docs/reports/RPT-T06-001_emqx_o2.md)） |
| **部署形态** | Docker Desktop（Windows 宿主机）docker compose |
| **端口** | 1883（MQTT TCP，ESP/Qt 连接）、18083（Dashboard 管理，仅本机） |
| **认证** | password_based + built_in_database（bcrypt）；无匿名（冒烟实证：匿名 rc=5 / 错误凭据 rc=4） |
| **授权** | file 授权器，规则内联自 `conf/acl.conf`（6.3.3 无 path 字段，由 bootstrap 注册）+ 兜底 no_match=deny（冒烟实证） |
| **版本选择依据** | EMQX 6.x 不再发布 Windows 安装包（GitHub Releases 无 Windows 资产），本机无 Erlang 工具链，源码构建不可行；Docker 官方镜像为 deploy 规则允许的形态。6.3.3 为发布时最新稳定版。**变更镜像标签 = 重跑 O2 验证** |

## 1. 目录结构

```
deploy/emqx/
├── docker-compose.yml      # 版本固定、端口、持久化、健康检查、授权兜底 env
├── conf/acl.conf           # ACL 规则权威文本（bootstrap 读取注册；Dashboard 改规则会被 data/ 遮蔽）
├── scripts/bootstrap_emqx.py   # 幂等引导：Dashboard 密码轮换 + 认证器 + 业务用户 + file 授权器注册 + 授权校验
├── scripts/mqtt_smoke_test.py  # 认证 + ACL 冒烟（纯标准库 MQTT 3.1.1 客户端，13 用例）
├── .env.example            # 凭据模板（复制为 .env 后填写；.env 不入库）
└── .gitignore
```

### 1.1 EMQX 6.3.3 与 5.x 文档习惯的差异（全部实测确认）

| 事项 | 5.x 习惯 | 6.3.3 实测 |
|---|---|---|
| 认证器后端名 | `backend=database` | `backend=built_in_database`（`database` 报 unsupported_mechanism），且必须显式 `password_hash_algorithm.name=bcrypt` |
| 授权源 | 默认含 file 源（path=etc/acl.conf），挂载即生效 | 默认 `authorization.sources=[]`，需显式注册；file 授权器**无 `path` 字段**，规则以 `rules` 字符串内联（EMQX 落盘 `data/authz/acl.conf`） |
| Dashboard 协议 | — | 18083 为**纯 HTTP**（`https://` 不可达）；`/api/v5/status` 返回纯文本 |
| 初始管理员密码 | 首次 boot 用 admin/public | `dashboard.default_password`（compose env `EMQX_DASHBOARD__DEFAULT_PASSWORD`）实测生效，首次 boot 即注入项目密码 |
| API 响应形态 | 列表端点常返回裸数组 | `/api/v5/authorization/sources` 返回 `{"sources":[...]}`；PUT 成功返回 **204** |
| 默认 deny | 需显式覆盖 | 本部署 env `EMQX_AUTHORIZATION__NO_MATCH=deny` 仍显式声明（版本升级防御） |

## 2. 首次部署（Windows，其他宿主同构）

```bash
# 0) 前置：Docker Desktop 运行中；宿主 1883/18083 未被占用
cd deploy/emqx
cp .env.example .env          # 2) 填入真实凭据（与 gw_secrets.h / Qt 配置一致，见 §4）

docker compose up -d          # 3) 启动（镜像 emqx/emqx:6.3.3）
docker compose ps             # 健康检查通过后 status=healthy

python scripts/bootstrap_emqx.py      # 4) 首次部署/凭据轮换后执行（幂等）
python scripts/mqtt_smoke_test.py --out smoke_result.json   # 5) O2 冒烟判据
```

- `docker compose logs emqx` 排错。
- **修改 ACL**：编辑 `conf/acl.conf` → 重跑 `python scripts/bootstrap_emqx.py`（免重启，6.3.3 file 授权器为内联 rules，规则持久化于 `emqx_data` 卷）。勿在 Dashboard 改规则（会写入 `data/authz/acl.conf` 遮蔽仓库权威版本）。
- 数据持久化于命名卷 `emqx_data`（认证用户库 + 授权器注册），`emqx_log`（日志）。**重启容器不丢用户/ACL**（已实测）；`docker compose down -v` **会**清空（需重跑 bootstrap）。

## 3. 健康检查

| 检查项 | 命令/判据 |
|---|---|
| 容器健康 | `docker compose ps` → STATUS `healthy`（healthcheck: `emqx ctl status`） |
| MQTT 端口 | `Test-NetConnection 127.0.0.1 -Port 1883`（Win）/ `nc -z <ip> 1883`（Linux） |
| Dashboard | 浏览器 `http://127.0.0.1:18083`，账号 = `.env` 的 `EMQX_DASHBOARD_USER/PASS` |
| 冒烟 | `python scripts/mqtt_smoke_test.py` 全部 PASS |

## 4. 凭据约定（与模块对齐）

| 用户 | username | 使用方 | 对应配置 |
|---|---|---|---|
| 网关 | `GW_USERNAME`（**= device_id**，如 `stm32_001`） | ESP8266 | `firmware/esp8266/include/gw_secrets.h`：`GW_MQTT_USER`/`GW_MQTT_PASS`、`GW_DEVICE_ID` |
| 桌面 | `DESKTOP_USERNAME`（`desktop_app`） | Qt 上位机 | Qt 运行时 MqttConfig（host/username/password） |
| Dashboard | `EMQX_DASHBOARD_USER`（管理面，与业务账号分离） | 运维 | `.env`；首次 boot 后由 bootstrap 轮换 |

- **网关 username 必须等于 device_id**：ACL 以 `${username}` 替换匹配自身 Topic 前缀（`iot/v1/devices/${username}/…`），ClientID 须形如 `gateway_<device_id>`（MQTT §1）。换设备 = 新建同规则用户，不改 ACL。
- 凭据只存 `.env` / `gw_secrets.h` / Qt 本地配置，均不入库；日志不得输出明文密码（AGENTS.md）。
- 凭据轮换：改 `.env` → `docker compose restart emqx` 不必要，直接重跑 `bootstrap_emqx.py`（PUT 更新用户密码），再改固件/Qt 侧配置。

## 5. ACL 模型（conf/acl.conf，权威 = MQTT_PROTOCOL v1.2 §2）

| 用户 | 允许发布 | 允许订阅 | 其余 |
|---|---|---|---|
| 网关（username=device_id，ClientID=`gateway_*`） | 自身 `telemetry`/`status`/`event`/`response` | 自身 `command` | 全部拒绝 |
| 桌面（`desktop_app`） | `iot/v1/devices/+/command` | `iot/v1/devices/+/telemetry|status|event|response` | 全部拒绝 |
| 未匹配规则 | — | — | `no_match=deny`（env 显式覆盖 EMQX 默认 allow） |

- deny 动作 = `ignore`（丢弃消息不断开）：配错的网关保持连接便于日志定位，由接收端超时暴露缺包。
- retain/QoS 矩阵不在 ACL 层强制（文件型授权仅 Topic 层）；由协议接收端校验兜底。

## 6. 网络策略（R7）

- ESP 与 Qt 使用 **PC 局域网 IP** 连接 Broker；**禁止** `localhost/127.0.0.1`（MQTT §1；ESP 侧无意义）。
- Docker Desktop 端口映射绑定宿主 `0.0.0.0`，局域网设备可达；若 Windows 防火墙拦 1883，放行入站 TCP 1883（仅局域网配置文件）。
- PC 换网/换 IP：改 `gw_secrets.h` `GW_MQTT_HOST` 与 Qt 配置的 host 后重烧/重启；Broker 主机配置项可重配（R7 缓解义务）。

## 7. TLS 规划（生产/不可信网络）

- 开发环境明文 1883 仅限可信局域网。
- 生产：启用 EMQX 8883 TLS listener + 服务端证书；ESP-01S 资源有限，TLS 耗时/内存实测后方可在固件启用（届时经 ADR，参照本 README 更新）。

## 8. MQTTX 手工验证（README 保留项）

MQTTX CLI：`D:\BuildRequire\MQTT\MQTTX_CLI_BIN\mqttx.exe`（v1.13.2，Windows 实测）。

```bash
mqttx sub -h <PC_LAN_IP> -p 1883 -u desktop_app -P '<桌面密码>' -q 1 \
  -t 'iot/v1/devices/+/telemetry' -t 'iot/v1/devices/+/status' \
  --client-id desktop_manual01
mqttx pub -h <PC_LAN_IP> -p 1883 -u stm32_001 -P '<网关密码>' -q 1 \
  --client-id gateway_stm32_001 \
  -t iot/v1/devices/stm32_001/telemetry -m '{"schema_version":"1.0",...}'
```

实测行为（v1.13.2 + 本部署 ACL）：
- **网关角色发布必须 `--client-id gateway_<device_id>`**：ACL 按 ClientID 前缀 + username 双绑定（§5），MQTTX 自动生成的 clientid 会被拒（`Not authorized`）——这是 ACL 预期行为，不是故障。
- 连接失败仍返回退出码 0，**不能**以退出码判成败，必须看输出/订阅是否收到。
- `--output-mode text` 在 v1.13.2 非法（`Not a valid output mode`），省略即可。
- 管道驱动时用临时文件重定向 stdout/stderr + `stdin=DEVNULL`（孤儿 node 进程握住管道导致永久阻塞）。
- 自动化判据一律以 `scripts/mqtt_smoke_test.py` 为准，MQTTX 仅作人工观察窗。

## 9. 实测记录

见 [docs/reports/RPT-T06-001_emqx_o2.md](../../docs/reports/RPT-T06-001_emqx_o2.md)（O2 交付报告：镜像/端口/健康检查/认证/ACL 冒烟实测数据）。
