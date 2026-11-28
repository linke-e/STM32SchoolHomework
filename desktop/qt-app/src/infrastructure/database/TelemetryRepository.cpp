// TelemetryRepository.cpp — 实现见头文件。
#include "infrastructure/database/TelemetryRepository.h"

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/DeviceRepository.h"
#include "infrastructure/database/SqlUtil.h"
#include "infrastructure/logging/Logger.h"
#include "infrastructure/protocol/MessageValidator.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace sio {

namespace {
// 统一 LIMIT 钳制（DATABASE_SCHEMA §7：禁止无界查询）
int clampLimit(int requested)
{
    if (requested <= 0)
        return kDefaultPageLimit;
    return qMin(requested, kMaxPageLimit);
}
} // namespace

TelemetryRepository::TelemetryRepository(DatabaseManager& db, QString purpose)
    : m_db(db), m_purpose(std::move(purpose))
{}

QString TelemetryRepository::telemetryPageSql()
{
    // 分页/曲线都以 messages 侧时间范围驱动、按 message_id 连接（DATABASE_SCHEMA §3）
    return QStringLiteral(
        "SELECT m.message_id, m.received_at_utc_ms, m.raw_json"
        " FROM telemetry_messages m"
        " WHERE m.device_id = :dev"
        "   AND m.received_at_utc_ms >= :from"
        "   AND m.received_at_utc_ms <= :to"
        "   AND (:cTs IS NULL OR m.received_at_utc_ms < :cTs"
        "        OR (m.received_at_utc_ms = :cTs AND m.message_id < :cId))"
        " ORDER BY m.received_at_utc_ms DESC, m.message_id DESC"
        " LIMIT :lim");
}

QString TelemetryRepository::telemetrySeriesSql()
{
    return QStringLiteral(
        "SELECT m.received_at_utc_ms, v.value, m.message_id"
        " FROM telemetry_messages m"
        " JOIN telemetry_values v ON v.message_id = m.message_id"
        " WHERE m.device_id = :dev"
        "   AND m.received_at_utc_ms >= :from"
        "   AND m.received_at_utc_ms <= :to"
        "   AND v.sensor_id = :sensor"
        "   AND v.metric_key = :metric"
        "   AND (:cTs IS NULL OR m.received_at_utc_ms < :cTs"
        "        OR (m.received_at_utc_ms = :cTs AND m.message_id < :cId))"
        " ORDER BY m.received_at_utc_ms DESC, m.message_id DESC"
        " LIMIT :lim");
}

QString TelemetryRepository::telemetryValueRowsSql()
{
    return QStringLiteral(
        "SELECT m.device_id, m.message_id, v.sensor_id, v.metric_key, v.value,"
        " v.unit, m.received_at_utc_ms, m.device_timestamp_utc_ms"
        " FROM telemetry_messages m"
        " JOIN telemetry_values v ON v.message_id = m.message_id"
        " WHERE m.device_id = :dev"
        "   AND m.received_at_utc_ms >= :from"
        "   AND m.received_at_utc_ms <= :to"
        "   AND (:cTs IS NULL OR m.received_at_utc_ms < :cTs"
        "        OR (m.received_at_utc_ms = :cTs AND m.message_id < :cId))"
        " ORDER BY m.received_at_utc_ms DESC, m.message_id DESC,"
        "          v.sensor_id ASC, v.metric_key ASC"
        " LIMIT :lim");
}

Result<TelemetryInsertOutcome> TelemetryRepository::insertTelemetry(
    const TelemetryData& data, const QString& rawJson,
    const QList<PlannedEvent>& events)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<TelemetryInsertOutcome>::fail(conn.error());
    QSqlDatabase db = conn.value();

    TelemetryInsertOutcome out;
    DbTxn txn(db);
    if (!txn.begin())
        return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
            QStringLiteral("insertTelemetry:BEGIN"), db.lastError()));

    // ---- 幂等：message_id 主键预检（§4.2：整条跳过，不更新任何行） ----
    QSqlQuery dup(db);
    const QString dupSql =
        QStringLiteral("SELECT 1 FROM telemetry_messages WHERE message_id = ?");
    if (!sqlutil::prepareExec(dup, dupSql, { data.messageId }))
        return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
            QStringLiteral("insertTelemetry:dupCheck"), dup.lastError(), dupSql));
    if (dup.next()) {
        out.duplicate = true;
        if (!txn.commit())
            return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
                QStringLiteral("insertTelemetry:COMMIT(dup)"), db.lastError()));
        return Result<TelemetryInsertOutcome>::ok(out);
    }

    // ---- 设备自动注册（§4.1：与首条遥测同一事务） ----
    QSqlQuery dev(db);
    const QString devSql = QStringLiteral(
        "INSERT INTO devices (device_id, display_name, status, last_seen_utc_ms,"
        " created_at_utc_ms, updated_at_utc_ms) VALUES (?, ?, 'unknown', ?, ?, ?)"
        " ON CONFLICT(device_id) DO UPDATE SET"
        " last_seen_utc_ms=excluded.last_seen_utc_ms,"
        " updated_at_utc_ms=excluded.updated_at_utc_ms");
    const qint64 nowMs = data.receivedAtUtc.isValid()
                             ? data.receivedAtUtc.toMSecsSinceEpoch()
                             : QDateTime::currentMSecsSinceEpoch();
    if (!sqlutil::prepareExec(dev, devSql, { data.deviceId, data.deviceId, nowMs,
                                             nowMs, nowMs }))
        return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
            QStringLiteral("insertTelemetry:deviceUpsert"), dev.lastError(), devSql));

    // ---- 传感器自动注册（(device_id, sensor_id) 复合键，v1.2 J15） ----
    QSqlQuery sen(db);
    const QString senSql = QStringLiteral(
        "INSERT INTO sensors (device_id, sensor_id, sensor_type, display_name)"
        " VALUES (?, ?, ?, ?)"
        " ON CONFLICT(device_id, sensor_id) DO UPDATE SET"
        " sensor_type=excluded.sensor_type");
    for (const SensorData& s : data.sensors) {
        if (!sqlutil::prepareExec(sen, senSql,
                                  { data.deviceId, s.sensorId, s.sensorType,
                                    s.sensorId }))
            return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
                QStringLiteral("insertTelemetry:sensorUpsert"), sen.lastError(),
                senSql));
    }

    // ---- 消息主行 ----
    QSqlQuery msg(db);
    const QString msgSql = QStringLiteral(
        "INSERT INTO telemetry_messages (message_id, device_id, sequence,"
        " device_timestamp_utc_ms, received_at_utc_ms, raw_json)"
        " VALUES (?, ?, ?, ?, ?, ?)");
    const QVariant ts = data.deviceTimestampUtc.isValid()
                            ? QVariant(data.deviceTimestampUtc.toMSecsSinceEpoch())
                            : QVariant(); // null 时刻存 NULL（TV-DB-009：非 epoch 0）
    if (!sqlutil::prepareExec(msg, msgSql,
                              { data.messageId, data.deviceId,
                                QVariant::fromValue<qlonglong>(data.sequence), ts,
                                nowMs, rawJson }))
        return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
            QStringLiteral("insertTelemetry:insertMessage"), msg.lastError(), msgSql));

    // ---- 有效样本值（status 恒 'ok'；仅归一化后的 metrics） ----
    QSqlQuery val(db);
    const QString valSql = QStringLiteral(
        "INSERT INTO telemetry_values (message_id, device_id, sensor_id,"
        " metric_key, value, unit, status) VALUES (?, ?, ?, ?, ?, ?, 'ok')");
    int valueIdx = 0;
    for (const SensorData& s : data.sensors) {
        for (const MetricValue& mv : s.metrics) {
            ++valueIdx;
            if (m_testValuesFailureAt == valueIdx) {
                // 受控注入：status 列 CHECK(status='ok') 必然违反（同 fixture）
                QSqlQuery bad(db);
                const QString badSql = QStringLiteral(
                    "INSERT INTO telemetry_values (message_id, device_id,"
                    " sensor_id, metric_key, value, unit, status)"
                    " VALUES (?, ?, ?, ?, ?, ?, 'error')");
                sqlutil::prepareExec(bad, badSql,
                                     { data.messageId, data.deviceId, s.sensorId,
                                       mv.key, mv.value, mv.unit });
                return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
                    QStringLiteral("insertTelemetry:injectedFailure"), bad.lastError(),
                    badSql));
            }
            if (!sqlutil::prepareExec(val, valSql,
                                      { data.messageId, data.deviceId, s.sensorId,
                                        mv.key, mv.value, mv.unit }))
                return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
                    QStringLiteral("insertTelemetry:insertValue"), val.lastError(),
                    valSql));
        }
    }

    // ---- 已限频事件（同事务，保证 FK 一致性） ----
    QSqlQuery ev(db);
    const QString evSql = QStringLiteral(
        "INSERT INTO device_events (device_id, event_type, severity, message,"
        " occurred_at_utc_ms, raw_json) VALUES (?, ?, ?, ?, ?, ?)");
    for (const PlannedEvent& e : events) {
        const QVariant raw = e.rawJson.isEmpty() ? QVariant() : QVariant(e.rawJson);
        if (!sqlutil::prepareExec(ev, evSql,
                                  { e.deviceId, e.eventType, e.severity, e.message,
                                    e.occurredAtUtcMs, raw }))
            return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
                QStringLiteral("insertTelemetry:insertEvent"), ev.lastError(),
                evSql));
    }

    if (!txn.commit())
        return Result<TelemetryInsertOutcome>::fail(sqlutil::execError(
            QStringLiteral("insertTelemetry:COMMIT"), db.lastError()));
    out.inserted = true;
    return Result<TelemetryInsertOutcome>::ok(out);
}

Result<Page<TelemetryData>> TelemetryRepository::queryTelemetry(const TelemetryQuery& query)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<Page<TelemetryData>>::fail(conn.error());
    QSqlDatabase db = conn.value();

    const int lim = clampLimit(query.limit);
    QSqlQuery q(db);
    if (!q.prepare(telemetryPageSql()))
        return Result<Page<TelemetryData>>::fail(sqlutil::execError(
            QStringLiteral("queryTelemetry:prepare"), q.lastError(),
            telemetryPageSql()));
    q.bindValue(QStringLiteral(":dev"), query.deviceId);
    q.bindValue(QStringLiteral(":from"), query.fromUtcMs);
    q.bindValue(QStringLiteral(":to"), query.toUtcMs);
    if (query.cursorUtcMs.has_value()) {
        q.bindValue(QStringLiteral(":cTs"), *query.cursorUtcMs);
        q.bindValue(QStringLiteral(":cId"),
                    query.cursorMessageId.has_value() ? *query.cursorMessageId
                                                      : QString());
    } else {
        q.bindValue(QStringLiteral(":cTs"), QVariant()); // NULL → 游标条件全放行
        q.bindValue(QStringLiteral(":cId"), QVariant());
    }
    q.bindValue(QStringLiteral(":lim"), lim + 1); // 取满即 hasMore
    if (!q.exec())
        return Result<Page<TelemetryData>>::fail(sqlutil::execError(
            QStringLiteral("queryTelemetry:exec"), q.lastError(),
            telemetryPageSql()));

    Page<TelemetryData> page;
    page.limit = lim;
    struct Row {
        QString messageId;
        qint64 receivedAtUtcMs;
        QString rawJson;
    };
    QList<Row> rows;
    while (q.next()) {
        rows.append({ q.value(0).toString(), q.value(1).toLongLong(),
                      q.value(2).toString() });
    }
    if (rows.size() > lim) {
        page.hasMore = true;
        rows.removeLast();
    }
    if (!rows.isEmpty()) {
        page.nextCursorUtcMs = rows.last().receivedAtUtcMs;
        page.nextCursorId = rows.last().messageId;
    }

    MessageValidator validator;
    for (const Row& r : rows) {
        // 从 raw_json 重建领域模型（一致性由写入侧保证：raw_json 即校验通过的
        // 原始 envelope；重放归一化得到的 metrics 与入库 values 一致）。
        ValidateResult v = validator.validate(
            QStringLiteral("iot/v1/devices/%1/telemetry").arg(query.deviceId),
            r.rawJson.toUtf8());
        if (!v.ok) {
            // 不应发生；损坏行跳过并告警（不得让单行损坏拖垮整页）
            INFRA_LOG.warn(QStringLiteral("queryTelemetry: raw_json 重放校验失败 "
                                          "(message_id=%1): %2")
                               .arg(r.messageId, v.failure.detail));
            continue;
        }
        TelemetryMapping m = mapTelemetry(v.message, r.receivedAtUtcMs);
        page.items.append(std::move(m.data));
    }
    return Result<Page<TelemetryData>>::ok(std::move(page));
}

Result<Page<SeriesPoint>> TelemetryRepository::querySeries(const SeriesQuery& query)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<Page<SeriesPoint>>::fail(conn.error());
    QSqlQuery q(conn.value());
    if (!q.prepare(telemetrySeriesSql()))
        return Result<Page<SeriesPoint>>::fail(sqlutil::execError(
            QStringLiteral("querySeries:prepare"), q.lastError(),
            telemetrySeriesSql()));
    q.bindValue(QStringLiteral(":dev"), query.deviceId);
    q.bindValue(QStringLiteral(":from"), query.fromUtcMs);
    q.bindValue(QStringLiteral(":to"), query.toUtcMs);
    q.bindValue(QStringLiteral(":sensor"), query.sensorId);
    q.bindValue(QStringLiteral(":metric"), query.metricKey);
    if (query.cursorUtcMs.has_value()) {
        q.bindValue(QStringLiteral(":cTs"), *query.cursorUtcMs);
        q.bindValue(QStringLiteral(":cId"),
                    query.cursorMessageId.has_value() ? *query.cursorMessageId
                                                      : QString());
    } else {
        q.bindValue(QStringLiteral(":cTs"), QVariant());
        q.bindValue(QStringLiteral(":cId"), QVariant());
    }
    const int lim = clampLimit(query.limit);
    q.bindValue(QStringLiteral(":lim"), lim + 1);
    if (!q.exec())
        return Result<Page<SeriesPoint>>::fail(sqlutil::execError(
            QStringLiteral("querySeries:exec"), q.lastError(),
            telemetrySeriesSql()));

    Page<SeriesPoint> page;
    page.limit = lim;
    while (q.next()) {
        SeriesPoint p;
        p.receivedAtUtcMs = q.value(0).toLongLong();
        p.value = q.value(1).toDouble();
        p.messageId = q.value(2).toString();
        if (page.items.size() == lim) {
            page.hasMore = true;
            break;
        }
        page.items.append(p);
    }
    if (page.hasMore && !page.items.isEmpty()) {
        page.nextCursorUtcMs = page.items.last().receivedAtUtcMs;
        page.nextCursorId = page.items.last().messageId;
    }
    return Result<Page<SeriesPoint>>::ok(std::move(page));
}

Result<Page<ValueRow>> TelemetryRepository::queryValueRows(const ValueRowQuery& query)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<Page<ValueRow>>::fail(conn.error());
    QSqlQuery q(conn.value());
    if (!q.prepare(telemetryValueRowsSql()))
        return Result<Page<ValueRow>>::fail(sqlutil::execError(
            QStringLiteral("queryValueRows:prepare"), q.lastError(),
            telemetryValueRowsSql()));
    q.bindValue(QStringLiteral(":dev"), query.deviceId);
    q.bindValue(QStringLiteral(":from"), query.fromUtcMs);
    q.bindValue(QStringLiteral(":to"), query.toUtcMs);
    if (query.cursorUtcMs.has_value()) {
        q.bindValue(QStringLiteral(":cTs"), *query.cursorUtcMs);
        q.bindValue(QStringLiteral(":cId"),
                    query.cursorMessageId.has_value() ? *query.cursorMessageId
                                                      : QString());
    } else {
        q.bindValue(QStringLiteral(":cTs"), QVariant());
        q.bindValue(QStringLiteral(":cId"), QVariant());
    }
    const int lim = clampLimit(query.limit);
    q.bindValue(QStringLiteral(":lim"), lim + 1);
    if (!q.exec())
        return Result<Page<ValueRow>>::fail(sqlutil::execError(
            QStringLiteral("queryValueRows:exec"), q.lastError(),
            telemetryValueRowsSql()));

    Page<ValueRow> page;
    page.limit = lim;
    QString lastMessageId;
    while (q.next()) {
        if (page.items.size() == lim) {
            page.hasMore = true;
            break;
        }
        ValueRow r;
        r.deviceId = q.value(0).toString();
        r.messageId = q.value(1).toString();
        r.sensorId = q.value(2).toString();
        r.metricKey = q.value(3).toString();
        r.value = q.value(4).toDouble();
        r.unit = q.value(5).toString();
        r.receivedAtUtcMs = q.value(6).toLongLong();
        if (!q.value(7).isNull())
            r.deviceTimestampUtcMs = q.value(7).toLongLong();
        lastMessageId = r.messageId;
        page.items.append(std::move(r));
    }
    if (!page.items.isEmpty()) {
        page.nextCursorUtcMs = page.items.last().receivedAtUtcMs;
        page.nextCursorId = lastMessageId;
    }
    return Result<Page<ValueRow>>::ok(std::move(page));
}

} // namespace sio
