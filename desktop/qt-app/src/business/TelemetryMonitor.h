// TelemetryMonitor.h — 实时遥测/设备状态聚合用例（Business 层，UI 线程单实例）。
//
// 职责（任务书 Scope 2/3 + O5 重点项）：
//   - 消费 MqttService::telemetryReceived / deviceStatusChanged（值语义，queued），
//     维护每设备实时状态：最新指标值（含单位）、传感器健康、最近活动时间；
//   - 实时曲线数据源：每 (device,sensor,metric) 有界环形序列（≤kMaxLivePoints，
//     Scope 3"限制历史点数量"）；
//   - **无效样本呈现**（O5 重点项之二，REC-T04-O5-001 §1）：
//     status≠ok → sensorErrorInfo（错误码/文案）；status=ok 且 rejectedMetricCount>0
//     → 期望指标中缺失者呈现"无效"（缺失本身不产生样本点，曲线天然断线不画 0）。
// 线程约束：仅 UI 线程访问（MqttService 信号 queued 到主线程）。
#ifndef SIO_BUSINESS_TELEMETRYMONITOR_H
#define SIO_BUSINESS_TELEMETRYMONITOR_H

#include "domain/DomainModels.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>

#include <optional>

namespace sio {

// 实时曲线样本（x = receivedAtUtcMs——设备时间可能未同步/回绕，到达时间恒单调可用）。
struct LiveSample {
    qint64 tUtcMs = 0;
    double value = 0.0;
};

// 单传感器实时健康（呈现直接消费）。
struct SensorLive {
    QString sensorId;
    QString sensorType;
    QString status;             // ok | error | unavailable（未知类型原样展示）
    int errorCode = 0;
    QString errorMessage;
    int rejectedMetricCount = 0;
    // status=ok 时的期望指标键集（MetricCatalog::expectedMetricKeys）中
    // **未出现**在本次有效 metrics 里的键 → 呈现"无效"；为空集 = 全部正常。
    QList<QString> missingExpectedKeys;
    QDateTime receivedAtUtc;
};

// 单指标实时值（含单位，恒显示）。
struct MetricLive {
    QString deviceId;
    QString sensorId;
    QString metricKey;
    double value = 0.0;
    QString unit;
    QDateTime receivedAtUtc;      // 到达时刻
    QDateTime deviceTimestampUtc; // 可能无效（未同步）——呈现"未同步"
};

class TelemetryMonitor : public QObject {
    Q_OBJECT
public:
    // 实时曲线点上限（Scope 3）。超出丢弃最旧。
    static constexpr int kMaxLivePoints = 600;

    explicit TelemetryMonitor(QObject* parent = nullptr);

    // MqttService 信号接收槽（AppContext 接线；测试可直接调用）。
    void onTelemetry(const TelemetryData& data);
    void onStatus(const DeviceStatus& status);

    // ---- 查询（UI 线程） ----
    QList<QString> deviceIds() const;

    // 设备在线状态："online" | "offline" | "unknown"（仅由 status 消息决定；
    // DB 兜底合并走 DeviceRegistry）。
    QString deviceState(const QString& deviceId) const;

    // 最近一次 status 的完整快照（无 status → nullopt）。
    std::optional<DeviceStatus> lastStatus(const QString& deviceId) const;

    // 最近活动（遥测/事件/响应到达时刻；无 → nullopt）。
    std::optional<QDateTime> lastActivity(const QString& deviceId) const;

    // 指标实时值（不存在 → nullopt）。
    std::optional<MetricLive> latestMetric(const QString& deviceId,
                                           const QString& sensorId,
                                           const QString& metricKey) const;

    // 该指标当前归属的 sensorId 列表（按最近遥测的 latestMetrics 反查；
    // 用于"指标卡片/曲线"场景下 sensorId 未知的情况。无 → 空表）。
    QList<QString> sensorIdsOfMetric(const QString& deviceId,
                                     const QString& metricKey) const;

    // 指标实时序列（有界；时间升序）。
    QVector<LiveSample> liveSeries(const QString& deviceId,
                                   const QString& sensorId,
                                   const QString& metricKey) const;

    // 传感器实时健康表（最近一条遥测的 sensors；无 → 空表）。
    QList<SensorLive> sensorHealth(const QString& deviceId) const;

    // 最近一条原始遥测（含 messageId/sequence 等；无 → nullopt）。
    std::optional<TelemetryData> latestTelemetry(const QString& deviceId) const;

signals:
    // 遥测到达（页面据此刷新卡片/曲线）；deviceId = 数据所属设备。
    void telemetryArrived(const QString& deviceId);
    // 状态变化（online/offline 切换或固件/RSSI 更新）。
    void deviceStateChanged(const QString& deviceId);

private:
    struct DeviceLive {
        QString state = QStringLiteral("unknown"); // 最后到达的 status.state
        std::optional<DeviceStatus> status;        // 最近一条 status 快照
        std::optional<QDateTime> lastActivity;
        std::optional<TelemetryData> latest;       // 最近一条遥测
        QHash<QString, SensorLive> sensors;        // key = sensorId
        QHash<QString, MetricLive> latestMetrics;  // key = sensorId + '/' + metricKey
        QHash<QString, QVector<LiveSample>> series; // 同 key；有界
    };

    static QString metricKey2(const QString& sensorId, const QString& metricKey)
    {
        return sensorId + QLatin1Char('/') + metricKey;
    }

    QHash<QString, DeviceLive> m_devices; // key = deviceId
};

} // namespace sio

#endif // SIO_BUSINESS_TELEMETRYMONITOR_H
