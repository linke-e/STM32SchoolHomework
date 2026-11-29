// tst_business_telemetry.cpp — TelemetryMonitor/DeviceRegistry/MetricCatalog（Qt Test）。
//
// 覆盖（O5 重点项）：optional RSSI 未知语义、rejectedMetricCount"无效"呈现依据
//（missingExpectedKeys）、有界实时序列（Scope 3）、timestamp=null → 无效 QDateTime
//（不显示 epoch 0）、online/offline 仅由 status 决定、DB 基线 ⊕ 实时合并。
#include "business/DeviceRegistry.h"
#include "business/MetricCatalog.h"
#include "business/TelemetryMonitor.h"

#include <QTest>

namespace sio {

namespace {

SensorData makeSensor(const QString& sensorId, const QString& sensorType,
                      const QString& status, const QList<MetricValue>& metrics,
                      int errorCode = 0, const QString& errorMessage = QString(),
                      int rejectedCount = 0)
{
    SensorData s;
    s.sensorId = sensorId;
    s.sensorType = sensorType;
    s.status = status;
    s.errorCode = errorCode;
    s.errorMessage = errorMessage;
    s.metrics = metrics;
    s.rejectedMetricCount = rejectedCount;
    return s;
}

TelemetryData makeTelemetry(const QString& deviceId, qint64 receivedAtMs,
                            const QList<SensorData>& sensors,
                            bool validDeviceTimestamp = true)
{
    TelemetryData t;
    t.deviceId = deviceId;
    t.messageId = QStringLiteral("msg-%1").arg(receivedAtMs);
    t.sequence = quint32(receivedAtMs / 1000);
    t.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(receivedAtMs);
    if (validDeviceTimestamp)
        t.deviceTimestampUtc = t.receivedAtUtc;
    else
        t.deviceTimestampUtc = QDateTime(); // timestamp_utc_ms=null 语义
    t.mcuUptimeMs = 12345;
    t.sensors = sensors;
    return t;
}

MetricValue metric(const QString& key, double value, const QString& unit)
{
    MetricValue m;
    m.key = key;
    m.value = value;
    m.unit = unit;
    return m;
}

} // namespace

class TstBusinessTelemetry : public QObject {
    Q_OBJECT

private slots:
    // ---- 指标目录（DATA_SCHEMA §2 派生） ----
    void metricCatalogRegistry()
    {
        QCOMPARE(MetricCatalog::all().size(), 3);
        const MetricSpec* temp = MetricCatalog::find(QStringLiteral("temperature_c"));
        QVERIFY(temp);
        QCOMPARE(temp->unit, QStringLiteral("°C"));
        QCOMPARE(temp->minValue, -40.0);
        QCOMPARE(temp->maxValue, 80.0);
        const MetricSpec* lux = MetricCatalog::find(QStringLiteral("illuminance_lux"));
        QVERIFY(lux);
        QCOMPARE(lux->unit, QStringLiteral("lx"));
        QVERIFY(MetricCatalog::find(QStringLiteral("unknown_metric")) == nullptr);

        // 期望指标集（"无效"呈现依据）
        QCOMPARE(MetricCatalog::expectedMetricKeys(QStringLiteral("DHT22")).size(), 2);
        QCOMPARE(MetricCatalog::expectedMetricKeys(QStringLiteral("BH1750")).size(), 1);
        QVERIFY(MetricCatalog::expectedMetricKeys(QStringLiteral("UNKNOWN")).isEmpty());
        QCOMPARE(MetricCatalog::errorCodeLabel(1006), QStringLiteral("命令超时（无响应）"));
    }

    // ---- 实时聚合：最新值/序列/单位恒显示 ----
    void latestMetricAndBoundedSeries()
    {
        TelemetryMonitor monitor;
        const qint64 base = 1795000000000LL;
        for (int i = 0; i < 700; ++i) {
            monitor.onTelemetry(makeTelemetry(
                QStringLiteral("stm32_001"), base + i * 1000,
                { makeSensor(QStringLiteral("sensor_001"), QStringLiteral("DHT22"),
                             QStringLiteral("ok"),
                             { metric(QStringLiteral("temperature_c"), 25.0 + i * 0.1,
                                      QStringLiteral("°C")) }) }));
        }
        const auto latest = monitor.latestMetric(
            QStringLiteral("stm32_001"), QStringLiteral("sensor_001"),
            QStringLiteral("temperature_c"));
        QVERIFY(latest.has_value());
        QCOMPARE(latest->value, 25.0 + 699 * 0.1);
        QCOMPARE(latest->unit, QStringLiteral("°C")); // 单位透传恒显示

        // Scope 3：实时序列有界（≤600）
        const auto series = monitor.liveSeries(
            QStringLiteral("stm32_001"), QStringLiteral("sensor_001"),
            QStringLiteral("temperature_c"));
        QCOMPARE(series.size(), TelemetryMonitor::kMaxLivePoints);
        QCOMPARE(series.front().tUtcMs, base + 100 * 1000); // 最旧 100 条被丢弃
        QCOMPARE(series.back().tUtcMs, base + 699 * 1000);
        // 时间升序
        for (int i = 1; i < series.size(); ++i)
            QVERIFY(series[i].tUtcMs > series[i - 1].tUtcMs);
    }

    // ---- 无效样本呈现（O5 重点项之二）：缺失期望指标 + rejectedMetricCount ----
    void invalidSamplePresentation()
    {
        TelemetryMonitor monitor;
        // status=ok 但 humidity_rh 被拒收（越界），仅 temperature_c 有效
        monitor.onTelemetry(makeTelemetry(
            QStringLiteral("stm32_001"), 1795000000000LL,
            { makeSensor(QStringLiteral("sensor_001"), QStringLiteral("DHT22"),
                         QStringLiteral("ok"),
                         { metric(QStringLiteral("temperature_c"), 25.6,
                                  QStringLiteral("°C")) },
                         0, QString(), /*rejectedMetricCount=*/1) }));

        const auto sensors =
            monitor.sensorHealth(QStringLiteral("stm32_001"));
        QCOMPARE(sensors.size(), 1);
        QVERIFY(sensors[0].missingExpectedKeys.contains(
            QStringLiteral("humidity_rh")));
        QCOMPARE(sensors[0].rejectedMetricCount, 1);
        // 温度仍有效（合法 0 值 vs 无效由呈现层区分；此处值 25.6）
        QVERIFY(monitor.latestMetric(QStringLiteral("stm32_001"),
                                     QStringLiteral("sensor_001"),
                                     QStringLiteral("temperature_c"))
                    .has_value());
        // 湿度无样本（不产生 0 假值）
        QVERIFY(!monitor.latestMetric(QStringLiteral("stm32_001"),
                                      QStringLiteral("sensor_001"),
                                      QStringLiteral("humidity_rh"))
                     .has_value());

        // sensor 级错误：无任何 metrics，错误码保留（呈现层显示"—"+错误码，
        // 绝不显示数值/0）
        monitor.onTelemetry(makeTelemetry(
            QStringLiteral("stm32_002"), 1795000001000LL,
            { makeSensor(QStringLiteral("sensor_001"), QStringLiteral("DHT22"),
                         QStringLiteral("error"), {}, 2002,
                         QStringLiteral("value out of range")) }));
        const auto errSensors =
            monitor.sensorHealth(QStringLiteral("stm32_002"));
        QCOMPARE(errSensors[0].status, QStringLiteral("error"));
        QCOMPARE(errSensors[0].errorCode, 2002);
        QVERIFY(!monitor.latestMetric(QStringLiteral("stm32_002"),
                                      QStringLiteral("sensor_001"),
                                      QStringLiteral("temperature_c"))
                     .has_value());
        QVERIFY(!monitor.latestMetric(QStringLiteral("stm32_002"),
                                      QStringLiteral("sensor_001"),
                                      QStringLiteral("humidity_rh"))
                     .has_value());
    }

    // ---- timestamp_utc_ms=null → 无效 QDateTime（不得 epoch 0） ----
    void nullTimestampStaysInvalid()
    {
        TelemetryMonitor monitor;
        monitor.onTelemetry(makeTelemetry(
            QStringLiteral("stm32_001"), 1795000000000LL,
            { makeSensor(QStringLiteral("sensor_002"), QStringLiteral("BH1750"),
                         QStringLiteral("ok"),
                         { metric(QStringLiteral("illuminance_lux"), 350.5,
                                  QStringLiteral("lx")) }),
              makeSensor(QStringLiteral("sensor_001"), QStringLiteral("DHT22"),
                         QStringLiteral("ok"),
                         { metric(QStringLiteral("temperature_c"), 26.0,
                                  QStringLiteral("°C")) }) },
            /*validDeviceTimestamp=*/false));

        const auto latest = monitor.latestMetric(
            QStringLiteral("stm32_001"), QStringLiteral("sensor_002"),
            QStringLiteral("illuminance_lux"));
        QVERIFY(latest.has_value());
        QVERIFY(!latest->deviceTimestampUtc.isValid()); // 呈现层据此显示"未同步"
        QVERIFY(latest->receivedAtUtc.isValid());
        // sensorIdsOfMetric 反查（Dashboard 曲线/历史指标归属）
        const auto sensors = monitor.sensorIdsOfMetric(
            QStringLiteral("stm32_001"), QStringLiteral("illuminance_lux"));
        QCOMPARE(sensors.size(), 1);
        QCOMPARE(sensors[0], QStringLiteral("sensor_002"));
    }

    // ---- online/offline 仅由 status 决定 + optional RSSI 未知（O5 重点项之一） ----
    void deviceStateFromStatusOnly()
    {
        TelemetryMonitor monitor;
        // 只有遥测（无 status）→ unknown
        monitor.onTelemetry(makeTelemetry(
            QStringLiteral("stm32_001"), 1795000000000LL,
            { makeSensor(QStringLiteral("sensor_001"), QStringLiteral("DHT22"),
                         QStringLiteral("ok"), {}) }));
        QCOMPARE(monitor.deviceState(QStringLiteral("stm32_001")),
                 QStringLiteral("unknown"));
        QVERIFY(!monitor.lastStatus(QStringLiteral("stm32_001")).has_value());

        // 遗嘱：firmware 空 + RSSI nullopt + broker_connected=false
        DeviceStatus will;
        will.deviceId = QStringLiteral("stm32_001");
        will.state = QStringLiteral("offline");
        will.firmwareVersion = QString(); // 空 = 未知
        will.wifiRssiDbm = std::nullopt;  // nullopt = 未知
        will.brokerConnected = false;
        will.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(1795000005000LL);
        monitor.onStatus(will);
        QCOMPARE(monitor.deviceState(QStringLiteral("stm32_001")),
                 QStringLiteral("offline"));
        const auto st = monitor.lastStatus(QStringLiteral("stm32_001"));
        QVERIFY(st.has_value());
        QVERIFY(!st->wifiRssiDbm.has_value()); // 呈现层显示"未知"
        QVERIFY(st->firmwareVersion.isEmpty());

        // 上线快照：RSSI 有值
        DeviceStatus online;
        online.deviceId = QStringLiteral("stm32_001");
        online.state = QStringLiteral("online");
        online.firmwareVersion = QStringLiteral("1.0.0");
        online.wifiRssiDbm = -58;
        online.brokerConnected = true;
        online.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(1795000010000LL);
        monitor.onStatus(online);
        QCOMPARE(monitor.deviceState(QStringLiteral("stm32_001")),
                 QStringLiteral("online"));
        QCOMPARE(monitor.lastStatus(QStringLiteral("stm32_001"))->wifiRssiDbm,
                 std::optional<qint64>(-58));
    }

    // ---- DeviceRegistry：DB 基线 ⊕ 实时合并 ----
    void deviceRegistryMerge()
    {
        TelemetryMonitor monitor;
        DeviceRegistry registry(monitor);

        QList<DeviceRow> dbRows;
        DeviceRow row;
        row.deviceId = QStringLiteral("stm32_001");
        row.displayName = QStringLiteral("stm32_001");
        row.status = QStringLiteral("unknown");
        row.firmwareVersion = QStringLiteral("0.9.0"); // DB 旧版本
        row.lastSeenUtcMs = 1795000000000LL;
        row.createdAtUtcMs = 1794900000000LL;
        row.updatedAtUtcMs = 1795000000000LL;
        dbRows.append(row);
        registry.applyDbDevices(dbRows);

        QList<SensorRow> sensors;
        SensorRow sensor;
        sensor.deviceId = QStringLiteral("stm32_001");
        sensor.sensorId = QStringLiteral("sensor_001");
        sensor.sensorType = QStringLiteral("DHT22");
        sensor.displayName = QStringLiteral("sensor_001");
        sensor.enabled = true;
        sensors.append(sensor);
        registry.applyDbSensors(QStringLiteral("stm32_001"), sensors);

        // 合并前：unknown + DB 固件
        auto summaries = registry.summaries();
        QCOMPARE(summaries.size(), 1);
        QCOMPARE(summaries[0].status, QStringLiteral("unknown"));
        QCOMPARE(summaries[0].firmwareVersion, QStringLiteral("0.9.0"));
        QCOMPARE(summaries[0].sensorCount, 1);

        // 实时 status 覆盖：online + 新固件 + RSSI（last_seen 取较新者）
        DeviceStatus st;
        st.deviceId = QStringLiteral("stm32_001");
        st.state = QStringLiteral("online");
        st.firmwareVersion = QStringLiteral("1.0.0");
        st.wifiRssiDbm = -60;
        st.brokerConnected = true;
        st.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(1795000100000LL);
        monitor.onStatus(st);

        summaries = registry.summaries();
        QCOMPARE(summaries[0].status, QStringLiteral("online")); // 仅由 status 决定
        QCOMPARE(summaries[0].firmwareVersion, QStringLiteral("1.0.0"));
        QCOMPARE(summaries[0].wifiRssiDbm, std::optional<qint64>(-60));
        QCOMPARE(summaries[0].lastSeenUtcMs, qint64(1795000100000LL));
        QVERIFY(summaries[0].liveKnown);
        QVERIFY(registry.knowsDevice(QStringLiteral("stm32_001")));
        QVERIFY(!registry.knowsDevice(QStringLiteral("ghost")));

        // 仅实时已知设备（无 DB 行）→ 自动注册口径 displayName = device_id
        TelemetryData t = makeTelemetry(
            QStringLiteral("esp9_001"), 1795000200000LL,
            { makeSensor(QStringLiteral("sensor_001"), QStringLiteral("BH1750"),
                         QStringLiteral("ok"), {}) });
        monitor.onTelemetry(t);
        summaries = registry.summaries();
        QCOMPARE(summaries.size(), 2);
        bool found = false;
        for (const DeviceSummary& s : summaries) {
            if (s.deviceId == QStringLiteral("esp9_001")) {
                found = true;
                QCOMPARE(s.displayName, QStringLiteral("esp9_001"));
                QCOMPARE(s.status, QStringLiteral("unknown"));
            }
        }
        QVERIFY(found);
    }
};

} // namespace sio

QTEST_MAIN(sio::TstBusinessTelemetry)
#include "tst_business_telemetry.moc"
