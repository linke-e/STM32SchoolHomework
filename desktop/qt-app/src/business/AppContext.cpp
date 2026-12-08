// AppContext.cpp — 见头文件。
#include "business/AppContext.h"

#include "infrastructure/database/CommandRepository.h"
#include "infrastructure/database/MigrationRunner.h"
#include "infrastructure/logging/Logger.h"
#include "infrastructure/mqtt/MqttService.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

namespace sio {

AppContext::AppContext(QObject* parent) : QObject(parent) {}

// 析构：unique_ptr 声明序保证先停用例线程/MQTT 工作线程，最后关数据库。
AppContext::~AppContext() = default;

PageServices AppContext::services()
{
    PageServices svc{
        *m_monitor, *m_registry, *m_events, *m_commands, *m_history,
        m_connection,
        [this]() -> const MqttConfig& { return m_cfg.mqtt; },
        [this]() -> const AppConfig& { return m_cfg; },
        [this](const MqttConfig& cfg) { return reconnectWithConfig(cfg); },
        [this](const MqttConfig& cfg, QString* err) {
            return saveUserConfig(cfg, err);
        },
    };
    return svc;
}

AppContextInitResult AppContext::initialize(const AppConfig& config)
{
    AppContextInitResult out;
    m_cfg = config;

    // ---- 数据库 + 迁移（启动期、单线程窗口） ----
    m_db = std::make_unique<DatabaseManager>(m_cfg.databasePath);
    m_db->setBackupDir(QFileInfo(m_cfg.databasePath).absolutePath());

    MigrationRunner migration(*m_db);
    auto mig = migration.runToLatest();
    if (!mig.isOk()) {
        out.errorCode = mig.error().code();
        out.error = QStringLiteral("迁移失败：%1").arg(mig.error().toString());
        Logger::instance().log(LogLevel::Error, QStringLiteral("biz.app"), out.error);
        m_db.reset(); // 回滚到可安全析构状态
        return out;
    }
    Logger::instance().log(
        LogLevel::Info, QStringLiteral("biz.app"),
        QStringLiteral("数据库就绪：user_version=%1%2")
            .arg(mig.value().currentUserVersion)
            .arg(mig.value().skippedByGate ? QStringLiteral("（闸门跳过）")
                                           : QStringLiteral("（已迁移）")));

    // ---- 启动恢复：上一会话 pending 一律置 timeout ----
    // （XR-T04-T03-001 F1：timeoutAllPending 为头文件文档化的启动恢复入口，
    //   CleanSession=true 下离线命令不会被 Broker 重投，置 timeout 呈现安全。）
    {
        CommandRepository repo(*m_db, QStringLiteral("startup"));
        auto recovered =
            repo.timeoutAllPending(QDateTime::currentMSecsSinceEpoch());
        if (recovered.isOk() && recovered.value() > 0) {
            Logger::instance().log(
                LogLevel::Info, QStringLiteral("biz.app"),
                QStringLiteral("启动恢复：%1 条上一会话 pending 命令已置 timeout")
                    .arg(recovered.value()));
        } else if (!recovered.isOk()) {
            Logger::instance().log(
                LogLevel::Warning, QStringLiteral("biz.app"),
                QStringLiteral("启动恢复失败（不阻塞启动）：%1")
                    .arg(recovered.error().toString()));
        }
    }

    // ---- 服务与用例（构造顺序 = 依赖顺序；析构逆序见头文件声明） ----
    m_mqtt = std::make_unique<MqttService>(*m_db);
    m_events = std::make_unique<EventsFeed>(this);
    m_monitor = std::make_unique<TelemetryMonitor>(this);
    m_registry = std::make_unique<DeviceRegistry>(*m_monitor, this);
    m_publisher = std::make_unique<MqttCommandPublisher>(*m_mqtt);
    m_commands = std::make_unique<CommandService>(m_publisher.get(), this);
    m_commands->deviceStateOf = [this](const QString& deviceId) {
        return m_monitor->deviceState(deviceId);
    };
    m_commands->brokerConnectedOf = [this]() { return m_connection.connected(); };
    m_history = std::make_unique<HistoryService>(*m_db, this);

    wireService();

    // ---- 目录预热（连接建立后 retained status 会覆盖实时态） ----
    m_history->requestDevices();

    // ---- 连接 Broker ----
    m_mqtt->connectToBroker(m_cfg.mqtt);

    m_initialized = true;
    out.ok = true;
    return out;
}

void AppContext::wireService()
{
    // MqttService 六信号均为值语义 queued（UI 线程接收）；呈现层只接触本类
    // 与用例信号，不直接消费 MqttService（UI 边界）。
    connect(m_mqtt.get(), &MqttService::telemetryReceived, this,
            [this](const TelemetryData& data) { m_monitor->onTelemetry(data); });
    connect(m_mqtt.get(), &MqttService::deviceStatusChanged, this,
            [this](const DeviceStatus& status) { m_monitor->onStatus(status); });
    connect(m_mqtt.get(), &MqttService::eventReceived, m_events.get(),
            &EventsFeed::onEvent);
    connect(m_mqtt.get(), &MqttService::commandResponseReceived, this,
            [this](const CommandResponse& response) {
                m_commands->onResponse(response);
            });
    // 错误：ConnectionState 通知器 + 业务层复发射（主窗口状态栏）。
    connect(m_mqtt.get(), &MqttService::errorOccurred, &m_connection,
            &ConnectionState::reportError);
    connect(m_mqtt.get(), &MqttService::errorOccurred, this,
            &AppContext::errorOccurred);
    // 连接状态：通知器驱动（页面订阅 changed）；本地记录由 onBrokerConnection。
    connect(m_mqtt.get(), &MqttService::connectionStateChanged, &m_connection,
            &ConnectionState::setConnected);
    connect(m_mqtt.get(), &MqttService::connectionStateChanged, this,
            &AppContext::onBrokerConnection);

    // 异步查询结果 → 用例状态回填（requestId 由发起页面自行过滤）。
    connect(m_history.get(), &HistoryService::devicesReady, this,
            [this](int, const DeviceListResult& result) {
                if (result.ok)
                    m_registry->applyDbDevices(result.rows);
            });
    connect(m_history.get(), &HistoryService::sensorsReady, this,
            [this](int, const SensorListResult& result) {
                if (result.ok)
                    m_registry->applyDbSensors(result.deviceId, result.rows);
            });
    connect(m_history.get(), &HistoryService::commandsReady, this,
            [this](int, const CommandsResult& result) {
                if (result.ok)
                    m_commands->applyHistory(result.page.items); // 迟到检测登记
            });
}

void AppContext::onBrokerConnection(bool connected)
{
    // 页面已由 ConnectionState::changed 通知（wireService 先接通知器再接本槽）
    if (connected) {
        // 连接建立 → 刷新设备目录（retained status 随后到达，覆盖实时态）
        m_history->requestDevices();
    }
}

void AppContext::shutdownForExit()
{
    // 先停线程（连接在其创建线程退出时清理），再 WAL 收尾（幂等）。
    m_mqtt.reset();
    m_history.reset();
    if (m_db)
        m_db->checkpointOnExit();
    Logger::instance().log(LogLevel::Info, QStringLiteral("biz.app"),
                           QStringLiteral("退出收尾完成（线程已停，WAL checkpoint）"));
}

bool AppContext::reconnectWithConfig(const MqttConfig& config)
{
    auto v = config.validate();
    if (!v.isOk()) {
        emit errorOccurred(v.error());
        return false;
    }
    m_cfg.mqtt = config;
    // 手动重连时序（MqttWorker::stop 置 m_stopping=true，随后 disconnected
    // 回调在 m_stopping=true 下不会安排自动重连）：先 disconnect，待其完成
    // （本地 RTT ≪ 300 ms）后再 startConnect（内部复位 m_stopping）。
    m_mqtt->disconnectFromBroker();
    QTimer::singleShot(300, this, [this, config]() {
        m_mqtt->connectToBroker(config);
    });
    Logger::instance().log(LogLevel::Info, QStringLiteral("biz.app"),
                           QStringLiteral("应用新 Broker 配置：%1")
                               .arg(config.maskedDescription()));
    return true;
}

bool AppContext::saveUserConfig(const MqttConfig& config, QString* errorOut)
{
    // 与 AppConfig::load 默认路径一致（AppConfigLocation=Windows 实测
    // %LOCALAPPDATA%\stm32-iot\qt-app\qt-app.ini；
    // 仓库外，AGENTS.md 凭据策略允许的落点）。仅写 broker 段，其余键保留。
    const QString base = QStandardPaths::writableLocation(
        QStandardPaths::AppConfigLocation);
    const QString iniPath = QDir(base).filePath(QStringLiteral("qt-app.ini"));

    QSettings ini(iniPath, QSettings::IniFormat);
    ini.beginGroup(QStringLiteral("broker"));
    ini.setValue(QStringLiteral("host"), config.host);
    ini.setValue(QStringLiteral("port"), config.port);
    ini.setValue(QStringLiteral("username"), config.username);
    ini.setValue(QStringLiteral("password"), config.password); // 仓库外落盘
    ini.setValue(QStringLiteral("clientIdPrefix"), config.clientIdPrefix);
    ini.setValue(QStringLiteral("keepAliveSec"), config.keepAliveSec);
    ini.endGroup();
    ini.sync();

    if (ini.status() != QSettings::NoError) {
        if (errorOut)
            *errorOut = QStringLiteral("配置写入失败（%1）：%2")
                            .arg(iniPath)
                            .arg(ini.status() == QSettings::AccessError
                                     ? QStringLiteral("访问被拒绝")
                                     : QStringLiteral("格式错误"));
        Logger::instance().log(LogLevel::Error, QStringLiteral("biz.app"),
                               *errorOut);
        return false;
    }
    Logger::instance().log(LogLevel::Info, QStringLiteral("biz.app"),
                           QStringLiteral("配置已保存（密码掩码入库外文件）：%1")
                               .arg(iniPath));
    return true;
}

} // namespace sio
