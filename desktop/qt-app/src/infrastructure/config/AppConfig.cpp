// AppConfig.cpp — INI 加载/环境变量覆盖/校验（见头文件）。
#include "infrastructure/config/AppConfig.h"

#include "infrastructure/logging/Logger.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace sio {

Result<void> AppConfig::validate() const
{
    auto mqttV = mqtt.validate();
    if (!mqttV.isOk())
        return mqttV;
    if (databasePath.trimmed().isEmpty())
        return Result<void>::fail(AppError(ErrorCode::ConfigInvalid,
                                           QStringLiteral("database.path 为空"),
                                           QStringLiteral("infra.config"), false));
    LogLevel lvl;
    if (!logLevelFromName(logging.level, &lvl))
        return Result<void>::fail(AppError(
            ErrorCode::ConfigInvalid,
            QStringLiteral("logging.level 非法：%1（trace/debug/info/warning/error）")
                .arg(logging.level),
            QStringLiteral("infra.config"), false));
    return Result<void>::ok();
}

Result<AppConfig> AppConfig::load(const QString& explicitIniPath)
{
    AppConfig cfg;

    QString iniPath = explicitIniPath;
    if (iniPath.isEmpty()) {
        // 默认：用户配置目录（仓库外，避免凭据入库）
        const QString base = QStandardPaths::writableLocation(
            QStandardPaths::AppConfigLocation);
        iniPath = QDir(base).filePath(QStringLiteral("qt-app.ini"));
    }

    if (QFileInfo::exists(iniPath)) {
        QSettings ini(iniPath, QSettings::IniFormat);
        ini.beginGroup(QStringLiteral("broker"));
        cfg.mqtt.host = ini.value(QStringLiteral("host"), cfg.mqtt.host).toString();
        cfg.mqtt.port = quint16(ini.value(QStringLiteral("port"), cfg.mqtt.port).toUInt());
        cfg.mqtt.username = ini.value(QStringLiteral("username")).toString();
        cfg.mqtt.password = ini.value(QStringLiteral("password")).toString();
        cfg.mqtt.clientIdPrefix =
            ini.value(QStringLiteral("clientIdPrefix"), cfg.mqtt.clientIdPrefix).toString();
        cfg.mqtt.keepAliveSec =
            quint16(ini.value(QStringLiteral("keepAliveSec"), cfg.mqtt.keepAliveSec).toUInt());
        ini.endGroup();

        ini.beginGroup(QStringLiteral("reconnect"));
        cfg.mqtt.reconnectInitialMs =
            ini.value(QStringLiteral("initialMs"), cfg.mqtt.reconnectInitialMs).toInt();
        cfg.mqtt.reconnectMultiplier =
            ini.value(QStringLiteral("multiplier"), cfg.mqtt.reconnectMultiplier).toInt();
        cfg.mqtt.reconnectMaxMs =
            ini.value(QStringLiteral("maxMs"), cfg.mqtt.reconnectMaxMs).toInt();
        ini.endGroup();

        cfg.databasePath = ini.value(QStringLiteral("database/path"), cfg.databasePath).toString();

        ini.beginGroup(QStringLiteral("command"));
        cfg.mqtt.commandTimeoutMs =
            ini.value(QStringLiteral("timeoutMs"), cfg.mqtt.commandTimeoutMs).toInt();
        ini.endGroup();

        ini.beginGroup(QStringLiteral("telemetry"));
        // 预留：页大小上限由 Page.h 常量统一钳制；此处可调低默认页。
        ini.endGroup();

        ini.beginGroup(QStringLiteral("logging"));
        cfg.logging.level = ini.value(QStringLiteral("level"), cfg.logging.level).toString();
        cfg.logging.filePath = ini.value(QStringLiteral("file")).toString();
        cfg.logging.maxSizeMb = ini.value(QStringLiteral("maxSizeMb"), 5).toLongLong();
        cfg.logging.backups = ini.value(QStringLiteral("backups"), 5).toInt();
        ini.endGroup();
    }

    // 环境变量覆盖 broker 段（CI/现场注入凭据，不入盘）
    const QString eHost = qEnvironmentVariable("SIO_BROKER_HOST");
    if (!eHost.isEmpty())
        cfg.mqtt.host = eHost;
    const QString ePort = qEnvironmentVariable("SIO_BROKER_PORT");
    if (!ePort.isEmpty()) {
        bool ok = false;
        const int p = ePort.toInt(&ok);
        if (ok && p > 0 && p < 65536)
            cfg.mqtt.port = quint16(p);
    }
    const QString eUser = qEnvironmentVariable("SIO_BROKER_USERNAME");
    if (!eUser.isEmpty())
        cfg.mqtt.username = eUser;
    const QString ePass = qEnvironmentVariable("SIO_BROKER_PASSWORD");
    if (!ePass.isEmpty())
        cfg.mqtt.password = ePass;

    auto v = cfg.validate();
    if (!v.isOk())
        return Result<AppConfig>::fail(v.error());
    return Result<AppConfig>::ok(std::move(cfg));
}

} // namespace sio
