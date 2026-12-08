// MqttWorker.h — MQTT 工作对象（驻留独立 QThread；MqttService 的实现细节）。
//
// 线程模型（SOFTWARE_ARCHITECTURE §5）：
//   - 本对象的所有槽在工作线程内执行；QMqttClient、命令簿、限频/去重状态、
//     以及四个 Repository（线程专属连接 purpose="mqtt"）都在该线程使用；
//   - 对外一律以值语义信号（auto/queued connection）跨线程传递；
//   - 不跨线程共享 QSqlDatabase。
#ifndef SIO_INFRA_MQTT_MQTTWORKER_H
#define SIO_INFRA_MQTT_MQTTWORKER_H

#include "common/AppError.h"
#include "domain/DomainModels.h"
#include "infrastructure/database/CommandRepository.h"
#include "infrastructure/database/DeviceRepository.h"
#include "infrastructure/database/EventRepository.h"
#include "infrastructure/database/TelemetryRepository.h"
#include "infrastructure/mqtt/MqttConfig.h"
#include "infrastructure/mqtt/CommandBook.h"
#include "infrastructure/protocol/Hygiene.h"
#include "infrastructure/protocol/MessageValidator.h"

#include <QByteArray>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QtMqtt/qmqttclient.h>

#include <memory>

namespace sio {

class DatabaseManager;

class MqttWorker : public QObject {
    Q_OBJECT
public:
    explicit MqttWorker(DatabaseManager& db, QObject* parent = nullptr);
    ~MqttWorker() override;

public slots:
    // 连接（校验配置 → 构建 QMqttClient → connectToHost）。
    void startConnect(const MqttConfig& config);
    // 主动断开并停止重连。
    void stop();
    // 发布命令（八步校验镜像 + 白名单 + 键集；先落 pending 再发布）。
    void handlePublishCommand(const CommandRequest& request);
    // 超时扫描（内部定时器周期调用）。
    void tick();

signals:
    void telemetryReceived(const sio::TelemetryData& data);
    void deviceStatusChanged(const sio::DeviceStatus& status);
    void eventReceived(const sio::DeviceEvent& event);
    void commandResponseReceived(const sio::CommandResponse& response);
    void connectionStateChanged(bool connected);
    void errorOccurred(const sio::AppError& error);

private slots:
    void onConnected();
    void onDisconnected();
    void onError(QMqttClient::ClientError error);
    void onMessage(const QByteArray& message, const QMqttTopicName& topic);

private:
    // CR-T03-4：QMqttClient 必须在使用线程构造——其 QMqttConnection 为
    // QMqttClientPrivate 值成员（qmqttclient_p.h:40，非 child），moveToThread
    // 不迁移；主线程构造会导致 socket/notifier/状态机全链跨线程（告警+握手
    // 失败+UB）。由 startConnect 在本线程首次调用（幂等）。
    void createClient();
    void subscribeAll();
    // CR-T03-8：订阅必须等到 Broker 的 SUBACK 确认才算完成
    void onSubscribeTimeout();
    void checkSubscribeConfirmed();
    static QString subscriptionStateName(int state);
    void scheduleReconnect();
    void emitError(int code, const QString& message, bool retryable,
                   const QString& detail = QString());
    void handleTelemetry(const ValidatedMessage& msg, const QByteArray& raw, qint64 now);
    void handleStatus(const ValidatedMessage& msg, const QByteArray& raw, qint64 now);
    void handleEvent(const ValidatedMessage& msg, const QByteArray& raw, qint64 now);
    void handleResponse(const ValidatedMessage& msg, const QByteArray& raw, qint64 now);
    void logReject(const QString& topic, const ValidationFailure& f) const;
    // CR-T03-7：接收/丢弃/入库计数健康检查（周期统计 + 停滞告警）。
    void logIngestHealth(qint64 now);

    MqttConfig m_config;
    QMqttClient* m_client = nullptr;
    QTimer* m_reconnectTimer = nullptr;
    QTimer* m_tickTimer = nullptr;
    QTimer* m_subscribeTimer = nullptr; // SUBACK 确认超时（CR-T03-8）
    int m_backoffMs = 0;
    bool m_stopping = false;
    bool m_connected = false;
    qint64 m_connectedSinceMs = 0;   // 本次连接建立时刻（无消息告警用）
    qint64 m_lastStatsLogMs = 0;     // 周期统计行节流
    qint64 m_lastStallWarnMs = 0;    // 停滞告警节流

    MessageValidator m_validator;
    MessageIdDedup m_dedup{ 8192 };
    RateLimiter m_sensorErrorLimiter{ 60000 };
    SequenceTracker m_seqTracker;
    CommandBook m_book;

    DeviceRepository m_devices;
    EventRepository m_events;
    TelemetryRepository m_telemetry;
    CommandRepository m_commands;

    QList<QMqttSubscription*> m_subscriptions;
    // CR-T03-8：已收到 SUBACK 的过滤器 + 本轮订阅尝试计数
    QSet<QString> m_confirmedSubscriptions;
    int m_subscribeAttempt = 0;
    bool m_subscribeConfirmed = false;
};

} // namespace sio

#endif // SIO_INFRA_MQTT_MQTTWORKER_H
