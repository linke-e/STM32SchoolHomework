// MqttService.cpp — 公共服务实现：线程托管 + 信号转发（形状冻结）。
#include "infrastructure/mqtt/MqttService.h"

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/logging/Logger.h"
#include "infrastructure/mqtt/MqttWorker.h"

#include <QThread>
#include <QTimer>

namespace sio {

// 独立线程类：仅承载 worker（对象名用于连接命名/日志可读性）。
class MqttService::WorkerThread : public QThread {
public:
    explicit WorkerThread(MqttWorker* worker) : m_worker(worker)
    {
        setObjectName(QStringLiteral("mqtt-worker"));
    }
    void shutdown()
    {
        // stop 槽经 queued 投递到工作线程后退出事件循环
        QMetaObject::invokeMethod(m_worker, &MqttWorker::stop, Qt::QueuedConnection);
        quit();
        wait(5000);
    }

private:
    MqttWorker* m_worker;
};

void MqttService::ensureMetatypesRegistered()
{
    // queued 信号/queued 方法调用值语义投递所需（一次性注册；幂等）
    qRegisterMetaType<TelemetryData>("sio::TelemetryData");
    qRegisterMetaType<DeviceStatus>("sio::DeviceStatus");
    qRegisterMetaType<DeviceEvent>("sio::DeviceEvent");
    qRegisterMetaType<CommandResponse>("sio::CommandResponse");
    qRegisterMetaType<CommandRequest>("sio::CommandRequest");
    qRegisterMetaType<AppError>("sio::AppError");
    qRegisterMetaType<MqttConfig>("sio::MqttConfig");
}

MqttService::MqttService(DatabaseManager& db, QObject* parent)
    : QObject(parent)
    , m_db(db)
{
    ensureMetatypesRegistered();
    m_worker = new MqttWorker(db); // 无 parent：所有权归线程迁移
    m_thread = new WorkerThread(m_worker);
    m_worker->moveToThread(m_thread);
    m_thread->start();

    // 信号转发：worker 在工作线程发射 → 排队投递到本对象所在线程。
    // 形状与冻结信号集一致（直接连接到同名信号）。
    connect(m_worker, &MqttWorker::telemetryReceived, this,
            &MqttService::telemetryReceived);
    connect(m_worker, &MqttWorker::deviceStatusChanged, this,
            &MqttService::deviceStatusChanged);
    connect(m_worker, &MqttWorker::eventReceived, this, &MqttService::eventReceived);
    connect(m_worker, &MqttWorker::commandResponseReceived, this,
            &MqttService::commandResponseReceived);
    connect(m_worker, &MqttWorker::connectionStateChanged, this,
            &MqttService::connectionStateChanged);
    connect(m_worker, &MqttWorker::errorOccurred, this, &MqttService::errorOccurred);
}

MqttService::~MqttService()
{
    if (m_thread) {
        m_thread->shutdown();
        delete m_thread; // QThread 析构要求线程已结束
        m_thread = nullptr;
        delete m_worker;
        m_worker = nullptr;
    }
}

void MqttService::connectToBroker(const MqttConfig& config)
{
    // PMF 重载：参数按声明类型（const MqttConfig&）逐值捕获后排队投递。
    QMetaObject::invokeMethod(m_worker, &MqttWorker::startConnect,
                              Qt::QueuedConnection, config);
}

void MqttService::disconnectFromBroker()
{
    QMetaObject::invokeMethod(m_worker, &MqttWorker::stop, Qt::QueuedConnection);
}

void MqttService::publishCommand(const QString& deviceId, const CommandRequest& requestIn)
{
    CommandRequest request = requestIn;
    request.deviceId = deviceId; // 参数为准（冻结签名双入口的归一）
    QMetaObject::invokeMethod(m_worker, &MqttWorker::handlePublishCommand,
                              Qt::QueuedConnection, request);
}

} // namespace sio
