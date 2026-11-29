// PageServices.h — 页面依赖集（Business → Presentation 的唯一注入面）。
//
// 设计意图：呈现层页面只依赖**用例对象**（Monitor/Registry/EventsFeed/
// CommandService/HistoryService）+ 连接状态通知器 + 少量配置/动作回调，
// 不依赖装配根 AppContext（UI 边界强化：页面无法触达 MqttService/DB）。
// AppContext::services() 生成生产注入集；演示抓图工具（presentation/demo）
// 以同一结构注入演示用例（无网络/无真实 Broker），实现"真实页面 × 演示数据"。
#ifndef SIO_BUSINESS_PAGESERVICES_H
#define SIO_BUSINESS_PAGESERVICES_H

#include "CommandService.h"
#include "DeviceRegistry.h"
#include "EventsFeed.h"
#include "HistoryService.h"
#include "TelemetryMonitor.h"
#include "common/AppError.h"
#include "infrastructure/config/AppConfig.h"
#include "infrastructure/mqtt/MqttConfig.h"

#include <functional>

class QObject;

namespace sio {

// Broker 连接状态通知器（信号源；AppContext 由 MqttService 信号驱动，
// 演示工具直接 set）。
class ConnectionState : public QObject {
    Q_OBJECT
public:
    explicit ConnectionState(QObject* parent = nullptr) : QObject(parent) {}

    bool connected() const { return m_connected; }
    void setConnected(bool up)
    {
        if (m_connected != up) {
            m_connected = up;
            emit changed(up);
        }
    }
    // 全局错误通道（errorOccurred 转发；页面呈现于状态栏/横幅）。
    void reportError(const AppError& error) { emit errorOccurred(error); }

signals:
    void changed(bool connected);
    void errorOccurred(const sio::AppError& error);

private:
    bool m_connected = false;
};

// 页面依赖集（值结构：引用 + 回调；由装配方构造）。
struct PageServices {
    TelemetryMonitor& telemetry;
    DeviceRegistry& devices;
    EventsFeed& events;
    CommandService& commands;
    HistoryService& history;
    ConnectionState& connection;

    std::function<const MqttConfig&()> configOf;   // Broker 段（命令页超时提示）
    std::function<const AppConfig&()> appConfigOf; // 全量配置（设置页含 DB 路径）
    // 设置页"应用并重连"（校验失败返回 false，错误经 connection.errorOccurred）。
    std::function<bool(const MqttConfig&)> reconnectOf;
    // 设置页"保存配置"（写用户 INI；失败时 errorOut 带原因）。
    std::function<bool(const MqttConfig&, QString*)> saveConfigOf;
};

} // namespace sio

#endif // SIO_BUSINESS_PAGESERVICES_H
