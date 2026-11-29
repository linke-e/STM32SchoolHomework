// HistoryService.h — 历史查询与 CSV 导出用例（DATABASE_SCHEMA §7 冻结约束）。
//
// 线程模型（AGENTS.md 强制：UI 线程不得执行网络等待或大批量数据库查询）：
//   - 两个**专职 QThread**：queryWorker（全部查询，串行）与 exportWorker（CSV
//     分批导出）。Repository 连接按 (线程, purpose) 由 DatabaseManager 管理，
//     不跨线程共享（XR-T04-T03-001 §3）。
//   - 提交 = UI 线程构造查询结构（纯值拷贝）→ 队列到工作线程执行 → 结果经
//     queued 信号回 UI。requestId 自增，页面丢弃过期响应。
//   - 分页游标（Page::nextCursorUtcMs/Id/Num）原样透传，语义由仓储层保证。
//
// CSV 导出（DB §7：异步分批读取，每批 ≤1000 行）：逐批 queryValueRows →
// 增量写文件（UTF-8 BOM）→ 进度/完成信号；同一时刻仅 1 个导出（忙则拒绝）。
#ifndef SIO_BUSINESS_HISTORYSERVICE_H
#define SIO_BUSINESS_HISTORYSERVICE_H

#include "common/Page.h"
#include "infrastructure/database/CommandRepository.h"
#include "infrastructure/database/DeviceRepository.h"
#include "infrastructure/database/EventRepository.h"
#include "infrastructure/database/TelemetryRepository.h"

#include <QList>
#include <QObject>
#include <QString>

#include <atomic>

namespace sio {

class DatabaseManager;

// ---- 跨线程结果包裹体（默认可构造；由 worker 从 Result 解包） ----
struct DeviceListResult {
    bool ok = false;
    int errorCode = 0;
    QString error;
    QList<DeviceRow> rows;
};
struct SensorListResult {
    bool ok = false;
    int errorCode = 0;
    QString error;
    QString deviceId;
    QList<SensorRow> rows;
};
struct SeriesResult {
    bool ok = false;
    int errorCode = 0;
    QString error;
    Page<SeriesPoint> page;
};
struct ValueRowsResult {
    bool ok = false;
    int errorCode = 0;
    QString error;
    Page<ValueRow> page;
};
struct EventsResult {
    bool ok = false;
    int errorCode = 0;
    QString error;
    Page<EventRow> page;
};
struct CommandsResult {
    bool ok = false;
    int errorCode = 0;
    QString error;
    Page<CommandHistoryRow> page;
};

// CSV 导出规格/结果（业务本地类型——文件 IO 失败不属于协议错误码域，
// 仅以 error 字符串呈现，不伪造注册码）。
struct CsvExportSpec {
    QString deviceId;
    qint64 fromUtcMs = 0;
    qint64 toUtcMs = 0;
    QString filePath;
    int batchLimit = 1000; // 每批行数（DB §7 ≤1000）
};
struct CsvExportResult {
    bool ok = false;
    bool cancelled = false;
    QString filePath;
    qint64 rowsWritten = 0;
    int batches = 0;
    QString error;
};

class HistoryService : public QObject {
    Q_OBJECT
public:
    explicit HistoryService(DatabaseManager& db, QObject* parent = nullptr);
    ~HistoryService() override;

    HistoryService(const HistoryService&) = delete;
    HistoryService& operator=(const HistoryService&) = delete;

    // ---- 异步查询（返回 requestId；结果经对应 *Ready 信号回 UI） ----
    int requestDevices();
    int requestSensors(const QString& deviceId);
    int requestSeries(const SeriesQuery& query);
    int requestValueRows(const ValueRowQuery& query);
    int requestEvents(const EventQuery& query);
    int requestCommands(const CommandQuery& query);

    // ---- CSV 导出 ----
    bool csvBusy() const { return m_csvBusy.load(); }
    // 忙碌时返回 false（UI 提示"导出进行中"）。
    bool startCsvExport(const CsvExportSpec& spec);
    void cancelCsvExport();

signals:
    void devicesReady(int requestId, const sio::DeviceListResult& result);
    void sensorsReady(int requestId, const sio::SensorListResult& result);
    void seriesReady(int requestId, const sio::SeriesResult& result);
    void valueRowsReady(int requestId, const sio::ValueRowsResult& result);
    void eventsReady(int requestId, const sio::EventsResult& result);
    void commandsReady(int requestId, const sio::CommandsResult& result);
    void csvProgress(int exportId, qint64 rowsWritten, int batchesDone);
    void csvFinished(int exportId, const sio::CsvExportResult& result);

private:
    class Worker; // 工作线程宿主（submit(std::function)）

    void shutdownThread(QThread* thread, Worker* worker);

    DatabaseManager& m_db;
    int m_seq = 0;

    QThread* m_queryThread = nullptr;
    Worker* m_queryWorker = nullptr;
    QThread* m_exportThread = nullptr;
    Worker* m_exportWorker = nullptr;

    std::atomic<bool> m_csvBusy{ false };
    std::atomic<bool> m_csvCancel{ false };
    std::atomic<int> m_csvExportId{ 0 };
};

} // namespace sio

Q_DECLARE_METATYPE(sio::DeviceListResult)
Q_DECLARE_METATYPE(sio::SensorListResult)
Q_DECLARE_METATYPE(sio::SeriesResult)
Q_DECLARE_METATYPE(sio::ValueRowsResult)
Q_DECLARE_METATYPE(sio::EventsResult)
Q_DECLARE_METATYPE(sio::CommandsResult)
Q_DECLARE_METATYPE(sio::CsvExportResult)

#endif // SIO_BUSINESS_HISTORYSERVICE_H
