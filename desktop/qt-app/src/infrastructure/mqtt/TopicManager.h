// TopicManager.h — Topic 构造/解析/订阅过滤器（MQTT_PROTOCOL v1.2 §2）。
//
// 冻结约束：
//   - 根前缀 iot/v1/devices/{device_id}/，末段 ∈ telemetry|status|event|command|response；
//   - device_id 须符合 DATA_SCHEMA §1 ID 格式；
//   - Qt 订阅通配符 iot/v1/devices/+/<leaf>，但必须对收到的 Topic 做根前缀过滤
//     （收到消息一律再走 MessageValidator 步骤 1 的严格解析）。
#ifndef SIO_INFRA_MQTT_TOPICMANAGER_H
#define SIO_INFRA_MQTT_TOPICMANAGER_H

#include <QList>
#include <QString>

namespace sio {

struct ParsedTopic {
    QString deviceId;
    QString leaf;
};

class TopicManager {
public:
    // 设备 Topic 构造（leaf 已由调用方保证为五者之一；device_id 非法返回空串）。
    static QString deviceTopic(const QString& deviceId, const QString& leaf);

    // 严格解析（无通配符；步骤 1 校验的解析器）。
    static bool parse(const QString& topic, ParsedTopic* out);

    // Qt 端订阅过滤器（telemetry/status/event/response，QoS 1；CleanSession=true
    // 要求每次连接后重新订阅——由 MqttWorker 在 connected() 中执行）。
    static QList<QString> subscriptionFilters();
};

} // namespace sio

#endif // SIO_INFRA_MQTT_TOPICMANAGER_H
