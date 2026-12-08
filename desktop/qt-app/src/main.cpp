// main.cpp — 应用入口（完整装配）。
//
// 所有权（ADR-0005 J5 指派）：本文件 → Agent 04（自 M2 接管应用装配起，
// 见 ADR-0006 §3.2）。
//
// 启动顺序：CLI → AppConfig::load → Logger → AppContext::initialize
//（数据库 + 迁移 + 启动恢复 timeoutAllPending + MqttService + 用例互连 +
// connectToBroker）→ MainWindow。退出路径保持 checkpointOnExit（WAL 收尾）。
// 退出码：0 正常；2 配置错误；3 迁移失败（沿用 M1 语义）。
#include "business/AppContext.h"
#include "infrastructure/config/AppConfig.h"
#include "infrastructure/logging/Logger.h"
#include "presentation/MainWindow.h"
#include "presentation/theme/Theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QMessageBox>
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
        std::fprintf(stderr, "配置错误：%s\n", qPrintable(cfg.error().toString()));
        QMessageBox::critical(nullptr, QStringLiteral("配置错误"),
                              cfg.error().toString());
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
    INFRA_LOG.info(QStringLiteral("配置文件：%1")
                       .arg(QDir::toNativeSeparators(cfg.value().iniPath)));
    INFRA_LOG.info(QStringLiteral("启动：%1（Qt %2）")
                       .arg(QApplication::applicationName())
                       .arg(QString::fromLatin1(qVersion())));

    // ---- 界面主题（T-04R：普鲁士蓝＋雾灰；应用级字体与样式表一次装配） ----
    theme::apply(&app);

    // ---- 业务装配（DB/迁移/启动恢复/MQTT/用例互连 + connectToBroker） ----
    AppContext ctx;
    auto init = ctx.initialize(cfg.value());
    if (!init.ok) {
        INFRA_LOG.error(QStringLiteral("装配失败：%1").arg(init.error));
        QMessageBox::critical(nullptr, QStringLiteral("启动失败"), init.error);
        return 3;
    }

    // ---- 主窗口 ----
    MainWindow window(ctx);
    window.show();

    // GUI 冒烟判据钩子（CR-T03-3 §5）：设置 SIO_SMOKE_MS 后应用在 N 毫秒走
    // 正常退出路径（exec 返回 → shutdownForExit → rc=0），供 ctest 断言
    // "headful 存活 + 干净退出"。生产环境不设该变量，钩子不生效。
    const QString smokeMs = qEnvironmentVariable("SIO_SMOKE_MS"); // Qt6: 返回 QString
    if (!smokeMs.isEmpty()) {
        bool okNum = false;
        const qlonglong ms = smokeMs.toLongLong(&okNum);
        if (okNum && ms > 0)
            QTimer::singleShot(ms, &app, &QCoreApplication::quit);
    }

    const int rc = app.exec();

    // ---- 退出收尾 ----
    // 先停 MQTT 工作线程与查询/导出线程（连接随线程退出清理），再做 WAL
    // checkpoint（DatabaseManager::checkpointOnExit 的调用前提）。
    ctx.shutdownForExit();

    INFRA_LOG.info(QStringLiteral("退出（rc=%1）").arg(rc));
    return rc;
}
