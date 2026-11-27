# 本地 EMQX 部署说明

## 目标
在运行 Qt 的 PC 或本地服务器部署 EMQX，ESP8266 和 Qt 连接同一 Broker。

## 网络示例
PC LAN IP：192.168.1.100；MQTT TCP：1883；Dashboard 端口按所选 EMQX 版本核实（常见 18083）。ESP Broker Host 配置为 PC LAN IP，不能写 localhost/127.0.0.1。

## 部署规则
- 使用 EMQX 官方支持的 Docker 镜像或安装包。
- 固定经过验证的版本，不用 latest 作为发布依赖。
- 持久化数据/配置目录。
- 创建专用 MQTT 业务用户；Dashboard 管理账号与业务账号分离。
- 配置 Topic ACL：网关仅能发布自身 telemetry/status/event/response，并订阅自身 command；桌面客户端按需订阅和发布。
- 凭据放本地 .env/密钥位置并加入 .gitignore。
- 开发可用 1883；生产/不可信网络规划 TLS 8883。
- 版本、部署命令、配置文件必须随项目入库。

## MQTTX 验证
连接 MQTT 3.1.1，使用测试账号；订阅 telemetry/status；发布合法 command；验证 response；测试错误凭据和 ACL 拒绝。

EMQX Dashboard、配置文件、镜像标签和 ACL 形式随大版本变化，Agent 06 必须选定并实测版本，不得在未验证时编造镜像版本。
