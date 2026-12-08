// AppConfig.h — 应用配置（基础设施交付物 Scope 10：配置管理）。
//
// 来源（优先级从高到低）：
//   1. 命令行 --config <path> 指定的 INI；
//   2. 标准配置位置 qt-app.ini（QStandardPaths::AppConfigLocation，
//      Windows 实测 = %LOCALAPPDATA%\stm32-iot\qt-app\qt-app.ini）；
//   3. 内置默认值（仅当标准位置 INI 不存在且调用方允许默认回退——
//      当前 main.cpp 不允许：找不到配置文件即明确报错并给出路径）。
//
// 凭据策略（AGENTS.md）：broker password 不写日志、不进 Git——示例配置只含
// 占位符；真实 INI 位于仓库外或被忽略的路径。环境变量 SIO_BROKER_HOST /
// SIO_BROKER_PORT / SIO_BROKER_USERNAME / SIO_BROKER_PASSWORD 可覆盖 broker 段。
#ifndef SIO_INFRA_CONFIG_APPCONFIG_H
#define SIO_INFRA_CONFIG_APPCONFIG_H

#include "common/Result.h"
#include "infrastructure/mqtt/MqttConfig.h"

#include <QString>
#include <QtGlobal>

namespace sio {

class Logger;

struct LoggingOptions {
    QString level = QStringLiteral("info");
    QString filePath;            // 空 = 仅控制台
    qint64 maxSizeMb = 5;
    int backups = 5;
};

struct AppConfig {
    MqttConfig mqtt;
    QString databasePath = QStringLiteral("data/telemetry.db");
    LoggingOptions logging;
    // 实际使用的 INI 路径（--config 显式路径或标准位置；load 成功后有效）。
    QString iniPath;

    // 全量校验（broker 段委托 MqttConfig::validate）。
    Result<void> validate() const;

    // 加载（含 CLI 覆盖；失败返回 5003 config_invalid，消息含原因清单）。
    // INI 不存在（--config 路径无效，或标准位置无 qt-app.ini）时返回失败，
    // 错误消息包含所查找的完整路径与三种处置提示——不再静默回退默认值。
    static Result<AppConfig> load(const QString& explicitIniPath);
};

} // namespace sio

#endif // SIO_INFRA_CONFIG_APPCONFIG_H
