// HistoryService.cpp — 见头文件。
#include "business/HistoryService.h"

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/logging/Logger.h"

#include <QFile>
#include <QMetaObject>
#include <QTextStream>
#include <QThread>
#include <QTimeZone>

#include <functional>
#include <utility>

namespace sio {

// ---------------------------------------------------------------- Worker

class HistoryService::Worker : public QObject {
public:
    explicit Worker(DatabaseManager& db, QString purpose)
        : QObject(nullptr)
        , m_db(db)
        , m_purpose(std::move(purpose))
    {
    }

    // 跨线程提交：functor 在本对象所属线程排队执行（无参数 functor，
    // 不需要注册参数元类型）。
    void submit(std::function<void()> job)
    {
        QMetaObject::invokeMethod(this,
                                  [job = std::move(job)]() { job(); },
                                  Qt::QueuedConnection);
    }

    const QString& purpose() const { return m_purpose; }

private:
    DatabaseManager& m_db;
    QString m_purpose;
};

// ---------------------------------------------------------------- 生命周期

HistoryService::HistoryService(DatabaseManager& db, QObject* parent)
    : QObject(parent)
    , m_db(db)
{
    // queued 信号回投所需元类型（幂等）
    qRegisterMetaType<DeviceListResult>("sio::DeviceListResult");
    qRegisterMetaType<SensorListResult>("sio::SensorListResult");
    qRegisterMetaType<SeriesResult>("sio::SeriesResult");
    qRegisterMetaType<ValueRowsResult>("sio::ValueRowsResult");
    qRegisterMetaType<EventsResult>("sio::EventsResult");
    qRegisterMetaType<CommandsResult>("sio::CommandsResult");
    qRegisterMetaType<CsvExportResult>("sio::CsvExportResult");

    m_queryWorker = new Worker(m_db, QStringLiteral("ui-query"));
    m_queryThread = new QThread(this);
    m_queryThread->setObjectName(QStringLiteral("ui-query"));
    m_queryWorker->moveToThread(m_queryThread);
    m_queryThread->start();

    m_exportWorker = new Worker(m_db, QStringLiteral("ui-export"));
    m_exportThread = new QThread(this);
    m_exportThread->setObjectName(QStringLiteral("ui-export"));
    m_exportWorker->moveToThread(m_exportThread);
    m_exportThread->start();
}

HistoryService::~HistoryService()
{
    shutdownThread(m_queryThread, m_queryWorker);
    shutdownThread(m_exportThread, m_exportWorker);
}

void HistoryService::shutdownThread(QThread* thread, Worker* worker)
{
    if (!thread || !worker)
        return;
    thread->quit();
    if (!thread->wait(5000))
        Logger::instance().log(LogLevel::Warning, QStringLiteral("biz.history"),
                               QStringLiteral("工作线程 %1 退出超时（强制继续）")
                                   .arg(thread->objectName()));
}

// ---------------------------------------------------------------- 查询提交

int HistoryService::requestDevices()
{
    const int id = ++m_seq;
    Worker* worker = m_queryWorker;
    worker->submit([this, id]() {
        DeviceRepository repo(m_db, QStringLiteral("ui-query"));
        auto res = repo.listDevices();
        DeviceListResult out;
        if (res.isOk()) {
            out.ok = true;
            out.rows = res.value();
        } else {
            out.errorCode = res.error().code();
            out.error = res.error().toString();
        }
        emit devicesReady(id, out);
    });
    return id;
}

int HistoryService::requestSensors(const QString& deviceId)
{
    const int id = ++m_seq;
    Worker* worker = m_queryWorker;
    worker->submit([this, id, deviceId]() {
        DeviceRepository repo(m_db, QStringLiteral("ui-query"));
        auto res = repo.sensorsOf(deviceId);
        SensorListResult out;
        out.deviceId = deviceId;
        if (res.isOk()) {
            out.ok = true;
            out.rows = res.value();
        } else {
            out.errorCode = res.error().code();
            out.error = res.error().toString();
        }
        emit sensorsReady(id, out);
    });
    return id;
}

int HistoryService::requestSeries(const SeriesQuery& query)
{
    const int id = ++m_seq;
    Worker* worker = m_queryWorker;
    worker->submit([this, id, query]() {
        TelemetryRepository repo(m_db, QStringLiteral("ui-query"));
        auto res = repo.querySeries(query);
        SeriesResult out;
        if (res.isOk()) {
            out.ok = true;
            out.page = res.value();
        } else {
            out.errorCode = res.error().code();
            out.error = res.error().toString();
        }
        emit seriesReady(id, out);
    });
    return id;
}

int HistoryService::requestValueRows(const ValueRowQuery& query)
{
    const int id = ++m_seq;
    Worker* worker = m_queryWorker;
    worker->submit([this, id, query]() {
        TelemetryRepository repo(m_db, QStringLiteral("ui-query"));
        auto res = repo.queryValueRows(query);
        ValueRowsResult out;
        if (res.isOk()) {
            out.ok = true;
            out.page = res.value();
        } else {
            out.errorCode = res.error().code();
            out.error = res.error().toString();
        }
        emit valueRowsReady(id, out);
    });
    return id;
}

int HistoryService::requestEvents(const EventQuery& query)
{
    const int id = ++m_seq;
    Worker* worker = m_queryWorker;
    worker->submit([this, id, query]() {
        EventRepository repo(m_db, QStringLiteral("ui-query"));
        auto res = repo.query(query);
        EventsResult out;
        if (res.isOk()) {
            out.ok = true;
            out.page = res.value();
        } else {
            out.errorCode = res.error().code();
            out.error = res.error().toString();
        }
        emit eventsReady(id, out);
    });
    return id;
}

int HistoryService::requestCommands(const CommandQuery& query)
{
    const int id = ++m_seq;
    Worker* worker = m_queryWorker;
    worker->submit([this, id, query]() {
        CommandRepository repo(m_db, QStringLiteral("ui-query"));
        auto res = repo.query(query);
        CommandsResult out;
        if (res.isOk()) {
            out.ok = true;
            out.page = res.value();
        } else {
            out.errorCode = res.error().code();
            out.error = res.error().toString();
        }
        emit commandsReady(id, out);
    });
    return id;
}

// ---------------------------------------------------------------- CSV 导出

namespace {

QString csvEscape(const QString& field)
{
    // RFC 4180：含逗号/引号/换行 → 引号包裹 + 内部引号翻倍。
    if (field.contains(QLatin1Char(',')) || field.contains(QLatin1Char('"'))
        || field.contains(QLatin1Char('\n')) || field.contains(QLatin1Char('\r'))) {
        QString escaped = field;
        escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + escaped + QLatin1Char('"');
    }
    return field;
}

QString isoUtc(qint64 utcMs)
{
    return QDateTime::fromMSecsSinceEpoch(utcMs, QTimeZone::utc())
        .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzzZ"));
}

QString csvNumber(double v)
{
    // 短且无损（'g' 12 位有效数字覆盖 REAL 双精度常见尾差）。
    return QString::number(v, 'g', 12);
}

} // namespace

bool HistoryService::startCsvExport(const CsvExportSpec& spec)
{
    bool expected = false;
    if (!m_csvBusy.compare_exchange_strong(expected, true))
        return false; // 已有导出进行中
    m_csvCancel.store(false);
    const int exportId = ++m_csvExportId;
    const int id = exportId;
    Worker* worker = m_exportWorker;

    worker->submit([this, id, spec]() {
        CsvExportResult result;
        result.filePath = spec.filePath;

        QFile file(spec.filePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate
                       | QIODevice::Text)) {
            result.error = QStringLiteral("导出文件打开失败：%1（%2）")
                               .arg(spec.filePath, file.errorString());
            m_csvBusy.store(false);
            emit csvFinished(id, result);
            return;
        }

        // UTF-8 BOM（Excel 识别 UTF-8 用）+ 表头
        file.write("\xEF\xBB\xBF");
        const QString header =
            QStringLiteral("device_id,sensor_id,metric_key,value,unit,"
                           "device_timestamp_utc,received_at_utc,message_id\n");
        file.write(header.toUtf8());

        TelemetryRepository repo(m_db, QStringLiteral("ui-export"));
        ValueRowQuery query;
        query.deviceId = spec.deviceId;
        query.fromUtcMs = spec.fromUtcMs;
        query.toUtcMs = spec.toUtcMs;
        query.limit = qBound(1, spec.batchLimit, kMaxPageLimit);

        qint64 rows = 0;
        int batches = 0;
        bool ok = true;
        QString failure;
        bool cancelled = false;

        while (true) {
            if (m_csvCancel.load()) {
                cancelled = true;
                break;
            }
            auto pageRes = repo.queryValueRows(query);
            if (!pageRes.isOk()) {
                ok = false;
                failure = pageRes.error().toString();
                break;
            }
            const Page<ValueRow>& page = pageRes.value();
            QByteArray chunk;
            for (const ValueRow& r : page.items) {
                // 列序与表头一致；时间恒 received_at（设备时间可能未同步）。
                const QStringList cols = {
                    csvEscape(r.deviceId), csvEscape(r.sensorId),
                    csvEscape(r.metricKey), csvNumber(r.value),
                    csvEscape(r.unit),
                    r.deviceTimestampUtcMs.has_value()
                        ? isoUtc(*r.deviceTimestampUtcMs)
                        : QString(),
                    isoUtc(r.receivedAtUtcMs), csvEscape(r.messageId)
                };
                chunk += cols.join(QLatin1Char(',')).toUtf8();
                chunk += '\n';
                ++rows;
            }
            if (!chunk.isEmpty() && file.write(chunk) != chunk.size()) {
                ok = false;
                failure = QStringLiteral("写入导出文件失败：%1")
                              .arg(file.errorString());
                break;
            }
            ++batches;
            emit csvProgress(id, rows, batches);

            // 游标推进：hasMore = 取满 limit（Page 语义）；防呆：空页即止。
            if (!page.hasMore || page.items.isEmpty())
                break;
            if (!page.nextCursorUtcMs.has_value())
                break;
            query.cursorUtcMs = page.nextCursorUtcMs;
            query.cursorMessageId = page.nextCursorId;
        }

        file.close();

        result.ok = ok && !cancelled;
        result.cancelled = cancelled;
        result.rowsWritten = rows;
        result.batches = batches;
        result.error = failure;
        m_csvBusy.store(false);
        emit csvFinished(id, result);
    });
    return true;
}

void HistoryService::cancelCsvExport()
{
    m_csvCancel.store(true);
}

} // namespace sio
