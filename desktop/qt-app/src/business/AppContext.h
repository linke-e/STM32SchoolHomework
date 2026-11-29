// AppContext.h — 应用装配根（Business 层）：DB/迁移/启动恢复/MqttService/用例互连。
//
// main.cpp（ADR-0005 J5 指派 Agent 04）仅做：CLI → AppConfig::load → Logger →
// AppContext::initialize → MainWindow。其余装配全部收口于此。
//
// 装配顺序（成员析构逆序保证生命周期安全）：
//   DatabaseManager → MigrationRunner → timeoutAllPending 启动恢复
//   （XR-T04-T03-001 F1：上一会话 pending 一律置 timeout，CleanSession=true
//   下离线命令不会被 Broker 重投）→ MqttService → 用例互连 → connectToBroker。
//
// 呈现层经 services()（PageServices）注入：只触达用例对象与 ConnectionState
// 通知器，不触达 MqttService 原始信号（UI 边界强化，见 RPT-T04-001）。
#ifndef SIO_BUSINESS_APPCONTEXT_H
#define SIO_BUSINESS_APPCONTEXT_H

#include "CommandService.h"
#include "DeviceRegistry.h"
#include "EventsFeed.h"
#include "HistoryService.h"
#include "PageServices.h"
#include "TelemetryMonitor.h"
#include "common/AppError.h"
#include "infrastructure/config/AppConfig.h"
#include "infrastructure/database/DatabaseManager.h"

#include <QList>
#include <QObject>
#include <QString>

#include <memory>

namespace sio {

class MqttService;
class MqttCommandPublisher;

struct AppContextInitResult {
    bool ok = false;
    int errorCode = 0; // 5003 配置 / 5002 迁移等（DATA_SCHEMA §5）
    QString error;
};

class AppContext : public QObject {
    Q_OBJECT
public:
    explicit AppContext(QObject* parent = nullptr);
    ~AppContext() override;

    AppContext(const AppContext&) = delete;
    AppContext& operator=(const AppContext&) = delete;

    // 数据库打开 + 迁移 + 启动恢复 + 服务装配 + 信号接线 + 连接 Broker。
    // 失败时已回滚到可安全析构状态。
    AppContextInitResult initialize(const AppConfig& config);

    // ---- 访问器（装配级） ----
    const AppConfig& config() const { return m_cfg; }

    // 页面依赖集（呈现层唯一注入面；生命周期 = 本对象）。
    PageServices services();

    // Broker 连接状态（闸门/横幅数据源；页面经 ConnectionState 订阅）。
    bool brokerConnected() const { return m_connection.connected(); }
    ConnectionState& connectionState() { return m_connection; }

    // 设置页"应用并重连"：以新配置重建连接（disconnect → 延时 connect）。
    // 校验失败返回 false 并经 errorOccurred 上报。
    bool reconnectWithConfig(const MqttConfig& config);

    // 退出收尾（main 在 app.exec() 返回后调用）：停 MQTT 工作线程与查询/
    // 导出线程（连接随线程退出清理）→ WAL checkpoint(TRUNCATE)。幂等。
    void shutdownForExit();

public slots:
    // 设置页保存配置（写用户 INI：%APPDATA%/stm32-iot/qt-app.ini——仓库外，
    // AGENTS.md 凭据策略允许的落点）。返回是否写入成功。
    bool saveUserConfig(const MqttConfig& config, QString* errorOut);

signals:
    // 全局错误通道（主窗口状态栏；errorOccurred 的业务层复发射）。
    void errorOccurred(const sio::AppError& error);

private:
    void onBrokerConnection(bool connected);
    void wireService(); // initialize 内接线（值语义 queued）

    AppConfig m_cfg;

    // 声明顺序 = 析构逆序依赖：m_db 最后析构。
    std::unique_ptr<DatabaseManager> m_db;
    std::unique_ptr<MqttService> m_mqtt;
    std::unique_ptr<HistoryService> m_history;
    std::unique_ptr<CommandService> m_commands;
    std::unique_ptr<MqttCommandPublisher> m_publisher;
    std::unique_ptr<EventsFeed> m_events;
    std::unique_ptr<TelemetryMonitor> m_monitor;
    std::unique_ptr<DeviceRegistry> m_registry;
    ConnectionState m_connection;

    bool m_initialized = false;
};

} // namespace sio

#endif // SIO_BUSINESS_APPCONTEXT_H
