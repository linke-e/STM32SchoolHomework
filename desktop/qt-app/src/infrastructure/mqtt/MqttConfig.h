// MqttConfig.h — Broker 连接配置（MQTT_PROTOCOL v1.2 §1/§10）。
//
// 冻结约束：
//   - MQTT 3.1.1、CleanSession=true（§1）；
//   - Keep Alive 默认 30 秒，可配 15–120 秒（§1）；
//   - Qt Client ID：desktop_<random_suffix>，后缀 ≥6 字符，每次启动重新生成（§1）；
//   - 断线重连：指数退避（初始 1 秒，倍增，上限 60 秒）（§10）；
//   - Qt 命令超时默认 5000 ms，必须大于 ESP 最坏预算 4200 ms（INTERFACE_CONTRACTS）。
//
// 凭据策略：password 不进日志（maskedDescription）、不进 Git（配置文件在
// 仓库外或走环境变量；见 config/AppConfig）。
#ifndef SIO_INFRA_MQTT_MQTTCFG_H
#define SIO_INFRA_MQTT_MQTTCFG_H

#include "common/Result.h"

#include <QString>
#include <QtGlobal>

namespace sio {

struct MqttConfig {
    QString host = QStringLiteral("127.0.0.1");
    quint16 port = 1883;
    QString username;
    QString password;
    QString clientIdPrefix = QStringLiteral("desktop");
    quint16 keepAliveSec = 30;
    int reconnectInitialMs = 1000;
    int reconnectMultiplier = 2;
    int reconnectMaxMs = 60000;
    int commandTimeoutMs = 5000;     // 自发布起算；必须 > 4200（ESP 最坏预算）
    int maxPendingPerDevice = 16;    // 同设备 pending 软上限（超限拒绝发布，5004）

    // 生成 clientId：prefix + "_" + ≥6 字符随机后缀（每次调用重新生成）。
    QString generateClientId() const;

    // 校验：非法返回 AppError{5003 config_invalid}（retryable=false）。
    Result<void> validate() const;

    // 日志安全描述（password 掩码）。
    QString maskedDescription() const;
};

} // namespace sio

Q_DECLARE_METATYPE(sio::MqttConfig)

#endif // SIO_INFRA_MQTT_MQTTCFG_H
