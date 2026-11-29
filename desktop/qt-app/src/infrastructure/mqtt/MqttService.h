// MqttService.h — Infrastructure → Business 公共 MQTT 服务（INTERFACE_CONTRACTS
// v1.2「Qt Infrastructure → Business API」：方法集与信号集 [FROZEN]）。
//
// 公共 API 形状（[FROZEN]：INTERFACE_CONTRACTS v1.2.1；三方法/六信号形状经
// ADR-0005 J4 核验通过，构造器注入 DatabaseManager& 属实现细节）：
//   void connectToBroker(const MqttConfig& config);
//   void disconnectFromBroker();
//   void publishCommand(const QString& deviceId, const CommandRequest& request);
//   signals: telemetryReceived / deviceStatusChanged / eventReceived /
//            commandResponseReceived / connectionStateChanged / errorOccurred
//
// 线程约束（API 使用说明详见 infrastructure/docs/API_USAGE.md）：
//   - 本对象在其构造线程（通常主线程）上调用全部公共方法；
//   - 内部实现运行于独立工作线程；所有信号以值语义跨线程投递（queued），
//     接收方不得持有内部指针；
//   - 错误语义：AppError 携带 DATA_SCHEMA §5 注册码（本地新增码 5003/5004
//     未注册、待 ADR）、message、subsystem、retryable。
//
// publishCommand 语义（任务书"实现的接口"）：
//   - deviceId 以参数为准（覆盖 request.deviceId）；command_id 为空时由本层生成；
//   - 发布前校验 ID 格式/白名单/键集（失败经 errorOccurred 携带 1001/1002/1003）；
//   - 先落 command_history(pending) 再发布；本地超时（默认 5000 ms，可配）经
//     commandResponseReceived 呈现 result=timeout/1006；迟到 response 仍会发出
//     （UI 可提示，不得改变已呈现终态）。
#ifndef SIO_INFRA_MQTT_MQTTSERVICE_H
#define SIO_INFRA_MQTT_MQTTSERVICE_H

#include "common/AppError.h"
#include "domain/DomainModels.h"
#include "infrastructure/mqtt/MqttConfig.h"

#include <QObject>
#include <QString>

namespace sio {

class DatabaseManager;
class MqttWorker;

class MqttService : public QObject {
    Q_OBJECT
public:
    // db 供命令历史/状态持久化使用（工作线程内按线程创建连接）。
    explicit MqttService(DatabaseManager& db, QObject* parent = nullptr);
    ~MqttService() override;

    void connectToBroker(const MqttConfig& config);
    void disconnectFromBroker();
    void publishCommand(const QString& deviceId, const CommandRequest& request);

signals:
    void telemetryReceived(const sio::TelemetryData& data);
    void deviceStatusChanged(const sio::DeviceStatus& status);
    void eventReceived(const sio::DeviceEvent& event);
    void commandResponseReceived(const sio::CommandResponse& response);
    void connectionStateChanged(bool connected);
    void errorOccurred(const sio::AppError& error);

private:
    static void ensureMetatypesRegistered();

    DatabaseManager& m_db;
    class WorkerThread;
    WorkerThread* m_thread = nullptr;
    MqttWorker* m_worker = nullptr;
};

} // namespace sio

#endif // SIO_INFRA_MQTT_MQTTSERVICE_H
