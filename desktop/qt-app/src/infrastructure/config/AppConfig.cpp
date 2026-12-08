// AppConfig.cpp — INI 加载/环境变量覆盖/校验（见头文件）。
#include "infrastructure/config/AppConfig.h"

#include "infrastructure/logging/Logger.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>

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
    bool logFileExplicit = false; // [logging] file 键是否显式出现（含空值 = 仅控制台）

    QString iniPath = explicitIniPath;
    if (iniPath.isEmpty()) {
        // 默认：标准配置位置（Windows 实测 = %LOCALAPPDATA%\stm32-iot\qt-app\）。
        // 仓库外，避免凭据入库。
        const QString base = QStandardPaths::writableLocation(
            QStandardPaths::AppConfigLocation);
        iniPath = QDir(base).filePath(QStringLiteral("qt-app.ini"));
    }
    // ---- 环境变量（broker 段注入；CI/现场凭据不入盘） ----
    // 必须在「找不到 INI」判定之前读取：否则提示里的「用环境变量配置」在
    // 程序已经退出后才可能生效（Agent 00 复核指出的不一致，2026-12-08）。
    const QString eHost = qEnvironmentVariable("SIO_BROKER_HOST");
    const QString ePort = qEnvironmentVariable("SIO_BROKER_PORT");
    const QString eUser = qEnvironmentVariable("SIO_BROKER_USERNAME");
    const QString ePass = qEnvironmentVariable("SIO_BROKER_PASSWORD");
    bool ePortOk = false;
    const int ePortVal = ePort.toInt(&ePortOk);
    ePortOk = ePortOk && ePortVal > 0 && ePortVal < 65536;
    // 「四个齐全」= 四个变量均有效（端口须为 1..65535 的整数）
    const bool envComplete =
        !eHost.isEmpty() && ePortOk && !eUser.isEmpty() && !ePass.isEmpty();

    const bool iniExists = QFileInfo::exists(iniPath);
    if (!iniExists && !envComplete) {
        // 找不到配置文件：明确报错（含路径与处置），不静默回退默认值。
        // 静默回退会让"缺配置"表现为"连不上 Broker"这类远端症状，现场难排查。
        QStringList missing;
        if (eHost.isEmpty())
            missing << QStringLiteral("SIO_BROKER_HOST");
        if (!ePortOk)
            missing << QStringLiteral("SIO_BROKER_PORT");
        if (eUser.isEmpty())
            missing << QStringLiteral("SIO_BROKER_USERNAME");
        if (ePass.isEmpty())
            missing << QStringLiteral("SIO_BROKER_PASSWORD");
        return Result<AppConfig>::fail(AppError(
            ErrorCode::ConfigInvalid,
            QStringLiteral("找不到配置文件：%1\n"
                           "处置（任选其一）：\n"
                           "  1) 用 --config <ini路径> 指定配置文件；\n"
                           "  2) 在标准位置放置 qt-app.ini（可从部署包示例复制）；\n"
                           "  3) 同时提供四个环境变量 SIO_BROKER_HOST / SIO_BROKER_PORT / "
                           "SIO_BROKER_USERNAME / SIO_BROKER_PASSWORD（缺一不可，程序直接使用"
                           "它们启动；当前缺少或无效：%2）。")
                .arg(QDir::toNativeSeparators(iniPath), missing.join(QStringLiteral("、"))),
            QStringLiteral("infra.config"), false));
    }

    if (iniExists) {
        cfg.iniPath = QFileInfo(iniPath).absoluteFilePath();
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
        logFileExplicit = ini.contains(QStringLiteral("file"));
        cfg.logging.filePath = ini.value(QStringLiteral("file")).toString();
        cfg.logging.maxSizeMb = ini.value(QStringLiteral("maxSizeMb"), 5).toLongLong();
        cfg.logging.backups = ini.value(QStringLiteral("backups"), 5).toInt();
        ini.endGroup();
    } else {
        // 四个环境变量齐全：不依赖 INI 启动（iniPath 以说明性文本保留，便于日志取证）
        cfg.iniPath = QStringLiteral("(环境变量，无 INI 文件)");
    }

    // 环境变量覆盖 broker 段（四个齐全时即唯一来源）
    if (!eHost.isEmpty())
        cfg.mqtt.host = eHost;
    if (ePortOk)
        cfg.mqtt.port = quint16(ePortVal);
    if (!eUser.isEmpty())
        cfg.mqtt.username = eUser;
    if (!ePass.isEmpty())
        cfg.mqtt.password = ePass;

    // ---- CR-T03-7：相对路径统一按「可执行文件目录」解析（根因修复） ----
    // 事故真因：database.path 的默认相对值 data/telemetry.db 完全按**进程工作
    // 目录（cwd）**解析——双击、快捷方式、命令行各自的 cwd 不同，同一 exe 会
    // 各写一份库。2026-12-07 21:27 那次即写入 C:/Users/lt/data/telemetry.db：
    // 界面与 Broker 都"在线"，而部署目录的库 26 分钟零新增；重启时 cwd 变回
    // 部署目录，于是"自行恢复"（exe 二进制未变）。
    // 绝对路径不受影响；测试/CI 的相对路径原本就以可执行目录为 cwd，落点不变。
    if (QDir::isRelativePath(cfg.databasePath))
        cfg.databasePath = QDir::cleanPath(
            QDir(QCoreApplication::applicationDirPath()).filePath(cfg.databasePath));
    if (!cfg.logging.filePath.isEmpty() && QDir::isRelativePath(cfg.logging.filePath))
        cfg.logging.filePath = QDir::cleanPath(
            QDir(QCoreApplication::applicationDirPath()).filePath(cfg.logging.filePath));

    // CR-T03-7：未配置日志文件时给出默认落点——双击启动没有控制台，stderr
    // 无人接收，等于事故后无日志可查。显式 `file=`（空值）仍表示"仅控制台"
    //（测试/CI 依赖该语义）。
    if (cfg.logging.filePath.isEmpty() && !logFileExplicit) {
        const QString base = QStandardPaths::writableLocation(
            QStandardPaths::AppLocalDataLocation);
        cfg.logging.filePath = QDir(base).filePath(QStringLiteral("logs/qt-app.log"));
    }

    auto v = cfg.validate();
    if (!v.isOk())
        return Result<AppConfig>::fail(v.error());
    return Result<AppConfig>::ok(std::move(cfg));
}

} // namespace sio
