// tst_business_history.cpp — HistoryService 异步查询/分页游标/CSV 导出（Qt Test）。
//
// 覆盖（DATABASE_SCHEMA §7 冻结约束）：全部查询经工作线程（UI 线程零 SQL）；
// 强制 LIMIT 分页 + 复合游标推进；CSV 分批导出（UTF-8 BOM + 表头 + 列序 +
// 设备时间 null → 空字段）；事件/命令查询过滤。种子数据经 FROZEN Repository
// 写入（库内仅有效样本——无效样本不入库是协议既定行为，呈现层语义由
// tst_business_telemetry 覆盖）。
#include "business/HistoryService.h"
#include "infrastructure/database/CommandRepository.h"
#include "infrastructure/database/DeviceRepository.h"
#include "infrastructure/database/EventRepository.h"
#include "infrastructure/database/TelemetryRepository.h"

#include "TestDb.h"

#include <QFile>
#include <QSignalSpy>
#include <QTest>

#include <memory>
#include <optional>

namespace sio {

namespace {

TelemetryData makeTelemetry(const QString& deviceId, int index,
                            qint64 receivedAtMs)
{
    TelemetryData t;
    t.deviceId = deviceId;
    t.messageId = QStringLiteral("m%1").arg(index, 8, 10, QLatin1Char('0'));
    t.sequence = quint32(index);
    t.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(receivedAtMs);
    t.deviceTimestampUtc = t.receivedAtUtc;
    t.mcuUptimeMs = 1000 * quint32(index + 1);

    SensorData sensor;
    sensor.sensorId = QStringLiteral("sensor_001");
    sensor.sensorType = QStringLiteral("DHT22");
    sensor.status = QStringLiteral("ok");
    sensor.errorCode = 0;
    MetricValue temp;
    temp.key = QStringLiteral("temperature_c");
    temp.value = 20.0 + index % 100 * 0.1;
    temp.unit = QStringLiteral("°C");
    MetricValue hum;
    hum.key = QStringLiteral("humidity_rh");
    hum.value = 50.0 + index % 50 * 0.2;
    hum.unit = QStringLiteral("%RH");
    sensor.metrics = { temp, hum };
    t.sensors = { sensor };
    return t;
}

} // namespace

class TstBusinessHistory : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        // 每个用例独立临时库（message_id 主键跨用例不可复用）
        m_db = std::make_unique<sio::test::TestDb>();
        QVERIFY(m_db->initMigrated());
    }

    // ---- 分页游标推进（ValueRowQuery，limit 1000 默认；按 value 行计——
    //      每条消息 2 个指标 → 行数 = 消息数 × 2） ----
    void paginationCursor()
    {
        constexpr int kMessages = 2500;
        constexpr qint64 kRowsPerMessage = 2; // temperature_c + humidity_rh
        const qint64 base = 1795000000000LL;
        for (int i = 0; i < kMessages; ++i) {
            TelemetryRepository repo(m_db->db, QStringLiteral("test"));
            auto r = repo.insertTelemetry(
                makeTelemetry(QStringLiteral("stm32_001"), i,
                              base + qint64(i) * 1000),
                QStringLiteral("{}"), {});
            QVERIFY(r.isOk());
        }

        HistoryService service(m_db->db);
        ValueRowQuery q;
        q.deviceId = QStringLiteral("stm32_001");
        q.fromUtcMs = base;
        q.toUtcMs = base + qint64(kMessages) * 1000;

        QSignalSpy rowsSpy(&service, &HistoryService::valueRowsReady);
        const int req = service.requestValueRows(q);
        QCOMPARE(req, 1);
        QVERIFY(rowsSpy.wait(10000));
        QCOMPARE(rowsSpy.size(), 1);
        {
            const auto result = rowsSpy.at(0).at(1).value<ValueRowsResult>();
            QVERIFY(result.ok);
            QCOMPARE(result.page.items.size(), kDefaultPageLimit);
            QVERIFY(result.page.hasMore);
            QVERIFY(result.page.nextCursorUtcMs.has_value());
            QVERIFY(result.page.nextCursorId.has_value());
            // DESC：首行 = 最新消息（DESC 新→旧）
            QCOMPARE(result.page.items.first().receivedAtUtcMs,
                     base + qint64(kMessages - 1) * 1000);
        }

        // 逐页推进（应恰好 5 页 × 1000 行 = 5000 行；第 6 页空、hasMore=false）
        qint64 previousFirst = base + qint64(kMessages - 1) * 1000;
        qint64 totalSeen = 0;
        int page = 1;
        while (true) {
            const auto result = rowsSpy.at(0).at(1).value<ValueRowsResult>();
            QVERIFY(result.ok);
            totalSeen += result.page.items.size();
            // 游标严格递减（DESC 推进）
            QVERIFY(result.page.items.first().receivedAtUtcMs <= previousFirst);
            previousFirst = result.page.items.first().receivedAtUtcMs;
            if (!result.page.hasMore || result.page.items.isEmpty())
                break;
            QVERIFY(result.page.nextCursorUtcMs.has_value());
            q.cursorUtcMs = result.page.nextCursorUtcMs;
            q.cursorMessageId = result.page.nextCursorId;
            rowsSpy.clear();
            ++page;
            service.requestValueRows(q);
            QVERIFY(rowsSpy.wait(10000));
            QVERIFY(page <= 6); // 防死循环
        }
        QCOMPARE(page, 5);
        QCOMPARE(totalSeen, kMessages * kRowsPerMessage);
        QCOMPARE(rowsSpy.at(0).at(1).value<ValueRowsResult>().page.items.size(),
                 kMessages * kRowsPerMessage - 4 * kDefaultPageLimit); // 末页 1000
    }

    // ---- 曲线查询（时间窗过滤 + 指标归属） ----
    void seriesQueryWindow()
    {
        constexpr int kTotal = 300;
        const qint64 base = 1795000000000LL;
        for (int i = 0; i < kTotal; ++i) {
            TelemetryRepository repo(m_db->db, QStringLiteral("test"));
            auto r = repo.insertTelemetry(
                makeTelemetry(QStringLiteral("stm32_001"), i,
                              base + qint64(i) * 1000),
                QStringLiteral("{}"), {});
            QVERIFY(r.isOk());
        }

        HistoryService service(m_db->db);
        SeriesQuery q;
        q.deviceId = QStringLiteral("stm32_001");
        q.sensorId = QStringLiteral("sensor_001");
        q.metricKey = QStringLiteral("temperature_c");
        q.fromUtcMs = base + 50 * 1000; // 仅中间 100 秒窗口
        q.toUtcMs = base + 150 * 1000;

        QSignalSpy seriesSpy(&service, &HistoryService::seriesReady);
        service.requestSeries(q);
        QVERIFY(seriesSpy.wait(10000));
        const auto result = seriesSpy.at(0).at(1).value<SeriesResult>();
        QVERIFY(result.ok);
        QCOMPARE(result.page.items.size(), 101); // 含端点（每消息 1 点）
        // Page 语义：DESC（新→旧）——首 = 窗口上界，尾 = 下界
        QCOMPARE(result.page.items.first().receivedAtUtcMs, base + 150 * 1000);
        QCOMPARE(result.page.items.last().receivedAtUtcMs, base + 50 * 1000);
        QVERIFY(!result.page.items.first().messageId.isEmpty());
    }

    // ---- 设备/传感器目录查询 ----
    void devicesAndSensors()
    {
        const qint64 base = 1795000000000LL;
        TelemetryRepository repo(m_db->db, QStringLiteral("test"));
        auto r = repo.insertTelemetry(makeTelemetry(QStringLiteral("stm32_001"), 0, base),
                                      QStringLiteral("{}"), {});
        QVERIFY(r.isOk());

        HistoryService service(m_db->db);
        QSignalSpy devicesSpy(&service, &HistoryService::devicesReady);
        service.requestDevices();
        QVERIFY(devicesSpy.wait(10000));
        {
            const auto result = devicesSpy.at(0).at(1).value<DeviceListResult>();
            QVERIFY(result.ok);
            QCOMPARE(result.rows.size(), 1);
            QCOMPARE(result.rows[0].deviceId, QStringLiteral("stm32_001"));
            QCOMPARE(result.rows[0].status, QStringLiteral("unknown")); // 无 status 消息
        }

        QSignalSpy sensorsSpy(&service, &HistoryService::sensorsReady);
        service.requestSensors(QStringLiteral("stm32_001"));
        QVERIFY(sensorsSpy.wait(10000));
        {
            const auto result = sensorsSpy.at(0).at(1).value<SensorListResult>();
            QVERIFY(result.ok);
            QCOMPARE(result.rows.size(), 1);
            QCOMPARE(result.rows[0].sensorType, QStringLiteral("DHT22"));
        }
    }

    // ---- 事件查询 + 类型过滤 ----
    void eventsQueryFilter()
    {
        const qint64 base = 1795000000000LL;
        DeviceRepository devices(m_db->db, QStringLiteral("test"));
        auto reg = devices.registerIfMissing(QStringLiteral("stm32_001"));
        QVERIFY(reg.isOk());

        EventRepository repo(m_db->db, QStringLiteral("test"));
        QVERIFY(repo.insertMqttEvent(QStringLiteral("stm32_001"),
                                     QStringLiteral("mqtt_disconnected"),
                                     QStringLiteral("error"),
                                     QStringLiteral("broker connection lost"), base + 1000,
                                     QStringLiteral("{}"))
                    .isOk());
        QVERIFY(repo.insertMqttEvent(QStringLiteral("stm32_001"),
                                     QStringLiteral("wifi_connected"),
                                     QStringLiteral("info"), QStringLiteral("wifi up"),
                                     base + 2000, QStringLiteral("{}"))
                    .isOk());

        HistoryService service(m_db->db);
        EventQuery q;
        q.deviceId = QStringLiteral("stm32_001");
        q.fromUtcMs = base;
        q.toUtcMs = base + 10000;
        QSignalSpy spy(&service, &HistoryService::eventsReady);
        service.requestEvents(q);
        QVERIFY(spy.wait(10000));
        {
            const auto result = spy.at(0).at(1).value<EventsResult>();
            QVERIFY(result.ok);
            QCOMPARE(result.page.items.size(), 2);
            // DESC：新在前
            QCOMPARE(result.page.items[0].eventType, QStringLiteral("wifi_connected"));
        }

        q.typeFilter = { QStringLiteral("mqtt_disconnected") };
        spy.clear();
        service.requestEvents(q);
        QVERIFY(spy.wait(10000));
        {
            const auto result = spy.at(0).at(1).value<EventsResult>();
            QVERIFY(result.ok);
            QCOMPARE(result.page.items.size(), 1);
            QCOMPARE(result.page.items[0].severity, QStringLiteral("error"));
        }
    }

    // ---- 命令查询 + 状态过滤 ----
    void commandsQueryFilter()
    {
        const qint64 base = 1795000000000LL;
        DeviceRepository devices(m_db->db, QStringLiteral("test"));
        QVERIFY(devices.registerIfMissing(QStringLiteral("stm32_001")).isOk());

        CommandRepository repo(m_db->db, QStringLiteral("test"));
        CommandRequest req;
        req.deviceId = QStringLiteral("stm32_001");
        req.commandId = QStringLiteral("cmd0001a");
        req.command = QStringLiteral("set_sampling_interval");
        req.parameters = { { QStringLiteral("interval_ms"), 5000 } };
        QVERIFY(repo.insertPending(req, QStringLiteral("{}"), base).isOk());
        QVERIFY(repo
                    .completePending(QStringLiteral("cmd0001a"),
                                     QStringLiteral("success"),
                                     QStringLiteral("{\"result\":\"success\","
                                                    "\"error_code\":0}"),
                                     base + 900)
                    .isOk());

        HistoryService service(m_db->db);
        CommandQuery q;
        q.deviceId = QStringLiteral("stm32_001");
        q.fromUtcMs = base - 1000;
        q.toUtcMs = base + 10000;
        QSignalSpy spy(&service, &HistoryService::commandsReady);
        service.requestCommands(q);
        QVERIFY(spy.wait(10000));
        {
            const auto result = spy.at(0).at(1).value<CommandsResult>();
            QVERIFY(result.ok);
            QCOMPARE(result.page.items.size(), 1);
            QCOMPARE(result.page.items[0].status, QStringLiteral("success"));
        }

        q.statusFilter = QStringLiteral("pending"); // 无 pending
        spy.clear();
        service.requestCommands(q);
        QVERIFY(spy.wait(10000));
        {
            const auto result = spy.at(0).at(1).value<CommandsResult>();
            QVERIFY(result.ok);
            QCOMPARE(result.page.items.size(), 0);
        }
    }

    // ---- CSV 导出：分批 + 进度 + 内容（UTF-8 BOM/表头/列序/null 设备时间） ----
    void csvExportContent()
    {
        constexpr int kTotal = 1234;
        constexpr int kBatch = 500;
        const qint64 base = 1795000000000LL;
        for (int i = 0; i < kTotal; ++i) {
            TelemetryRepository repo(m_db->db, QStringLiteral("test"));
            TelemetryData t =
                makeTelemetry(QStringLiteral("stm32_001"), i, base + qint64(i) * 1000);
            t.deviceTimestampUtc = QDateTime(); // 全部未同步（null → 空字段断言确定性）
            auto r = repo.insertTelemetry(t, QStringLiteral("{}"), {});
            QVERIFY(r.isOk());
        }

        HistoryService service(m_db->db);
        CsvExportSpec spec;
        spec.deviceId = QStringLiteral("stm32_001");
        spec.fromUtcMs = base;
        spec.toUtcMs = base + qint64(kTotal) * 1000;
        spec.filePath = m_db->path(QStringLiteral("export.csv"));
        spec.batchLimit = kBatch;

        QSignalSpy progressSpy(&service, &HistoryService::csvProgress);
        QSignalSpy finishedSpy(&service, &HistoryService::csvFinished);
        QVERIFY(service.startCsvExport(spec));
        constexpr qint64 kExpectedRows =
            qint64(kTotal) * 2; // 每消息 2 个指标 → 2 个 value 行
        QTRY_VERIFY(finishedSpy.size() == 1); // 事件循环等待（不冻结）
        QCOMPARE(progressSpy.size(), 5);      // 5 批（500×4 + 468）

        const auto result = finishedSpy.at(0).at(1).value<CsvExportResult>();
        QVERIFY(result.ok);
        QVERIFY(!result.cancelled);
        QCOMPARE(result.rowsWritten, kExpectedRows);
        QCOMPARE(result.batches, 5);

        QFile file(spec.filePath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray all = file.readAll();
        // UTF-8 BOM
        QVERIFY(all.startsWith("\xEF\xBB\xBF"));
        const QString text = QString::fromUtf8(all.mid(3));
        // QFile::Text 在 Windows 写出 CRLF（RFC 4180 标准行尾）——归一化后断言
        QString normalized = text;
        normalized.remove(QLatin1Char('\r'));
        const QStringList lines = normalized.split(QLatin1Char('\n'),
                                                   Qt::SkipEmptyParts);
        QCOMPARE(lines.size(), int(kExpectedRows) + 1); // 表头 + 数据
        QCOMPARE(lines.first(),
                 QStringLiteral("device_id,sensor_id,metric_key,value,unit,"
                                "device_timestamp_utc,received_at_utc,message_id"));
        // 首条数据 = 最新消息（DESC；同消息两行次序不承诺 → 指标 ∈ 注册表）
        const QStringList cols = lines[1].split(QLatin1Char(','));
        QCOMPARE(cols.size(), 8);
        QCOMPARE(cols[0], QStringLiteral("stm32_001"));
        QCOMPARE(cols[1], QStringLiteral("sensor_001"));
        QVERIFY(cols[2] == QStringLiteral("temperature_c")
                || cols[2] == QStringLiteral("humidity_rh"));
        // 单位恒显示且与指标一致
        QVERIFY(cols[4] == QStringLiteral("°C") || cols[4] == QStringLiteral("%RH"));
        QVERIFY((cols[2] == QStringLiteral("temperature_c"))
                == (cols[4] == QStringLiteral("°C")));
        QVERIFY(!cols[3].isEmpty()); // 数值非空
        QVERIFY(cols[5].isEmpty());  // 设备时间 null → 空字段（非 0、非占位）
        QVERIFY(!cols[6].isEmpty()); // received_at 恒有值
        QVERIFY(!cols[7].isEmpty()); // message_id
    }

    // ---- 导出忙碌闸门 + 取消 ----
    void csvBusyAndCancel()
    {
        const qint64 base = 1795000000000LL;
        TelemetryRepository repo(m_db->db, QStringLiteral("test"));
        auto r = repo.insertTelemetry(makeTelemetry(QStringLiteral("stm32_001"), 0, base),
                                      QStringLiteral("{}"), {});
        QVERIFY(r.isOk());

        HistoryService service(m_db->db);
        CsvExportSpec spec;
        spec.deviceId = QStringLiteral("stm32_001");
        spec.fromUtcMs = base;
        spec.toUtcMs = base + 1000;
        spec.filePath = m_db->path(QStringLiteral("export2.csv"));

        QSignalSpy finishedSpy(&service, &HistoryService::csvFinished);
        QVERIFY(service.startCsvExport(spec));
        QVERIFY(!service.startCsvExport(spec)); // 忙碌拒绝
        service.cancelCsvExport();
        QTRY_VERIFY(finishedSpy.size() == 1);
        const auto result = finishedSpy.at(0).at(1).value<CsvExportResult>();
        // 小数据量可能在取消前完成：两种结果均合法
        QVERIFY(result.ok || result.cancelled);
        QVERIFY(service.startCsvExport(spec)); // 忙碌标志已释放
        QTRY_VERIFY(finishedSpy.size() == 2);
    }

private:
    std::unique_ptr<sio::test::TestDb> m_db;
};

} // namespace sio

QTEST_MAIN(sio::TstBusinessHistory)
#include "tst_business_history.moc"
