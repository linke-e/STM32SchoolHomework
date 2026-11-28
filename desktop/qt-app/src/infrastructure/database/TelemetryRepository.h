// TelemetryRepository.h — 遥测写入与查询（DATABASE_SCHEMA §4.2/§3/§7，冻结语义）。
//
// 写入规则（§4.2）：
//   - 一条 telemetry 及其所有 values、必要的自动注册在**同一事务**写入；
//   - message_id 主键冲突视为 QoS 1 重复：整条跳过（不更新任何行），幂等统计 +1；
//   - 仅有效样本入库（status 恒 'ok'）——领域模型已归一化，本层只写 data.metrics；
//   - 每行 values 冗余 device_id（复合外键完整性 + 按设备直查）；
//   - sensor_error 等已限频事件在同一事务写入。
//
// 查询规则（§3/§7）：
//   - 必须含 device_id 与时间范围；强制 LIMIT（默认 1000，钳制到 kMaxPageLimit）；
//   - 曲线查询以 telemetry_messages 时间范围驱动、按 message_id 连接
//     （v1.2 索引集：idx_telemetry_messages_dev_recv + idx_telemetry_values_message，
//     EXPLAIN QUERY PLAN 不得出现 SCAN —— 由 tests/tst_queryplans 断言）。
#ifndef SIO_INFRA_DATABASE_TELEMETRYREPOSITORY_H
#define SIO_INFRA_DATABASE_TELEMETRYREPOSITORY_H

#include "common/Page.h"
#include "common/Result.h"
#include "domain/DomainModels.h"
#include "infrastructure/protocol/Mappers.h"

#include <QList>
#include <QString>
#include <QtGlobal>

namespace sio {

class DatabaseManager;

struct TelemetryInsertOutcome {
    bool inserted = false;
    bool duplicate = false; // message_id 主键冲突（QoS 1 重投），整条跳过
};

struct TelemetryQuery {
    QString deviceId;       // 必填
    qint64 fromUtcMs = 0;   // 必填（含）
    qint64 toUtcMs = 0;     // 必填（含）
    // 游标分页（DESC：新→旧）；首页缺省。
    std::optional<qint64> cursorUtcMs;
    std::optional<QString> cursorMessageId; // 同毫秒次键（message_id DESC）
    int limit = kDefaultPageLimit;
};

struct SeriesPoint {
    qint64 receivedAtUtcMs = 0;
    double value = 0.0;
    QString messageId; // 关联来源（诊断用）
};

struct SeriesQuery {
    QString deviceId;   // 必填
    QString sensorId;   // 必填
    QString metricKey;  // 必填
    qint64 fromUtcMs = 0;
    qint64 toUtcMs = 0;
    std::optional<qint64> cursorUtcMs;
    std::optional<QString> cursorMessageId;
    int limit = kDefaultPageLimit;
};

struct ValueRow { // CSV 导出/表格用平面行
    QString deviceId;
    QString messageId;
    QString sensorId;
    QString metricKey;
    double value = 0.0;
    QString unit;
    qint64 receivedAtUtcMs = 0;
    std::optional<qint64> deviceTimestampUtcMs;
};

struct ValueRowQuery {
    QString deviceId;
    qint64 fromUtcMs = 0;
    qint64 toUtcMs = 0;
    std::optional<qint64> cursorUtcMs;
    std::optional<QString> cursorMessageId;
    int limit = kDefaultPageLimit;
};

class TelemetryRepository {
public:
    TelemetryRepository(DatabaseManager& db, QString purpose);

    // 原子写入：设备/传感器自动注册 + messages + values + 事件（同一事务）。
    // events 由调用方完成 60 s 限频（sensor_error）。
    Result<TelemetryInsertOutcome> insertTelemetry(const TelemetryData& data,
                                                   const QString& rawJson,
                                                   const QList<PlannedEvent>& events);

    Result<Page<TelemetryData>> queryTelemetry(const TelemetryQuery& query);
    Result<Page<SeriesPoint>> querySeries(const SeriesQuery& query);
    Result<Page<ValueRow>> queryValueRows(const ValueRowQuery& query);

    // 测试注入（TV-DB-010）：第 n 个 values 行写入时执行必失败的 INSERT
    // （status='error' 违反 CHECK），以验证整条遥测的事务回滚。0 = 不注入。
    // 仅模块测试使用；生产路径恒为 0。
    void setValuesFailureAtForTest(int n) { m_testValuesFailureAt = n; }

    // 只读查询计划（供 EXPLAIN QUERY PLAN 门禁与诊断）。
    static QString telemetryPageSql();
    static QString telemetrySeriesSql();
    static QString telemetryValueRowsSql();

private:
    DatabaseManager& m_db;
    QString m_purpose;
    int m_testValuesFailureAt = 0;
};

} // namespace sio

#endif // SIO_INFRA_DATABASE_TELEMETRYREPOSITORY_H
