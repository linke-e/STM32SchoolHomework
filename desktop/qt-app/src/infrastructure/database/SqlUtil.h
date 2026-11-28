// SqlUtil.h — QSqlQuery 绑定/执行/错误映射的小工具（仓储内部共用）。
#ifndef SIO_INFRA_DATABASE_SQLUTIL_H
#define SIO_INFRA_DATABASE_SQLUTIL_H

#include "common/AppError.h"

#include <QList>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QVariant>

namespace sio {
namespace sqlutil {

inline constexpr const char* kDbSubsystem = "infra.db";

// 按序绑定并执行；失败返回 false（错误经 lastError() 获取）。
bool prepareExec(QSqlQuery& q, const QString& sql, const QList<QVariant>& binds);

// 读单值（首行首列）；无行/失败 → std::nullopt。
std::optional<QVariant> scalar(QSqlDatabase db, const QString& sql,
                               const QList<QVariant>& binds = {});

// 统一错误映射：任意执行期失败 → AppError{5002 db_write_failed}（含 SQL 摘要诊断）。
AppError execError(const QString& action, const QSqlError& e, const QString& sqlSample = {});

} // namespace sqlutil
} // namespace sio

#endif // SIO_INFRA_DATABASE_SQLUTIL_H
