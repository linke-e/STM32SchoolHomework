// CommandService.h — 命令 UI 状态机用例（INTERFACE_CONTRACTS「命令生命周期」FROZEN）。
//
// 状态机（呈现契约）：
//   pending → success | rejected | error | timeout（DB command_history 五态一致）；
//   UI 至少呈现四态 pending/success/rejected/timeout；error 归并"失败"展示但
//   **保留 error_code 细节**（tooltip/详情）；迟到 response 只提示不改终态。
//
// 超时判定不在本层重复实现：infrastructure CommandBook（tick 250 ms）自发布起
// 5000 ms 合成 `commandResponseReceived(result=timeout, error_code=1006)`；publish
// 立即失败亦合成 timeout（MqttWorker::handlePublishCommand）——本层只消费该信号。
//
// 发送闸门（SHOULD，O5 重点项之三）：
//   Broker 未连接 ∨ 设备 offline/unknown ∨ 该设备已有 pending → 拒发并给出原因；
//   device_id/interval_ms 先经 Validation（DATA_SCHEMA §1 / MQTT §8）再提交。
#ifndef SIO_BUSINESS_COMMANDSERVICE_H
#define SIO_BUSINESS_COMMANDSERVICE_H

#include "domain/DomainModels.h"
#include "infrastructure/database/CommandRepository.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantMap>

#include <functional>
#include <optional>

namespace sio {

class MqttService;

// 发布抽象（测试注入桩用；生产适配 MqttService::publishCommand）。
class ICommandPublisher {
public:
    virtual ~ICommandPublisher() = default;
    virtual void publish(const QString& deviceId, const CommandRequest& request) = 0;
};

// 生产适配器：仅调用冻结公共 API。
class MqttCommandPublisher : public ICommandPublisher {
public:
    explicit MqttCommandPublisher(MqttService& service) : m_service(service) {}
    void publish(const QString& deviceId, const CommandRequest& request) override;

private:
    MqttService& m_service;
};

// 会话内命令记录（UI 呈现直接消费；DB 仍是终态持久真源）。
struct CommandUiRecord {
    QString commandId;
    QString deviceId;
    QString command;
    QString status; // pending | success | rejected | error | timeout
    int errorCode = 0;
    QString message;
    QVariantMap applied; // set_sampling_interval success 时含 interval_ms
    qint64 sentAtUtcMs = 0;
    std::optional<qint64> completedAtUtcMs;
    bool late = false;    // 终态后收到过迟到响应
    QString lateNote;     // 迟到响应摘要（呈现用）
    bool fromHistory = false; // 来自历史查询登记（非本会话发布）
};

class CommandService : public QObject {
    Q_OBJECT
public:
    explicit CommandService(ICommandPublisher* publisher, QObject* parent = nullptr);

    // ---- 发送闸门输入（AppContext 注入；测试可直接设桩） ----
    // deviceId → "online" | "offline" | "unknown"（TelemetryMonitor/DeviceRegistry 提供）。
    std::function<QString(const QString&)> deviceStateOf;
    // Broker 连接状态（connectionStateChanged 维护）。
    std::function<bool()> brokerConnectedOf;

    enum class SendCheck {
        Ok = 0,
        BrokerDisconnected,   // Broker 未连接
        DeviceStateUnknown,   // 设备状态未知（未收到 status）
        DeviceOffline,        // 设备 offline
        PendingExists,        // 同设备已有 pending 命令
        DeviceIdInvalid,      // DATA_SCHEMA §1 格式不符
        IntervalOutOfRange,   // 2000–3600000 之外（MQTT §8）
        PublisherMissing      // 发布器缺失（装配错误，防御）
    };
    static QString sendCheckText(SendCheck check); // 禁用原因文案

    // 当前可发送判定（页面据此禁用按钮/设置 tooltip）。
    SendCheck checkSendable(const QString& deviceId, int intervalMs) const;

    struct SendOutcome {
        bool ok = false;
        CommandUiRecord record;
        SendCheck failure = SendCheck::Ok;
    };
    // 发送 set_sampling_interval：前置校验 → 生成 command_id（32 位十六进制，
    // DATA_SCHEMA §1）→ 登记 pending → publish（异步；基础设施校验失败/超限经
    // errorOccurred 上报，见 XR-T04-T03-001 F4）。
    SendOutcome sendSamplingInterval(const QString& deviceId, int intervalMs);

    // MqttService::commandResponseReceived 接收槽（AppContext 接线；测试直调）。
    void onResponse(const CommandResponse& response);

    // ---- 查询 ----
    bool hasPending(const QString& deviceId) const;
    const CommandUiRecord* record(const QString& commandId) const;
    // 全部会话内记录（key = commandId；命令页表格/当前卡数据源）。
    const QHash<QString, CommandUiRecord>& records() const { return m_records; }

    // 历史查询结果登记：登记已知终态（迟到检测覆盖"重启前的命令"）；
    // pending 行忽略（启动恢复 timeoutAllPending 已把它们置 timeout）。
    void applyHistory(const QList<CommandHistoryRow>& rows);

    // 清空会话跟踪（历史重查时调用；fromHistory 记录重建，本会话 pending 保留）。
    void resetHistoryRecords();

signals:
    // 任一命令状态更新（终态迁移/迟到标记）。
    void commandUpdated(const QString& commandId);
    // 迟到响应提示（终态保持不变；页面弹出提示/行内标注）。
    void lateResponse(const QString& commandId, const QString& heldStatus,
                      const QString& lateResult, const QString& lateMessage);

private:
    static QString newCommandId(); // 32 位十六进制（同 infrastructure 生成规则）
    static void applyResponse(CommandUiRecord& record, const CommandResponse& resp,
                              qint64 completedAtUtcMs);

    ICommandPublisher* m_publisher;
    QHash<QString, CommandUiRecord> m_records; // key = commandId
};

} // namespace sio

#endif // SIO_BUSINESS_COMMANDSERVICE_H
