// DeviceRegistry.cpp — 见头文件。
#include "business/DeviceRegistry.h"

#include <QSet>

#include <algorithm>

namespace sio {

DeviceRegistry::DeviceRegistry(TelemetryMonitor& monitor, QObject* parent)
    : QObject(parent)
    , m_monitor(monitor)
{
    // 实时状态变化 → 合并视图失效（惰性重建）
    connect(&m_monitor, &TelemetryMonitor::deviceStateChanged, this,
            [this](const QString& deviceId) { onMonitorChanged(deviceId); });
    connect(&m_monitor, &TelemetryMonitor::telemetryArrived, this,
            [this](const QString& deviceId) { onMonitorChanged(deviceId); });
}

void DeviceRegistry::onMonitorChanged(const QString& deviceId)
{
    if (m_dbDevices.contains(deviceId) || m_dbSensors.contains(deviceId)
        || m_monitor.lastStatus(deviceId).has_value()) {
        emit summariesChanged();
    }
}

void DeviceRegistry::applyDbDevices(const QList<DeviceRow>& rows)
{
    for (const DeviceRow& row : rows)
        m_dbDevices.insert(row.deviceId, row);
    emit summariesChanged();
}

void DeviceRegistry::applyDbSensors(const QString& deviceId,
                                    const QList<SensorRow>& rows)
{
    m_dbSensors.insert(deviceId, rows);
    // 首个遥测亦触发 sensorsChanged：sensorCount 汇总用 DB 数据
    emit sensorsChanged(deviceId);
    emit summariesChanged();
}

QList<DeviceSummary> DeviceRegistry::summaries() const
{
    QList<DeviceSummary> out;
    // 键集 = DB 设备 ∪ 实时已知设备
    QSet<QString> ids;
    for (auto it = m_dbDevices.cbegin(); it != m_dbDevices.cend(); ++it)
        ids.insert(it.key());
    const QList<QString> liveIds = m_monitor.deviceIds();
    for (const QString& id : liveIds)
        ids.insert(id);

    for (const QString& id : ids) {
        DeviceSummary s;
        s.deviceId = id;

        const auto dbIt = m_dbDevices.constFind(id);
        const bool hasDb = dbIt != m_dbDevices.cend();
        if (hasDb) {
            const DeviceRow& row = dbIt.value();
            s.displayName = row.displayName;
            s.status = row.status;
            s.firmwareVersion = row.firmwareVersion;
            s.lastSeenUtcMs = row.lastSeenUtcMs;
            s.createdAtUtcMs = row.createdAtUtcMs;
        } else {
            s.displayName = id; // 自动注册口径：display_name = device_id
            s.status = QStringLiteral("unknown");
        }

        // 实时覆盖（O5 重点项一：optional 未知语义透传）
        if (const auto st = m_monitor.lastStatus(id); st.has_value()) {
            s.liveKnown = true;
            s.status = st->state; // online/offline 仅由 status 决定
            if (!st->firmwareVersion.isEmpty())
                s.firmwareVersion = st->firmwareVersion;
            s.wifiRssiDbm = st->wifiRssiDbm;
        } else if (const auto act = m_monitor.lastActivity(id); act.has_value()) {
            s.liveKnown = true; // 有遥测但尚无 status
        }
        if (s.liveKnown) {
            if (const auto act = m_monitor.lastActivity(id); act.has_value()) {
                const qint64 liveMs = act->toMSecsSinceEpoch();
                if (!s.lastSeenUtcMs.has_value() || liveMs > *s.lastSeenUtcMs)
                    s.lastSeenUtcMs = liveMs;
            }
        }
        s.sensorCount = m_dbSensors.contains(id) ? m_dbSensors.value(id).size()
                                                 : m_monitor.sensorHealth(id).size();
        out.append(s);
    }

    std::sort(out.begin(), out.end(),
              [](const DeviceSummary& a, const DeviceSummary& b) {
                  return a.deviceId < b.deviceId;
              });
    return out;
}

QList<SensorRow> DeviceRegistry::sensors(const QString& deviceId) const
{
    return m_dbSensors.contains(deviceId) ? m_dbSensors.value(deviceId)
                                          : QList<SensorRow>();
}

bool DeviceRegistry::knowsDevice(const QString& deviceId) const
{
    return m_dbDevices.contains(deviceId) || m_monitor.lastStatus(deviceId).has_value()
           || m_monitor.lastActivity(deviceId).has_value();
}

} // namespace sio
