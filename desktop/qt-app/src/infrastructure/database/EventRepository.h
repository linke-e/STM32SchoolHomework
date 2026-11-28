// EventRepository.h — device_events 写入与查询（DATABASE_SCHEMA §4.3/§7）。
//
// event_type 值域（冻结）：
//   MQTT event 转存 11 项（severity 取消息值）；Qt 自建：sensor_error(warning,
//   60 s/device+sensor 限频由调用方完成)、device_status_changed(info)、
//   db_write_failed(error，仅日志/错误通道——库不可写时无法落库)。
#ifndef SIO_INFRA_DATABASE_EVENTREPOSITORY_H
#define SIO_INFRA_DATABASE_EVENTREPOSITORY_H

#include "common/Page.h"
#include "common/Result.h"
#include "infrastructure/protocol/Mappers.h"

#include <QList>
#include <QString>
#include <QtGlobal>

#include <optional>

namespace sio {

class DatabaseManager;

struct EventRow {
    qint64 id = 0;
    QString deviceId;
    QString eventType;
    QString severity;
    QString message;
    qint64 occurredAtUtcMs = 0;
    QString rawJson;
};

struct EventQuery {
    QString deviceId;   // 必填
    qint64 fromUtcMs = 0;
    qint64 toUtcMs = 0;
    QList<QString> typeFilter; // 空 = 全部
    std::optional<qint64> cursorUtcMs;
    std::optional<qint64> cursorId; // 同毫秒次键（id DESC）
    int limit = kDefaultPageLimit;
};

class EventRepository {
public:
    EventRepository(DatabaseManager& db, QString purpose);

    // 单条写入（设备行须已存在——消息路径均先经 touch/register）。
    Result<qint64> insert(const PlannedEvent& ev);

    // MQTT event 消息转存的便捷封装（rawJson = 原始 envelope 文本）。
    Result<qint64> insertMqttEvent(const QString& deviceId, const QString& eventType,
                                   const QString& severity, const QString& message,
                                   qint64 occurredAtUtcMs, const QString& rawJson);

    Result<Page<EventRow>> query(const EventQuery& query);

private:
    DatabaseManager& m_db;
    QString m_purpose;
};

} // namespace sio

#endif // SIO_INFRA_DATABASE_EVENTREPOSITORY_H
