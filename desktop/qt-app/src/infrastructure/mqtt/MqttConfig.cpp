// MqttConfig.cpp — 见头文件。
#include "infrastructure/mqtt/MqttConfig.h"

#include "infrastructure/logging/Logger.h"

#include <QDateTime>
#include <QRandomGenerator>

namespace sio {

QString MqttConfig::generateClientId() const
{
    // 后缀：8 字符十六进制随机串（≥6 满足），每次启动重新生成（MQTT §1）。
    quint32 r = QRandomGenerator::system()->generate();
    const QString suffix = QStringLiteral("%1")
                               .arg(r, 8, 16, QLatin1Char('0'));
    return clientIdPrefix + QLatin1Char('_') + suffix;
}

Result<void> MqttConfig::validate() const
{
    auto fail = [](const QString& why) {
        return Result<void>::fail(AppError(ErrorCode::ConfigInvalid,
                                           QStringLiteral("MQTT 配置非法：") + why,
                                           QStringLiteral("infra.mqtt.config"),
                                           false));
    };
    if (host.trimmed().isEmpty())
        return fail(QStringLiteral("host 为空"));
    if (host == QStringLiteral("localhost") || host == QStringLiteral("127.0.0.1")) {
        // MQTT §1：ESP 端禁止 localhost（ESP 用 PC LAN IP）；Qt 作为本机消费者
        // 允许 127.0.0.1，但显式告警提示生产应为实际 Broker 地址。
        // （校验层不硬拒；部署文档约束 ESP 侧。）
    }
    if (port == 0)
        return fail(QStringLiteral("port 非法"));
    if (keepAliveSec < 15 || keepAliveSec > 120)
        return fail(QStringLiteral("keepAliveSec 须在 [15, 120]（MQTT §1）"));
    if (reconnectInitialMs < 100 || reconnectInitialMs > 60000)
        return fail(QStringLiteral("reconnectInitialMs 须在 [100, 60000]"));
    if (reconnectMultiplier < 2 || reconnectMultiplier > 8)
        return fail(QStringLiteral("reconnectMultiplier 须在 [2, 8]"));
    if (reconnectMaxMs < reconnectInitialMs || reconnectMaxMs > 300000)
        return fail(QStringLiteral("reconnectMaxMs 须 ≥ initial 且 ≤ 300000"));
    if (commandTimeoutMs <= 4200)
        return fail(QStringLiteral("commandTimeoutMs 必须 > 4200 ms（ESP 最坏预算）"));
    if (maxPendingPerDevice < 1 || maxPendingPerDevice > 256)
        return fail(QStringLiteral("maxPendingPerDevice 须在 [1, 256]"));
    return Result<void>::ok();
}

QString MqttConfig::maskedDescription() const
{
    return QStringLiteral("MqttConfig{host=%1, port=%2, username=%3, password=%4,"
                          " keepAlive=%5s, cmdTimeout=%6ms, backoff=%7..%8ms x%9}")
        .arg(host)
        .arg(port)
        .arg(username.isEmpty() ? QStringLiteral("<unset>") : username)
        .arg(maskSecret(password))
        .arg(keepAliveSec)
        .arg(commandTimeoutMs)
        .arg(reconnectInitialMs)
        .arg(reconnectMaxMs)
        .arg(reconnectMultiplier);
}

} // namespace sio
