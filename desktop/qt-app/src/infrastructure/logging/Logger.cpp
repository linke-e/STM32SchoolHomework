// Logger.cpp — 日志实现（依据见头文件）。
#include "infrastructure/logging/Logger.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QThread>

#include <cstdio>

namespace sio {

namespace {
const char* levelTag(LogLevel l)
{
    switch (l) {
    case LogLevel::Trace: return "TRACE";
    case LogLevel::Debug: return "DEBUG";
    case LogLevel::Info: return "INFO ";
    case LogLevel::Warning: return "WARN ";
    case LogLevel::Error: return "ERROR";
    }
    return "?";
}
} // namespace

const char* logLevelName(LogLevel l)
{
    switch (l) {
    case LogLevel::Trace: return "trace";
    case LogLevel::Debug: return "debug";
    case LogLevel::Info: return "info";
    case LogLevel::Warning: return "warning";
    case LogLevel::Error: return "error";
    }
    return "?";
}

bool logLevelFromName(const QString& name, LogLevel* out)
{
    struct { const char* n; LogLevel l; } table[] = {
        { "trace", LogLevel::Trace }, { "debug", LogLevel::Debug },
        { "info", LogLevel::Info },   { "warning", LogLevel::Warning },
        { "warn", LogLevel::Warning },{ "error", LogLevel::Error },
    };
    for (const auto& e : table) {
        if (name.compare(QLatin1String(e.n), Qt::CaseInsensitive) == 0) {
            if (out)
                *out = e.l;
            return true;
        }
    }
    return false;
}

struct Logger::Impl {
    QMutex mutex;
    Options opt;
    QFile file;
};

Logger& Logger::instance()
{
    static Logger g;
    return g;
}

void Logger::init(const Options& options)
{
    if (!m)
        m = new Impl;
    QMutexLocker lock(&m->mutex);
    m->opt.level = options.level;
    m->opt.console = options.console;
    m->opt.maxSizeBytes = qMax<qint64>(64 * 1024, options.maxSizeBytes);
    m->opt.backups = qBound(1, options.backups, 50);
    if (options.filePath != m->opt.filePath) {
        if (m->file.isOpen())
            m->file.close();
        m->opt.filePath = options.filePath;
        if (!m->opt.filePath.isEmpty()) {
            QDir().mkpath(QFileInfo(m->opt.filePath).absolutePath());
            m->file.setFileName(m->opt.filePath);
            // 打开失败时保持仅控制台输出（log() 内 isOpen 守卫会跳过写文件）
            (void)m->file.open(QIODevice::WriteOnly | QIODevice::Append
                               | QIODevice::Text);
        }
    }
}

bool Logger::enabled(LogLevel l) const
{
    if (!m)
        return l >= LogLevel::Info;
    QMutexLocker lock(&m->mutex);
    return l >= m->opt.level;
}

void Logger::rotateLocked()
{
    // qt-app.log.N-1 → .N … qt-app.log.0 → .1；当前文件重新打开（截断）。
    m->file.close();
    const QString base = m->opt.filePath;
    for (int i = m->opt.backups - 1; i >= 1; --i) {
        QFile::remove(QStringLiteral("%1.%2").arg(base).arg(i + 1));
        QFile::rename(QStringLiteral("%1.%2").arg(base).arg(i),
                      QStringLiteral("%1.%2").arg(base).arg(i + 1));
    }
    QFile::remove(base + QStringLiteral(".1"));
    QFile::rename(base, base + QStringLiteral(".1"));
    m->file.setFileName(base);
    (void)m->file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
}

void Logger::log(LogLevel l, const QString& subsystem, const QString& message)
{
    if (!enabled(l))
        return;
    if (!m)
        m = new Impl;
    const QString line = QStringLiteral("%1Z %2 [%3] %4: %5\n")
                             .arg(QDateTime::currentDateTimeUtc()
                                      .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz")),
                                  QLatin1String(levelTag(l)),
                                  QString::number(quintptr(QThread::currentThreadId()), 16),
                                  subsystem,
                                  message);
    QMutexLocker lock(&m->mutex);
    if (m->opt.console) {
        std::fprintf(stderr, "%s", qPrintable(line));
        std::fflush(stderr);
    }
    if (!m->opt.filePath.isEmpty()) {
        if (!m->file.isOpen()) {
            m->file.setFileName(m->opt.filePath);
            (void)m->file.open(QIODevice::WriteOnly | QIODevice::Append
                               | QIODevice::Text);
        }
        if (m->file.isOpen()) {
            if (m->file.size() > m->opt.maxSizeBytes) {
                rotateLocked();
            }
            if (m->file.isOpen())
                m->file.write(line.toUtf8());
        }
    }
}

QString maskSecret(const QString& secret)
{
    if (secret.isEmpty())
        return QStringLiteral("<unset>");
    return QStringLiteral("%1***(%2 chars)").arg(secret.front()).arg(secret.size());
}

SubLogger INFRA_LOG(QStringLiteral("infra"));

} // namespace sio
