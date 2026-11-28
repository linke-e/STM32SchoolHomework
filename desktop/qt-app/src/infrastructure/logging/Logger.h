// Logger.h — 分级日志（基础设施交付物 Scope 10：配置管理、分级日志）。
//
// 特性：
//   - 级别：trace/debug/info/warning/error（可配置阈值）；
//   - 双输出：stderr 控制台 + 文件（大小轮转：qt-app.log → qt-app.log.1 …）；
//   - 线程安全（互斥锁），时间戳为 UTC 毫秒，含线程 id；
//   - 不记录任何明文凭据——配置加载方对密码字段做掩码（maskSecret）。
//
// 线程约束：可从任意线程调用（内部加锁）；文件写入不抛异常、失败仅回退控制台。
#ifndef SIO_INFRA_LOGGING_LOGGER_H
#define SIO_INFRA_LOGGING_LOGGER_H

#include <QString>
#include <QtGlobal>

namespace sio {

enum class LogLevel { Trace = 0, Debug = 1, Info = 2, Warning = 3, Error = 4 };

const char* logLevelName(LogLevel l);
bool logLevelFromName(const QString& name, LogLevel* out);

class Logger {
public:
    struct Options {
        LogLevel level = LogLevel::Info;
        QString filePath;              // 空 = 仅控制台
        qint64 maxSizeBytes = 5 * 1024 * 1024;
        int backups = 5;
        bool console = true;
    };

    static Logger& instance();

    // 初始化（可重复调用；重复调用仅更新级别阈值）。
    void init(const Options& options);
    bool enabled(LogLevel l) const;
    void log(LogLevel l, const QString& subsystem, const QString& message);

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

private:
    Logger() = default;
    void rotateLocked();

    struct Impl;
    Impl* m = nullptr;
};

// 绑定 subsystem 的便捷日志器。
class SubLogger {
public:
    explicit SubLogger(QString subsystem) : m_subsystem(std::move(subsystem)) {}
    void trace(const QString& msg) const { Logger::instance().log(LogLevel::Trace, m_subsystem, msg); }
    void debug(const QString& msg) const { Logger::instance().log(LogLevel::Debug, m_subsystem, msg); }
    void info(const QString& msg) const { Logger::instance().log(LogLevel::Info, m_subsystem, msg); }
    void warn(const QString& msg) const { Logger::instance().log(LogLevel::Warning, m_subsystem, msg); }
    void error(const QString& msg) const { Logger::instance().log(LogLevel::Error, m_subsystem, msg); }

private:
    QString m_subsystem;
};

// 基础设施共用日志器（subsystem 前缀由调用方写入 message 或细分）。
extern SubLogger INFRA_LOG;

// 凭据掩码：空与占位输出 "<unset>"，其余输出长度 + 首字符。
QString maskSecret(const QString& secret);

} // namespace sio

#endif // SIO_INFRA_LOGGING_LOGGER_H
