// main.cpp — 最小引导（基础设施冒烟入口）。
//
// 所有权说明：main.cpp 位于 src/ 根（共享位置）。当前由 Agent 03 提供最小
// 引导以完成"独立构建 + 空库初始化 + MQTT 服务启动"的门禁验证；应用主窗口
// 与完整装配由 Agent 04（presentation/business）在 M2 接管扩展。
// 该文件需 Agent 00 指定正式维护者（见交付报告 RPT-T03-001）。
#include "infrastructure/config/AppConfig.h"
#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/MigrationRunner.h"
#include "infrastructure/logging/Logger.h"
#include "infrastructure/mqtt/MqttService.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

#include <cstdio>

using namespace sio;

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("qt-app"));
    QApplication::setOrganizationName(QStringLiteral("stm32-iot"));

    QCommandLineParser cli;
    cli.addHelpOption();
    QCommandLineOption cfgOpt(QStringLiteral("config"),
                              QStringLiteral("INI 配置文件路径"), QStringLiteral("path"));
    cli.addOption(cfgOpt);
    cli.process(app);

    // ---- 配置 ----
    auto cfg = AppConfig::load(cli.value(cfgOpt));
    if (!cfg.isOk()) {
        std::fprintf(stderr, "配置错误：%s\n",
                     qPrintable(cfg.error().toString()));
        return 2;
    }

    // ---- 日志 ----
    Logger::Options lo;
    LogLevel lvl = LogLevel::Info;
    logLevelFromName(cfg.value().logging.level, &lvl);
    lo.level = lvl;
    lo.filePath = cfg.value().logging.filePath;
    lo.maxSizeBytes = cfg.value().logging.maxSizeMb * 1024 * 1024;
    lo.backups = cfg.value().logging.backups;
    Logger::instance().init(lo);
    INFRA_LOG.info(QStringLiteral("启动：%1（Qt %2）")
                       .arg(QApplication::applicationName())
                       .arg(QString::fromLatin1(qVersion())));

    // ---- 数据库 + 迁移（启动期、单线程窗口） ----
    DatabaseManager db(cfg.value().databasePath);
    MigrationRunner migration(db);
    auto mig = migration.runToLatest();
    if (!mig.isOk()) {
        INFRA_LOG.error(QStringLiteral("迁移失败，启动中止：%1").arg(mig.error().toString()));
        return 3;
    }
    INFRA_LOG.info(QStringLiteral("数据库就绪：user_version=%1%2")
                       .arg(mig.value().currentUserVersion)
                       .arg(mig.value().skippedByGate ? QStringLiteral("（闸门跳过）")
                                                      : QStringLiteral("（已迁移）")));

    // ---- MQTT 服务 ----
    MqttService service(db);
    QObject::connect(&service, &MqttService::connectionStateChanged,
                     [](bool up) {
                         INFRA_LOG.info(up ? QStringLiteral("连接状态：已连接")
                                           : QStringLiteral("连接状态：已断开"));
                     });
    QObject::connect(&service, &MqttService::errorOccurred,
                     [](const AppError& e) {
                         INFRA_LOG.warn(QStringLiteral("errorOccurred: %1").arg(e.toString()));
                     });
    QObject::connect(&service, &MqttService::telemetryReceived,
                     [](const TelemetryData& t) {
                         INFRA_LOG.info(QStringLiteral("telemetry device=%1 sensors=%2")
                                            .arg(t.deviceId)
                                            .arg(t.sensors.size()));
                     });
    service.connectToBroker(cfg.value().mqtt);

    QObject::connect(&app, &QCoreApplication::aboutToQuit, [&db]() {
        db.checkpointOnExit();
    });

    return app.exec();
}
