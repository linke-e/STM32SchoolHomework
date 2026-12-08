// tst_appconfig.cpp — CR-T03-7 判据：数据库相对路径必须锚定可执行文件目录。
//
// 事故根因（2026-12-07 21:27）：database.path 默认相对值 data/telemetry.db 按
// **进程 cwd** 解析。用户双击（cwd=用户主目录）与后续命令行启动（cwd=部署目录）
// 让同一 exe 写了两份库：界面/Broker 都"在线"，部署目录的库 26 分钟零新增。
// 本测试锁定：相对路径一律解析到 applicationDirPath（绝对路径原样保留），并
// 锁定日志默认落点语义（未配置 → 默认文件；显式空 → 仅控制台）。
#include <QtTest>

#include "infrastructure/config/AppConfig.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using namespace sio;

namespace {
QString writeIni(const QTemporaryDir& dir, const QString& body)
{
    const QString path = dir.filePath(QStringLiteral("qt-app.ini"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QString();
    f.write(body.toUtf8());
    f.close();
    return path;
}

QString baseIni(const QString& extra = QString())
{
    return QStringLiteral("[broker]\nhost=127.0.0.1\nport=1883\n\n") + extra;
}
} // namespace

class TestAppConfig : public QObject {
    Q_OBJECT
private slots:
    // 环境变量会跨用例泄漏（同一进程）→ 每例前后清空，避免污染其它断言
    void init()
    {
        for (const char* k : { "SIO_BROKER_HOST", "SIO_BROKER_PORT",
                               "SIO_BROKER_USERNAME", "SIO_BROKER_PASSWORD" })
            qunsetenv(k);
    }
    void cleanup() { init(); }

    void relative_db_path_anchors_to_app_dir()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString ini = writeIni(dir, baseIni(QStringLiteral(
            "[database]\npath=data/telemetry.db\n")));
        auto cfg = AppConfig::load(ini);
        QVERIFY2(cfg.isOk(), "配置应加载成功");
        const QString expected =
            QDir::cleanPath(QDir(QCoreApplication::applicationDirPath())
                                .filePath(QStringLiteral("data/telemetry.db")));
        QCOMPARE(cfg.value().databasePath, expected);
        QVERIFY(QDir::isAbsolutePath(cfg.value().databasePath));
    }

    void absolute_db_path_is_preserved()
    {
        QTemporaryDir dir;
        const QString abs = dir.filePath(QStringLiteral("elsewhere/telemetry.db"));
        const QString ini = writeIni(
            dir, baseIni(QStringLiteral("[database]\npath=%1\n")
                             .arg(QDir::fromNativeSeparators(abs))));
        auto cfg = AppConfig::load(ini);
        QVERIFY(cfg.isOk());
        QCOMPARE(cfg.value().databasePath, abs);
    }

    void missing_logging_file_defaults_to_file()
    {
        QTemporaryDir dir;
        const QString ini = writeIni(dir, baseIni()); // 无 [logging] 段
        auto cfg = AppConfig::load(ini);
        QVERIFY(cfg.isOk());
        const QString p = QDir::fromNativeSeparators(cfg.value().logging.filePath);
        QVERIFY2(!p.isEmpty(), "未配置日志文件时必须给出默认落点");
        QVERIFY2(p.endsWith(QStringLiteral("/logs/qt-app.log")), qPrintable(p));
    }

    void explicit_empty_log_file_stays_console_only()
    {
        QTemporaryDir dir;
        const QString ini = writeIni(dir, baseIni(QStringLiteral(
            "[logging]\nfile=\n")));
        auto cfg = AppConfig::load(ini);
        QVERIFY(cfg.isOk());
        QVERIFY(cfg.value().logging.filePath.isEmpty());
    }

    void ini_path_is_recorded()
    {
        QTemporaryDir dir;
        const QString ini = writeIni(dir, baseIni());
        auto cfg = AppConfig::load(ini);
        QVERIFY(cfg.isOk());
        QCOMPARE(QDir::cleanPath(cfg.value().iniPath), QDir::cleanPath(ini));
    }

    // ---- 环境变量与「找不到配置文件」提示的一致性（2026-12-08 Agent 00 复核更正）----
    // 原缺陷：提示把「用环境变量配置」列为处置，但代码在读取环境变量之前就失败了。
    // 现语义：四个变量齐全（端口须有效）→ 无需 INI 启动；不齐 → 失败并点名缺哪几个。
    void env_only_startup_when_all_four_present()
    {
        QTemporaryDir dir;
        const QString missingIni = dir.filePath(QStringLiteral("absent.ini"));
        qputenv("SIO_BROKER_HOST", "192.168.0.104");
        qputenv("SIO_BROKER_PORT", "1884");
        qputenv("SIO_BROKER_USERNAME", "desktop_app");
        qputenv("SIO_BROKER_PASSWORD", "secret");

        auto cfg = AppConfig::load(missingIni);
        QVERIFY2(cfg.isOk(), "四个环境变量齐全时必须可以无 INI 启动");
        QCOMPARE(cfg.value().mqtt.host, QStringLiteral("192.168.0.104"));
        QCOMPARE(int(cfg.value().mqtt.port), 1884);
        QCOMPARE(cfg.value().mqtt.username, QStringLiteral("desktop_app"));
        QCOMPARE(cfg.value().mqtt.password, QStringLiteral("secret"));
        QVERIFY2(cfg.value().iniPath.contains(QStringLiteral("环境变量")),
                 qPrintable(cfg.value().iniPath));
        // 其余默认值仍生效：数据库相对路径按 exe 目录锚定
        QVERIFY(QDir::isAbsolutePath(cfg.value().databasePath));
    }

    void env_partial_keeps_failing_with_actionable_message()
    {
        QTemporaryDir dir;
        const QString missingIni = dir.filePath(QStringLiteral("absent.ini"));
        qputenv("SIO_BROKER_HOST", "192.168.0.104");
        qputenv("SIO_BROKER_USERNAME", "desktop_app");

        auto cfg = AppConfig::load(missingIni);
        QVERIFY(!cfg.isOk());
        const QString msg = cfg.error().toString();
        // 不得再暗示「只提供部分环境变量即可启动」；必须点名列明缺项
        QVERIFY2(msg.contains(QStringLiteral("缺一不可")), qPrintable(msg));
        QVERIFY2(msg.contains(QStringLiteral("SIO_BROKER_PORT")), qPrintable(msg));
        QVERIFY2(msg.contains(QStringLiteral("SIO_BROKER_PASSWORD")), qPrintable(msg));
    }

    void env_invalid_port_is_treated_as_missing()
    {
        QTemporaryDir dir;
        const QString missingIni = dir.filePath(QStringLiteral("absent.ini"));
        qputenv("SIO_BROKER_HOST", "127.0.0.1");
        qputenv("SIO_BROKER_PORT", "not-a-port");
        qputenv("SIO_BROKER_USERNAME", "u");
        qputenv("SIO_BROKER_PASSWORD", "p");

        auto cfg = AppConfig::load(missingIni);
        QVERIFY(!cfg.isOk());
        QVERIFY2(cfg.error().toString().contains(QStringLiteral("SIO_BROKER_PORT")),
                 qPrintable(cfg.error().toString()));
    }
};

QTEST_MAIN(TestAppConfig)
#include "tst_appconfig.moc"
