// SqlUtil.cpp — 见头文件。
#include "infrastructure/database/SqlUtil.h"

#include <QSqlError>

namespace sio {
namespace sqlutil {

bool prepareExec(QSqlQuery& q, const QString& sql, const QList<QVariant>& binds)
{
    if (!q.prepare(sql))
        return false;
    for (const QVariant& v : binds)
        q.addBindValue(v);
    return q.exec();
}

std::optional<QVariant> scalar(QSqlDatabase db, const QString& sql,
                               const QList<QVariant>& binds)
{
    QSqlQuery q(db);
    if (!prepareExec(q, sql, binds) || !q.next())
        return std::nullopt;
    return q.value(0);
}

AppError execError(const QString& action, const QSqlError& e, const QString& sqlSample)
{
    QString detail = QStringLiteral("%1: %2 | %3")
                         .arg(action, e.driverText(), e.databaseText());
    if (!sqlSample.isEmpty())
        detail += QStringLiteral(" | SQL: ") + sqlSample.left(160);
    return AppError(ErrorCode::DbWriteFailed, QStringLiteral("数据库写入失败"),
                    QLatin1String(kDbSubsystem), true, detail);
}

} // namespace sqlutil
} // namespace sio
