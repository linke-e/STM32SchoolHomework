// CommandRepository.cpp — 实现见头文件。
#include "infrastructure/database/CommandRepository.h"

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

CommandHistoryRow readRow(QSqlQuery& q)
{
    CommandHistoryRow r;
    r.commandId = q.value(0).toString();
    r.deviceId = q.value(1).toString();
    r.command = q.value(2).toString();
    r.requestJson = q.value(3).toString();
    r.responseJson = q.value(4).isNull() ? QString() : q.value(4).toString();
    r.status = q.value(5).toString();
    r.createdAtUtcMs = q.value(6).toLongLong();
    if (!q.value(7).isNull())
        r.completedAtUtcMs = q.value(7).toLongLong();
    return r;
}

const char* kSelectCols =
    "command_id, device_id, command, request_json, response_json, status,"
    " created_at_utc_ms, completed_at_utc_ms";
} // namespace

CommandRepository::CommandRepository(DatabaseManager& db, QString purpose)
    : m_db(db), m_purpose(std::move(purpose))
{}

Result<void> CommandRepository::insertPending(const CommandRequest& request,
                                              const QString& requestJson,
                                              qint64 createdAtUtcMs)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<void>::fail(conn.error());
    QSqlDatabase db = conn.value();
    DbTxn txn(db);
    if (!txn.begin())
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("cmdInsert:BEGIN"), db.lastError()));

    // FK 前置：设备行必要时注册（不更新 last_seen）
    QSqlQuery reg(db);
    const QString regSql = QStringLiteral(
        "INSERT OR IGNORE INTO devices (device_id, display_name, status,"
        " created_at_utc_ms, updated_at_utc_ms) VALUES (?, ?, 'unknown', ?, ?)");
    if (!sqlutil::prepareExec(reg, regSql,
                              { request.deviceId, request.deviceId, createdAtUtcMs,
                                createdAtUtcMs }))
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("cmdInsert:register"), reg.lastError(), regSql));

    QSqlQuery ins(db);
    const QString insSql = QStringLiteral(
        "INSERT INTO command_history (command_id, device_id, command,"
        " request_json, status, created_at_utc_ms)"
        " VALUES (?, ?, ?, ?, 'pending', ?)");
    if (!sqlutil::prepareExec(ins, insSql,
                              { request.commandId, request.deviceId, request.command,
                                requestJson, createdAtUtcMs }))
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("cmdInsert:insert"), ins.lastError(), insSql));

    if (!txn.commit())
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("cmdInsert:COMMIT"), db.lastError()));
    return Result<void>::ok();
}

Result<bool> CommandRepository::completePending(const QString& commandId,
                                                const QString& result,
                                                const QString& responseJson,
                                                qint64 completedAtUtcMs)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<bool>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "UPDATE command_history SET status = ?, response_json = ?,"
        " completed_at_utc_ms = ? WHERE command_id = ? AND status = 'pending'");
    if (!sqlutil::prepareExec(q, sql,
                              { result, responseJson, completedAtUtcMs, commandId }))
        return Result<bool>::fail(sqlutil::execError(
            QStringLiteral("cmdComplete"), q.lastError(), sql));
    return Result<bool>::ok(q.numRowsAffected() == 1);
}

Result<bool> CommandRepository::markTimeout(const QString& commandId,
                                            qint64 completedAtUtcMs)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<bool>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "UPDATE command_history SET status = 'timeout', completed_at_utc_ms = ?"
        " WHERE command_id = ? AND status = 'pending'");
    if (!sqlutil::prepareExec(q, sql, { completedAtUtcMs, commandId }))
        return Result<bool>::fail(sqlutil::execError(
            QStringLiteral("cmdTimeout"), q.lastError(), sql));
    return Result<bool>::ok(q.numRowsAffected() == 1);
}

Result<int> CommandRepository::timeoutAllPending(qint64 completedAtUtcMs)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<int>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "UPDATE command_history SET status = 'timeout', completed_at_utc_ms = ?"
        " WHERE status = 'pending'");
    if (!sqlutil::prepareExec(q, sql, { completedAtUtcMs }))
        return Result<int>::fail(sqlutil::execError(
            QStringLiteral("cmdTimeoutAll"), q.lastError(), sql));
    return Result<int>::ok(q.numRowsAffected());
}

Result<void> CommandRepository::appendLateResponse(const QString& commandId,
                                                   const QString& responseJson)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<void>::fail(conn.error());
    QSqlDatabase db = conn.value();
    DbTxn txn(db);
    if (!txn.begin())
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("cmdLate:BEGIN"), db.lastError()));

    QSqlQuery sel(db);
    const QString selSql = QStringLiteral(
        "SELECT response_json FROM command_history WHERE command_id = ?");
    if (!sqlutil::prepareExec(sel, selSql, { commandId }))
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("cmdLate:select"), sel.lastError(), selSql));
    if (!sel.next())
        return Result<void>::fail(AppError(ErrorCode::DbWriteFailed,
                                           QStringLiteral("追加迟到响应失败：命令不存在"),
                                           QStringLiteral("infra.db"), false));
    const QString existing = sel.value(0).isNull() ? QString() : sel.value(0).toString();
    QString merged;
    if (existing.isEmpty()) {
        merged = responseJson;
    } else {
        const QString t = existing.trimmed();
        if (t.startsWith(u'[')) {
            // 已是数组：在最后一个 ']' 前插入
            const qsizetype end = t.lastIndexOf(u']');
            merged = t.left(end) + QLatin1String(", ") + responseJson
                     + t.mid(end);
        } else {
            merged = QStringLiteral("[%1, %2]").arg(t, responseJson);
        }
    }

    QSqlQuery up(db);
    const QString upSql = QStringLiteral(
        "UPDATE command_history SET response_json = ? WHERE command_id = ?");
    if (!sqlutil::prepareExec(up, upSql, { merged, commandId }))
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("cmdLate:update"), up.lastError(), upSql));

    if (!txn.commit())
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("cmdLate:COMMIT"), db.lastError()));
    return Result<void>::ok();
}

Result<std::optional<CommandHistoryRow>> CommandRepository::find(const QString& commandId)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<std::optional<CommandHistoryRow>>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral("SELECT %1 FROM command_history WHERE command_id = ?")
                            .arg(QLatin1String(kSelectCols));
    if (!sqlutil::prepareExec(q, sql, { commandId }))
        return Result<std::optional<CommandHistoryRow>>::fail(sqlutil::execError(
            QStringLiteral("cmdFind"), q.lastError(), sql));
    if (!q.next())
        return Result<std::optional<CommandHistoryRow>>::ok(std::nullopt);
    return Result<std::optional<CommandHistoryRow>>::ok(readRow(q));
}

Result<Page<CommandHistoryRow>> CommandRepository::query(const CommandQuery& query)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<Page<CommandHistoryRow>>::fail(conn.error());

    QString sql = QStringLiteral("SELECT %1 FROM command_history"
                                 " WHERE device_id = :dev"
                                 "   AND created_at_utc_ms >= :from"
                                 "   AND created_at_utc_ms <= :to")
                      .arg(QLatin1String(kSelectCols));
    if (!query.statusFilter.isEmpty())
        sql += QStringLiteral("   AND status = :status");
    sql += QStringLiteral(
        "   AND (:cTs IS NULL OR created_at_utc_ms < :cTs"
        "        OR (created_at_utc_ms = :cTs AND command_id < :cId))"
        " ORDER BY created_at_utc_ms DESC, command_id DESC LIMIT :lim");

    QSqlQuery q(conn.value());
    if (!q.prepare(sql))
        return Result<Page<CommandHistoryRow>>::fail(sqlutil::execError(
            QStringLiteral("cmdQuery:prepare"), q.lastError(), sql));
    q.bindValue(QStringLiteral(":dev"), query.deviceId);
    q.bindValue(QStringLiteral(":from"), query.fromUtcMs);
    q.bindValue(QStringLiteral(":to"), query.toUtcMs);
    if (!query.statusFilter.isEmpty())
        q.bindValue(QStringLiteral(":status"), query.statusFilter);
    if (query.cursorUtcMs.has_value()) {
        q.bindValue(QStringLiteral(":cTs"), *query.cursorUtcMs);
        q.bindValue(QStringLiteral(":cId"),
                    query.cursorId.has_value() ? *query.cursorId : QString());
    } else {
        q.bindValue(QStringLiteral(":cTs"), QVariant());
        q.bindValue(QStringLiteral(":cId"), QVariant());
    }
    const int lim = clampLimit(query.limit);
    q.bindValue(QStringLiteral(":lim"), lim + 1);
    if (!q.exec())
        return Result<Page<CommandHistoryRow>>::fail(sqlutil::execError(
            QStringLiteral("cmdQuery:exec"), q.lastError(), sql));

    Page<CommandHistoryRow> page;
    page.limit = lim;
    while (q.next()) {
        if (page.items.size() == lim) {
            page.hasMore = true;
            break;
        }
        page.items.append(readRow(q));
    }
    if (!page.items.isEmpty()) {
        page.nextCursorUtcMs = page.items.last().createdAtUtcMs;
        page.nextCursorId = page.items.last().commandId;
    }
    return Result<Page<CommandHistoryRow>>::ok(std::move(page));
}

Result<int> CommandRepository::pendingCount(const QString& deviceId)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<int>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "SELECT COUNT(*) FROM command_history WHERE device_id = ?"
        " AND status = 'pending'");
    if (!sqlutil::prepareExec(q, sql, { deviceId }))
        return Result<int>::fail(sqlutil::execError(
            QStringLiteral("cmdPendingCount"), q.lastError(), sql));
    if (!q.next())
        return Result<int>::ok(0);
    return Result<int>::ok(q.value(0).toInt());
}

} // namespace sio
