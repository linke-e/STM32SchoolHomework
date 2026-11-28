// CommandBook.h — 待完成命令的进程内跟踪（工作线程内使用，非线程安全）。
//
// 职责：发布成功的命令进入跟踪；到期扫描产生本地超时（result=timeout/1006，
// Qt 本地判定，INTERFACE_CONTRACTS「命令生命周期」）；迟到的 response 仍可经
// CommandRepository 关联（appendLateResponse），Book 只负责 pending 集合。
// 数据库是终态的持久真源（五态），Book 是超时驱动器。
#ifndef SIO_INFRA_MQTT_COMMANDBOOK_H
#define SIO_INFRA_MQTT_COMMANDBOOK_H

#include "domain/DomainModels.h"

#include <QHash>
#include <QString>
#include <QtGlobal>

#include <vector>

namespace sio {

class CommandBook {
public:
    struct Entry {
        CommandRequest request;
        QString messageId;
        qint64 sentAtUtcMs = 0;
    };

    void start(const CommandRequest& request, const QString& messageId,
               qint64 sentAtUtcMs)
    {
        m_pending.insert(request.commandId,
                         Entry{ request, messageId, sentAtUtcMs });
    }

    bool remove(const QString& commandId) { return m_pending.remove(commandId) == 1; }
    bool contains(const QString& commandId) const { return m_pending.contains(commandId); }
    int pendingCount(const QString& deviceId) const
    {
        int n = 0;
        for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
            if (it.value().request.deviceId == deviceId)
                ++n;
        return n;
    }

    // 到期扫描：返回本地超时列表（按到期时间序），并从 pending 移除。
    // 超时判定：nowMs - sentAtUtcMs > timeoutMs（自发布起算；默认 5000 ms 且
    // 必须 > ESP 最坏预算 4200 ms——由 MqttConfig.validate 保证）。
    struct TimeoutHit {
        QString commandId;
        QString deviceId;
        CommandResponse response; // result=timeout, error_code=1006
    };
    std::vector<TimeoutHit> expire(qint64 nowMs, qint64 timeoutMs)
    {
        std::vector<TimeoutHit> hits;
        for (auto it = m_pending.begin(); it != m_pending.end();) {
            if (nowMs - it.value().sentAtUtcMs > timeoutMs) {
                TimeoutHit h;
                h.commandId = it.value().request.commandId;
                h.deviceId = it.value().request.deviceId;
                h.response.commandId = h.commandId;
                h.response.result = QStringLiteral("timeout");
                h.response.errorCode = 1006; // DATA_SCHEMA §5：command_timeout
                h.response.message =
                    QStringLiteral("Qt 本地超时判定（> %1 ms，自发布起算）").arg(timeoutMs);
                hits.push_back(std::move(h));
                it = m_pending.erase(it);
            } else {
                ++it;
            }
        }
        return hits;
    }

private:
    QHash<QString, Entry> m_pending;
};

} // namespace sio

#endif // SIO_INFRA_MQTT_COMMANDBOOK_H
