// CommandService.cpp — 见头文件。
#include "business/CommandService.h"

#include "business/MetricCatalog.h"
#include "business/Validation.h"
#include "infrastructure/logging/Logger.h"
#include "infrastructure/mqtt/MqttService.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

namespace sio {
namespace {
const char* kSubsystem = "biz.command";

QString nowIso()
{
    return Validation::formatUtcMs(QDateTime::currentMSecsSinceEpoch());
}
} // namespace

// ---------------------------------------------------------------- 发布适配器

void MqttCommandPublisher::publish(const QString& deviceId,
                                   const CommandRequest& request)
{
    m_service.publishCommand(deviceId, request);
}

// ---------------------------------------------------------------- CommandService

CommandService::CommandService(ICommandPublisher* publisher, QObject* parent)
    : QObject(parent)
    , m_publisher(publisher)
{
}

QString CommandService::newCommandId()
{
    // 与 infrastructure 同规则：32 位十六进制（DATA_SCHEMA §1：≤32 字符小写）。
    return QUuid::createUuid().toString(QUuid::Id128);
}

QString CommandService::sendCheckText(SendCheck check)
{
    switch (check) {
    case SendCheck::Ok:
        return QStringLiteral("可发送");
    case SendCheck::BrokerDisconnected:
        return QStringLiteral("Broker 未连接——命令不会被投递（设置页可重连）");
    case SendCheck::DeviceStateUnknown:
        return QStringLiteral("设备状态未知——尚未收到该设备的 status 消息");
    case SendCheck::DeviceOffline:
        return QStringLiteral("设备离线——发送入口已禁用");
    case SendCheck::PendingExists:
        return QStringLiteral("该设备已有待完成命令——等待其终态后再发送");
    case SendCheck::DeviceIdInvalid:
        return QStringLiteral("device_id 不符合 ID 格式（DATA_SCHEMA §1）");
    case SendCheck::IntervalOutOfRange:
        return QStringLiteral("采集周期越界（2000–3600000 ms，MQTT §8）");
    case SendCheck::PublisherMissing:
        return QStringLiteral("发布器未装配（应用装配错误）");
    }
    return QString();
}

CommandService::SendCheck CommandService::checkSendable(const QString& deviceId,
                                                        int intervalMs) const
{
    // 判定顺序：装配缺位 → **静态格式错误优先**（输入本身非法时是最主要
    // 原因）→ 动态原因（Broker/设备状态/并发闸门）。
    // fail-closed：brokerConnectedOf 未注入（装配缺位/测试未设）按"未连接"处理。
    if (m_publisher == nullptr)
        return SendCheck::PublisherMissing;
    if (!Validation::isValidId(deviceId))
        return SendCheck::DeviceIdInvalid;
    if (!Validation::isValidSamplingInterval(intervalMs))
        return SendCheck::IntervalOutOfRange;
    if (!brokerConnectedOf || !brokerConnectedOf())
        return SendCheck::BrokerDisconnected;
    const QString state = deviceStateOf ? deviceStateOf(deviceId)
                                        : QStringLiteral("unknown");
    if (state == QLatin1String("unknown"))
        return SendCheck::DeviceStateUnknown;
    if (state == QLatin1String("offline"))
        return SendCheck::DeviceOffline;
    if (hasPending(deviceId))
        return SendCheck::PendingExists;
    return SendCheck::Ok;
}

CommandService::SendOutcome CommandService::sendSamplingInterval(
    const QString& deviceId, int intervalMs)
{
    SendOutcome out;
    const SendCheck check = checkSendable(deviceId, intervalMs);
    if (check != SendCheck::Ok) {
        out.failure = check;
        return out;
    }

    CommandUiRecord record;
    record.commandId = newCommandId();
    record.deviceId = deviceId;
    record.command = QStringLiteral("set_sampling_interval");
    record.status = QStringLiteral("pending");
    record.sentAtUtcMs = QDateTime::currentMSecsSinceEpoch();

    CommandRequest request;
    request.deviceId = deviceId; // publishCommand 以参数为准（冻结签名归一）
    request.commandId = record.commandId;
    request.command = record.command;
    request.parameters.insert(QStringLiteral("interval_ms"), intervalMs);

    m_publisher->publish(deviceId, request);
    m_records.insert(record.commandId, record);

    Logger::instance().log(LogLevel::Info, QLatin1String(kSubsystem),
                           QStringLiteral("%1 已发布 set_sampling_interval "
                                          "device=%2 command_id=%3 interval=%4ms")
                               .arg(nowIso(), deviceId, record.commandId)
                               .arg(intervalMs));
    out.ok = true;
    out.record = record;
    emit commandUpdated(record.commandId);
    return out;
}

void CommandService::applyResponse(CommandUiRecord& record,
                                   const CommandResponse& resp,
                                   qint64 completedAtUtcMs)
{
    record.status = resp.result;
    record.errorCode = resp.errorCode;
    record.message = resp.message;
    record.applied = resp.applied;
    record.completedAtUtcMs = completedAtUtcMs;
}

void CommandService::onResponse(const CommandResponse& response)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto it = m_records.find(response.commandId);
    if (it == m_records.end())
        return; // 无法关联：infrastructure 已仅记录（J6/Q6），本层不再处理

    if (it->status == QLatin1String("pending")) {
        applyResponse(*it, response, now);
        Logger::instance().log(
            LogLevel::Info, QLatin1String(kSubsystem),
            QStringLiteral("%1 命令终态 command_id=%2 result=%3 code=%4")
                .arg(nowIso(), it->commandId, it->status)
                .arg(it->errorCode));
        emit commandUpdated(it->commandId);
        return;
    }

    // 已呈现终态 → 迟到响应：仅提示，不改终态（API_USAGE §5.5 冻结语义）
    CommandUiRecord& record = *it;
    record.late = true;
    record.lateNote =
        QStringLiteral("%1 迟到响应 result=%2 code=%3：%4")
            .arg(nowIso(), response.result)
            .arg(response.errorCode)
            .arg(response.message);
    Logger::instance().log(LogLevel::Info, QLatin1String(kSubsystem),
                           QStringLiteral("%1 迟到响应（终态保持 %2）command_id=%3")
                               .arg(nowIso(), record.status, record.commandId));
    emit lateResponse(record.commandId, record.status, response.result,
                      response.message);
}

bool CommandService::hasPending(const QString& deviceId) const
{
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
        if (it->deviceId == deviceId && it->status == QLatin1String("pending"))
            return true;
    }
    return false;
}

const CommandUiRecord* CommandService::record(const QString& commandId) const
{
    const auto it = m_records.constFind(commandId);
    return it == m_records.cend() ? nullptr : &it.value();
}

void CommandService::applyHistory(const QList<CommandHistoryRow>& rows)
{
    for (const CommandHistoryRow& row : rows) {
        if (m_records.contains(row.commandId))
            continue; // 本会话已跟踪（状态以会话内为准）
        if (row.status == QLatin1String("pending"))
            continue; // 启动恢复已置 timeout；防御性跳过残留 pending

        CommandUiRecord record;
        record.commandId = row.commandId;
        record.deviceId = row.deviceId;
        record.command = row.command;
        record.status = row.status;
        record.sentAtUtcMs = row.createdAtUtcMs;
        record.completedAtUtcMs = row.completedAtUtcMs;
        record.fromHistory = true;
        if (!row.responseJson.isEmpty()) {
            const QJsonDocument doc =
                QJsonDocument::fromJson(row.responseJson.toUtf8());
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                record.errorCode = obj.value(QLatin1String("error_code")).toInt();
                record.message = obj.value(QLatin1String("message")).toString();
                record.applied =
                    obj.value(QLatin1String("applied")).toObject().toVariantMap();
            }
        }
        m_records.insert(record.commandId, record);
    }
}

void CommandService::resetHistoryRecords()
{
    for (auto it = m_records.begin(); it != m_records.end();) {
        if (it->fromHistory && it->status != QLatin1String("pending"))
            it = m_records.erase(it);
        else
            ++it;
    }
}

} // namespace sio
