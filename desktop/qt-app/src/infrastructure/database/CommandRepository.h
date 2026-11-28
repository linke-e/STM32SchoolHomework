// CommandRepository.h — command_history 写入与查询（DATABASE_SCHEMA §4.4，冻结）。
//
// 生命周期（INTERFACE_CONTRACTS「命令生命周期」，五态状态机）：
//   发布命令 → INSERT pending；可关联 response → 终态（success/rejected/error）
//   + response_json + completed_at_utc_ms；Qt 本地超时 → timeout。
//   迟到 response 只追加到 response_json/日志，不改变已呈现终态。
//   无法关联任何 command_history 记录的 response 仅记录，不入库。
#ifndef SIO_INFRA_DATABASE_COMMANDREPOSITORY_H
#define SIO_INFRA_DATABASE_COMMANDREPOSITORY_H

#include "common/Page.h"
#include "common/Result.h"
#include "domain/DomainModels.h"

#include <QList>
#include <QString>
#include <QtGlobal>

#include <optional>

namespace sio {

class DatabaseManager;

struct CommandHistoryRow {
    QString commandId;
    QString deviceId;
    QString command;
    QString requestJson;
    QString responseJson; // 空 = 无 response
    QString status;       // pending | success | rejected | error | timeout
    qint64 createdAtUtcMs = 0;
    std::optional<qint64> completedAtUtcMs;
};

struct CommandQuery {
    QString deviceId;
    qint64 fromUtcMs = 0;
    qint64 toUtcMs = 0;
    QString statusFilter; // 空 = 全部
    std::optional<qint64> cursorUtcMs;
    std::optional<QString> cursorId;
    int limit = kDefaultPageLimit;
};

class CommandRepository {
public:
    CommandRepository(DatabaseManager& db, QString purpose);

    // 发布时调用（同事务：设备行必要时注册 + INSERT pending）。
    // 命令发往未注册设备时自动注册（status=unknown；无 last_seen 语义——
    // 出站命令不能证明设备在线）。
    Result<void> insertPending(const CommandRequest& request,
                               const QString& requestJson, qint64 createdAtUtcMs);

    // 可关联 response → 终态。返回 false = 不处于 pending（迟到/重复/未知）。
    // 迟到时调用方改用 appendLateResponse。
    Result<bool> completePending(const QString& commandId, const QString& result,
                                 const QString& responseJson,
                                 qint64 completedAtUtcMs);

    // Qt 本地超时判定（单条）。
    Result<bool> markTimeout(const QString& commandId, qint64 completedAtUtcMs);

    // 启动恢复：上一会话遗留的 pending 一律置 timeout（CleanSession=true，
    // 离线命令不会被 Broker 排队重投）。
    Result<int> timeoutAllPending(qint64 completedAtUtcMs);

    // 迟到 response：response_json 追加（首条则写入；已有则包成 JSON 数组追加），
    // 不改 status / completed_at。
    Result<void> appendLateResponse(const QString& commandId,
                                    const QString& responseJson);

    Result<std::optional<CommandHistoryRow>> find(const QString& commandId);
    Result<Page<CommandHistoryRow>> query(const CommandQuery& query);
    // pending 数量（同设备并发闸门用；软上限见 CommandBook）。
    Result<int> pendingCount(const QString& deviceId);

private:
    DatabaseManager& m_db;
    QString m_purpose;
};

} // namespace sio

#endif // SIO_INFRA_DATABASE_COMMANDREPOSITORY_H
