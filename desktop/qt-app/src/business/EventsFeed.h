// EventsFeed.h — 实时事件流用例（有界缓冲，最新在前）。
//
// AppContext 将 MqttService::eventReceived 接入 onEvent；事件页消费
// events() 快照 + eventArrived 增量信号。与 MQTT 解耦（AppContext 外
// ——如演示工具——可直接喂入 DeviceEvent）。
#ifndef SIO_BUSINESS_EVENTSFEED_H
#define SIO_BUSINESS_EVENTSFEED_H

#include "domain/DomainModels.h"

#include <QList>
#include <QObject>
#include <QString>

namespace sio {

class EventsFeed : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxLiveEvents = 200; // 实时事件缓冲上限

    explicit EventsFeed(QObject* parent = nullptr) : QObject(parent) {}

    // 事件接入（AppContext 接线 MqttService::eventReceived；测试/演示直调）。
    void onEvent(const DeviceEvent& event)
    {
        m_events.prepend(event);
        if (m_events.size() > kMaxLiveEvents)
            m_events.resize(kMaxLiveEvents);
        emit eventArrived(event);
    }

    // 当前快照（最新在前；有界）。
    const QList<DeviceEvent>& events() const { return m_events; }

signals:
    void eventArrived(const sio::DeviceEvent& event);

private:
    QList<DeviceEvent> m_events;
};

} // namespace sio

#endif // SIO_BUSINESS_EVENTSFEED_H
