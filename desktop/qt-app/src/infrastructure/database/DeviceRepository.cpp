// DeviceRepository.cpp — 实现见头文件。
#include "infrastructure/database/DeviceRepository.h"

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/SqlUtil.h"
#include "infrastructure/logging/Logger.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace sio {

DeviceRepository::DeviceRepository(DatabaseManager& db, QString purpose)
    : m_db(db), m_purpose(std::move(purpose))
{}

Result<void> DeviceRepository::touchFromGateway(const QString& deviceId,
                                                qint64 receivedAtUtcMs)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<void>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "INSERT INTO devices (device_id, display_name, status, last_seen_utc_ms,"
        " created_at_utc_ms, updated_at_utc_ms) VALUES (?, ?, 'unknown', ?, ?, ?)"
        " ON CONFLICT(device_id) DO UPDATE SET"
        " last_seen_utc_ms=excluded.last_seen_utc_ms,"
        " updated_at_utc_ms=excluded.updated_at_utc_ms");
    if (!sqlutil::prepareExec(q, sql, { deviceId, deviceId, receivedAtUtcMs,
                                        receivedAtUtcMs, receivedAtUtcMs }))
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("touchFromGateway"), q.lastError(), sql));
    return Result<void>::ok();
}

Result<void> DeviceRepository::registerIfMissing(const QString& deviceId)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<void>::fail(conn.error());
    QSqlQuery q(conn.value());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString sql = QStringLiteral(
        "INSERT OR IGNORE INTO devices (device_id, display_name, status,"
        " created_at_utc_ms, updated_at_utc_ms)"
        " VALUES (?, ?, 'unknown', ?, ?)");
    if (!sqlutil::prepareExec(q, sql, { deviceId, deviceId, now, now }))
        return Result<void>::fail(sqlutil::execError(
            QStringLiteral("registerIfMissing"), q.lastError(), sql));
    return Result<void>::ok();
}

Result<StatusApplyOutcome> DeviceRepository::applyStatus(const DeviceStatusApply& a)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<StatusApplyOutcome>::fail(conn.error());
    QSqlDatabase db = conn.value();

    StatusApplyOutcome out;
    DbTxn txn(db);
    if (!txn.begin())
        return Result<StatusApplyOutcome>::fail(sqlutil::execError(
            QStringLiteral("applyStatus:BEGIN"), db.lastError()));

    // 读旧状态（用于变化检测与事件描述）
    QSqlQuery sel(db);
    const QString selSql = QStringLiteral(
        "SELECT status FROM devices WHERE device_id = ?");
    if (!sqlutil::prepareExec(sel, selSql, { a.deviceId }))
        return Result<StatusApplyOutcome>::fail(sqlutil::execError(
            QStringLiteral("applyStatus:select"), sel.lastError(), selSql));
    const bool existed = sel.next();
    out.previousStatus = existed ? sel.value(0).toString() : QStringLiteral("unknown");

    // UPSERT：status 消息 → 写 status + last_seen + updated_at；
    // firmware_version 仅当非 null 时更新（DB §4.1）
    QSqlQuery up(db);
    const QString upSql = QStringLiteral(
        "INSERT INTO devices (device_id, display_name, status, firmware_version,"
        " last_seen_utc_ms, created_at_utc_ms, updated_at_utc_ms)"
        " VALUES (?, ?, ?, ?, ?, ?, ?)"
        " ON CONFLICT(device_id) DO UPDATE SET"
        " status=excluded.status,"
        " last_seen_utc_ms=excluded.last_seen_utc_ms,"
        " updated_at_utc_ms=excluded.updated_at_utc_ms,"
        " firmware_version=CASE WHEN excluded.firmware_version IS NULL"
        " THEN devices.firmware_version ELSE excluded.firmware_version END");
    const QVariant fw =
        a.firmwareVersion.isEmpty() ? QVariant() : QVariant(a.firmwareVersion);
    if (!sqlutil::prepareExec(up, upSql, { a.deviceId, a.deviceId, a.state, fw,
                                           a.receivedAtUtcMs, a.receivedAtUtcMs,
                                           a.receivedAtUtcMs }))
        return Result<StatusApplyOutcome>::fail(sqlutil::execError(
            QStringLiteral("applyStatus:upsert"), up.lastError(), upSql));
    out.inserted = !existed;
    out.stateChanged = !existed || out.previousStatus != a.state;

    if (out.stateChanged) {
        QSqlQuery ev(db);
        const QString evSql = QStringLiteral(
            "INSERT INTO device_events (device_id, event_type, severity, message,"
            " occurred_at_utc_ms) VALUES (?, 'device_status_changed', 'info', ?, ?)");
        const QString msg = QStringLiteral("device %1: %2 -> %3")
                                .arg(a.deviceId, out.previousStatus, a.state);
        if (!sqlutil::prepareExec(ev, evSql, { a.deviceId, msg, a.receivedAtUtcMs }))
            return Result<StatusApplyOutcome>::fail(sqlutil::execError(
                QStringLiteral("applyStatus:event"), ev.lastError(), evSql));
    }

    if (!txn.commit())
        return Result<StatusApplyOutcome>::fail(sqlutil::execError(
            QStringLiteral("applyStatus:COMMIT"), db.lastError()));
    return Result<StatusApplyOutcome>::ok(out);
}

Result<void> DeviceRepository::upsertSensors(QSqlDatabase db, const QString& deviceId,
                                             const QList<SensorRow>& sensors)
{
    QSqlQuery q(db);
    const QString sql = QStringLiteral(
        "INSERT INTO sensors (device_id, sensor_id, sensor_type, display_name)"
        " VALUES (?, ?, ?, ?)"
        " ON CONFLICT(device_id, sensor_id) DO UPDATE SET"
        " sensor_type=excluded.sensor_type");
    for (const SensorRow& s : sensors) {
        if (!sqlutil::prepareExec(q, sql, { deviceId, s.sensorId, s.sensorType,
                                            s.displayName.isEmpty() ? s.sensorId
                                                                    : s.displayName }))
            return Result<void>::fail(sqlutil::execError(
                QStringLiteral("upsertSensors"), q.lastError(), sql));
    }
    return Result<void>::ok();
}

Result<QList<DeviceRow>> DeviceRepository::listDevices()
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<QList<DeviceRow>>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "SELECT device_id, display_name, status, IFNULL(firmware_version,''),"
        " last_seen_utc_ms, created_at_utc_ms, updated_at_utc_ms"
        " FROM devices ORDER BY device_id ASC");
    if (!sqlutil::prepareExec(q, sql, {}))
        return Result<QList<DeviceRow>>::fail(sqlutil::execError(
            QStringLiteral("listDevices"), q.lastError(), sql));
    QList<DeviceRow> rows;
    while (q.next()) {
        DeviceRow r;
        r.deviceId = q.value(0).toString();
        r.displayName = q.value(1).toString();
        r.status = q.value(2).toString();
        r.firmwareVersion = q.value(3).toString();
        if (!q.value(4).isNull())
            r.lastSeenUtcMs = q.value(4).toLongLong();
        r.createdAtUtcMs = q.value(5).toLongLong();
        r.updatedAtUtcMs = q.value(6).toLongLong();
        rows.append(std::move(r));
    }
    return Result<QList<DeviceRow>>::ok(std::move(rows));
}

Result<QList<SensorRow>> DeviceRepository::sensorsOf(const QString& deviceId)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<QList<SensorRow>>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "SELECT device_id, sensor_id, sensor_type, display_name, enabled"
        " FROM sensors WHERE device_id = ? ORDER BY sensor_id ASC");
    if (!sqlutil::prepareExec(q, sql, { deviceId }))
        return Result<QList<SensorRow>>::fail(sqlutil::execError(
            QStringLiteral("sensorsOf"), q.lastError(), sql));
    QList<SensorRow> rows;
    while (q.next()) {
        SensorRow r;
        r.deviceId = q.value(0).toString();
        r.sensorId = q.value(1).toString();
        r.sensorType = q.value(2).toString();
        r.displayName = q.value(3).toString();
        r.enabled = q.value(4).toInt() != 0;
        rows.append(std::move(r));
    }
    return Result<QList<SensorRow>>::ok(std::move(rows));
}

Result<std::optional<DeviceRow>> DeviceRepository::find(const QString& deviceId)
{
    auto conn = m_db.connection(m_purpose);
    if (!conn.isOk())
        return Result<std::optional<DeviceRow>>::fail(conn.error());
    QSqlQuery q(conn.value());
    const QString sql = QStringLiteral(
        "SELECT device_id, display_name, status, IFNULL(firmware_version,''),"
        " last_seen_utc_ms, created_at_utc_ms, updated_at_utc_ms"
        " FROM devices WHERE device_id = ?");
    if (!sqlutil::prepareExec(q, sql, { deviceId }))
        return Result<std::optional<DeviceRow>>::fail(sqlutil::execError(
            QStringLiteral("deviceFind"), q.lastError(), sql));
    if (!q.next())
        return Result<std::optional<DeviceRow>>::ok(std::nullopt);
    DeviceRow r;
    r.deviceId = q.value(0).toString();
    r.displayName = q.value(1).toString();
    r.status = q.value(2).toString();
    r.firmwareVersion = q.value(3).toString();
    if (!q.value(4).isNull())
        r.lastSeenUtcMs = q.value(4).toLongLong();
    r.createdAtUtcMs = q.value(5).toLongLong();
    r.updatedAtUtcMs = q.value(6).toLongLong();
    return Result<std::optional<DeviceRow>>::ok(
        std::optional<DeviceRow>(std::move(r)));
}

} // namespace sio
