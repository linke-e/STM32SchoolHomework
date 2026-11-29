// AppError.h — 统一错误类型（INTERFACE_CONTRACTS.md v1.2.1「错误语义」）
//
// 头文件状态：[FROZEN]（ADR-0005 J4，2026-11-28）——结构、签名、枚举已冻结，变更必须经 ADR。
// 结构约束（FROZEN 部分）：
//   错误至少包含稳定 error code（DATA_SCHEMA §5 注册表）、人类可读 message、
//   subsystem、是否可重试；不得只返回 bool 丢失诊断信息。
//
// code 分配（DATA_SCHEMA §5，命名空间一致）：
//   - 已注册：0=ok、1001–1006（命令/协议层）、4002=mqtt_disconnected、
//             5001=db_open_failed、5002=db_write_failed。
//   - 5003/5004/5005 已经 ADR-0005 J3 正式注册（DATA_SCHEMA.md v1.2.1 §5）：
//       5003 = config_invalid        （本地配置非法/缺失必填项）
//       5004 = mqtt_publish_failed   （本地发布拒绝/未入队，非 Broker 断链）
//       5005 = migration_failed      （迁移失败；对外上报仍按 DATABASE_SCHEMA §6 记 db_write_failed/5002）
#ifndef SIO_COMMON_APPERROR_H
#define SIO_COMMON_APPERROR_H

#include <QMetaType>
#include <QString>
#include <QtGlobal>

#include <optional>

namespace sio {

// DATA_SCHEMA §5 注册表中的稳定错误码（本工程实际使用项）。
enum class ErrorCode : int {
    Ok = 0,
    UnknownCommand = 1001,          // 命令不在白名单
    InvalidParameters = 1002,       // 参数缺失、类型错误或键集不符
    ParameterOutOfRange = 1003,     // 参数越界
    DeviceIdMismatch = 1004,        // command 的 device_id ≠ 网关自身（仅 ESP 生成）
    CommandExecutionFailed = 1005,  // 命令执行失败/超过执行时限
    CommandTimeout = 1006,          // STM32 无响应（ESP 生成 / Qt 本地超时同码呈现）
    MqttDisconnected = 4002,        // Broker 连接断开
    DbOpenFailed = 5001,            // 数据库打开失败
    DbWriteFailed = 5002,           // 数据库写入失败
    ConfigInvalid = 5003,           // config_invalid：本地配置非法/缺失必填项
    MqttPublishFailed = 5004,       // mqtt_publish_failed：本地发布拒绝/未入队（非 Broker 断链）
    MigrationFailed = 5005,         // migration_failed：迁移失败（对外事件仍记 5002）
};

// 统一错误对象：值类型，可跨线程传递（queued signal）。
class AppError {
public:
    AppError() = default;
    AppError(ErrorCode code, QString message, QString subsystem, bool retryable,
             QString detail = QString())
        : m_code(static_cast<int>(code))
        , m_message(std::move(message))
        , m_subsystem(std::move(subsystem))
        , m_retryable(retryable)
        , m_detail(std::move(detail))
    {}

    // 便捷构造：code 为 int（允许携带未经 enum 收录的注册表/未注册码）。
    static AppError make(int code, QString message, QString subsystem,
                         bool retryable, QString detail = QString())
    {
        AppError e;
        e.m_code = code;
        e.m_message = std::move(message);
        e.m_subsystem = std::move(subsystem);
        e.m_retryable = retryable;
        e.m_detail = std::move(detail);
        return e;
    }

    static AppError ok() { return AppError(); }

    bool isNull() const { return m_code == 0; }

    int code() const { return m_code; }
    const QString& message() const { return m_message; }
    const QString& subsystem() const { return m_subsystem; }
    bool retryable() const { return m_retryable; }
    // 附加诊断（驱动原始错误文本、发生位置等），可空。
    const QString& detail() const { return m_detail; }

    void setDetail(QString d) { m_detail = std::move(d); }

    // 单行人类可读形式（日志用；不含密码等敏感字段——调用方保证 message 本身无凭据）。
    QString toString() const
    {
        QString s = QStringLiteral("[code=%1] %2 (subsystem=%3, retryable=%4)")
                        .arg(m_code)
                        .arg(m_message, m_subsystem)
                        .arg(m_retryable ? QStringLiteral("yes")
                                         : QStringLiteral("no"));
        if (!m_detail.isEmpty())
            s += QStringLiteral(" | detail: ") + m_detail;
        return s;
    }

private:
    int m_code = 0;              // DATA_SCHEMA §5；0 = 无错误（成功）
    QString m_message;           // 人类可读说明
    QString m_subsystem;         // 如 "infra.db" / "infra.mqtt" / "infra.config"
    bool m_retryable = false;    // 是否可重试
    QString m_detail;            // 可选诊断细节
};

} // namespace sio

Q_DECLARE_METATYPE(sio::AppError) // queued signal 跨线程传值（配合 qRegisterMetaType）

#endif // SIO_COMMON_APPERROR_H
