// EventRepository.cpp — 实现见头文件。
#include "infrastructure/database/EventRepository.h"

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/SqlUtil.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace sio {

namespace {
int clampLimit(int requested)
{
    if (requested <= 0)
        return kDefaultPageLimit;
    return qMin(requested, kMaxPageLimit);
}
} // namespace

EventRepository::EventRepository(DatabaseManager& db, QString purpose)
    : m_db(db), m_purpose(std::move(purpose))
{}

Result<qint64> EventRepository::insert(const PlannedEvent& ev)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<qint64>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "INSERT INTO device_events (device_id, event_type, severity, message,"
        " occurred_at_utc_ms, raw_json) VALUES (?, ?, ?, ?, ?, ?)");
    const QVariant raw = ev.rawJson.isEmpty() ? QVariant() : QVariant(ev.rawJson);
    if (!sqlutil::prepareExec(q, sql,
                              { ev.deviceId, ev.eventType, ev.severity, ev.message,
                                ev.occurredAtUtcMs, raw }))
        return Result<qint64>::fail(sqlutil::execError(
            QStringLiteral("eventInsert"), q.lastError(), sql));
    return Result<qint64>::ok(q.lastInsertId().toLongLong());
}

Result<qint64> EventRepository::insertMqttEvent(const QString& deviceId,
                                                const QString& eventType,
                                                const QString& severity,
                                                const QString& message,
                                                qint64 occurredAtUtcMs,
                                                const QString& rawJson)
{
    PlannedEvent ev;
    ev.deviceId = deviceId;
    ev.eventType = eventType;
    ev.severity = severity;
    ev.message = message;
    ev.occurredAtUtcMs = occurredAtUtcMs;
    ev.rawJson = rawJson;
    return insert(ev);
}

Result<Page<EventRow>> EventRepository::query(const EventQuery& query)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<Page<EventRow>>::fail(conn.error());

    QString sql = QStringLiteral(
        "SELECT id, device_id, event_type, severity, message, occurred_at_utc_ms,"
        " IFNULL(raw_json,'') FROM device_events"
        " WHERE device_id = :dev AND occurred_at_utc_ms >= :from"
        "   AND occurred_at_utc_ms <= :to");
    QStringList typeBinds;
    QString placeholders;
    for (qsizetype i = 0; i < query.typeFilter.size(); ++i) {
        const QString name = QStringLiteral(":t%1").arg(i);
        typeBinds.append(name);
        if (!placeholders.isEmpty())
            placeholders += QLatin1String(", ");
        placeholders += name;
    }
    if (!placeholders.isEmpty())
        sql += QStringLiteral("   AND event_type IN (%1)").arg(placeholders);
    sql += QStringLiteral(
        "   AND (:cTs IS NULL OR occurred_at_utc_ms < :cTs"
        "        OR (occurred_at_utc_ms = :cTs AND id < :cId))"
        " ORDER BY occurred_at_utc_ms DESC, id DESC LIMIT :lim");

    QSqlQuery q(conn.value());
    if (!q.prepare(sql))
        return Result<Page<EventRow>>::fail(sqlutil::execError(
            QStringLiteral("eventQuery:prepare"), q.lastError(), sql));
    q.bindValue(QStringLiteral(":dev"), query.deviceId);
    q.bindValue(QStringLiteral(":from"), query.fromUtcMs);
    q.bindValue(QStringLiteral(":to"), query.toUtcMs);
    for (qsizetype i = 0; i < query.typeFilter.size(); ++i)
        q.bindValue(typeBinds.at(int(i)), query.typeFilter.at(int(i)));
    if (query.cursorUtcMs.has_value()) {
        q.bindValue(QStringLiteral(":cTs"), *query.cursorUtcMs);
        q.bindValue(QStringLiteral(":cId"),
                    query.cursorId.has_value()
                        ? QVariant::fromValue<qlonglong>(*query.cursorId)
                        : QVariant());
    } else {
        q.bindValue(QStringLiteral(":cTs"), QVariant());
        q.bindValue(QStringLiteral(":cId"), QVariant());
    }
    const int lim = clampLimit(query.limit);
    q.bindValue(QStringLiteral(":lim"), lim + 1);
    if (!q.exec())
        return Result<Page<EventRow>>::fail(sqlutil::execError(
            QStringLiteral("eventQuery:exec"), q.lastError(), sql));

    Page<EventRow> page;
    page.limit = lim;
    while (q.next()) {
        if (page.items.size() == lim) {
            page.hasMore = true;
            break;
        }
        EventRow r;
        r.id = q.value(0).toLongLong();
        r.deviceId = q.value(1).toString();
        r.eventType = q.value(2).toString();
        r.severity = q.value(3).toString();
        r.message = q.value(4).toString();
        r.occurredAtUtcMs = q.value(5).toLongLong();
        r.rawJson = q.value(6).toString();
        page.items.append(std::move(r));
    }
    if (!page.items.isEmpty()) {
        page.nextCursorUtcMs = page.items.last().occurredAtUtcMs;
        page.nextCursorNum = page.items.last().id;
    }
    return Result<Page<EventRow>>::ok(std::move(page));
}

} // namespace sio
