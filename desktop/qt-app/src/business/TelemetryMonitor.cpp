// TelemetryMonitor.cpp — 见头文件。
#include "business/TelemetryMonitor.h"

#include "business/MetricCatalog.h"

namespace sio {

TelemetryMonitor::TelemetryMonitor(QObject* parent) : QObject(parent) {}

void TelemetryMonitor::onTelemetry(const TelemetryData& data)
{
    DeviceLive& dev = m_devices[data.deviceId]; // 首次遥测即登记（自动注册语义）
    dev.lastActivity = data.receivedAtUtc;
    dev.latest = data;

    for (const SensorData& sensor : data.sensors) {
        // ---- 传感器健康 ----
        SensorLive live;
        live.sensorId = sensor.sensorId;
        live.sensorType = sensor.sensorType;
        live.status = sensor.status;
        live.errorCode = sensor.errorCode;
        live.errorMessage = sensor.errorMessage;
        live.rejectedMetricCount = sensor.rejectedMetricCount;
        live.receivedAtUtc = data.receivedAtUtc;
        if (sensor.status == QLatin1String("ok")) {
            // 期望指标集 − 实际有效集 = 被拒收/缺失项 → 呈现"无效"
            const QList<QString> expected =
                MetricCatalog::expectedMetricKeys(sensor.sensorType);
            for (const QString& key : expected) {
                bool present = false;
                for (const MetricValue& mv : sensor.metrics) {
                    if (mv.key == key) {
                        present = true;
                        break;
                    }
                }
                if (!present)
                    live.missingExpectedKeys.append(key);
            }
        }
        dev.sensors.insert(sensor.sensorId, live);

        // ---- 指标实时值 + 有界序列 ----
        for (const MetricValue& mv : sensor.metrics) {
            MetricLive ml;
            ml.deviceId = data.deviceId;
            ml.sensorId = sensor.sensorId;
            ml.metricKey = mv.key;
            ml.value = mv.value;
            ml.unit = mv.unit;
            ml.receivedAtUtc = data.receivedAtUtc;
            ml.deviceTimestampUtc = data.deviceTimestampUtc;
            const QString key2 = metricKey2(sensor.sensorId, mv.key);
            dev.latestMetrics.insert(key2, ml);

            QVector<LiveSample>& series = dev.series[key2];
            series.append(LiveSample{ data.receivedAtUtc.toMSecsSinceEpoch(),
                                      mv.value });
            if (series.size() > kMaxLivePoints) {
                const int excess = series.size() - kMaxLivePoints;
                series.remove(0, excess); // 丢弃最旧（有界环形语义）
            }
        }
    }

    emit telemetryArrived(data.deviceId);
}

void TelemetryMonitor::onStatus(const DeviceStatus& status)
{
    DeviceLive& dev = m_devices[status.deviceId];
    dev.state = status.state;
    dev.status = status;
    dev.lastActivity = status.receivedAtUtc;
    // 状态/固件/RSSI 任何刷新都通知页面（页面自行决定是否重绘）
    emit deviceStateChanged(status.deviceId);
}

QList<QString> TelemetryMonitor::deviceIds() const
{
    return m_devices.keys();
}

QString TelemetryMonitor::deviceState(const QString& deviceId) const
{
    const auto it = m_devices.constFind(deviceId);
    return it == m_devices.cend() ? QStringLiteral("unknown")
                                  : it->state;
}

std::optional<DeviceStatus> TelemetryMonitor::lastStatus(
    const QString& deviceId) const
{
    const auto it = m_devices.constFind(deviceId);
    if (it == m_devices.cend() || !it->status.has_value())
        return std::nullopt;
    return it->status;
}

std::optional<QDateTime> TelemetryMonitor::lastActivity(
    const QString& deviceId) const
{
    const auto it = m_devices.constFind(deviceId);
    if (it == m_devices.cend() || !it->lastActivity.has_value())
        return std::nullopt;
    return it->lastActivity;
}

std::optional<MetricLive> TelemetryMonitor::latestMetric(
    const QString& deviceId, const QString& sensorId,
    const QString& metricKey) const
{
    const auto it = m_devices.constFind(deviceId);
    if (it == m_devices.cend())
        return std::nullopt;
    const auto mit = it->latestMetrics.constFind(metricKey2(sensorId, metricKey));
    if (mit == it->latestMetrics.cend())
        return std::nullopt;
    return mit.value();
}

QList<QString> TelemetryMonitor::sensorIdsOfMetric(const QString& deviceId,
                                                   const QString& metricKey) const
{
    QList<QString> out;
    const auto it = m_devices.constFind(deviceId);
    if (it == m_devices.cend())
        return out;
    const QLatin1Char sep('/');
    for (auto mit = it->latestMetrics.cbegin(); mit != it->latestMetrics.cend();
         ++mit) {
        const QString composite = mit.key();
        const int pos = composite.indexOf(sep);
        if (pos > 0 && composite.mid(pos + 1) == metricKey)
            out.append(composite.left(pos));
    }
    return out;
}

QVector<LiveSample> TelemetryMonitor::liveSeries(const QString& deviceId,
                                                 const QString& sensorId,
                                                 const QString& metricKey) const
{
    const auto it = m_devices.constFind(deviceId);
    if (it == m_devices.cend())
        return {};
    const auto sit = it->series.constFind(metricKey2(sensorId, metricKey));
    return sit == it->series.cend() ? QVector<LiveSample>() : sit.value();
}

QList<SensorLive> TelemetryMonitor::sensorHealth(const QString& deviceId) const
{
    const auto it = m_devices.constFind(deviceId);
    if (it == m_devices.cend())
        return {};
    return it->sensors.values();
}

std::optional<TelemetryData> TelemetryMonitor::latestTelemetry(
    const QString& deviceId) const
{
    const auto it = m_devices.constFind(deviceId);
    if (it == m_devices.cend() || !it->latest.has_value())
        return std::nullopt;
    return it->latest;
}

} // namespace sio
