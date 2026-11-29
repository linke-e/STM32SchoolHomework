// Validation.cpp — 见头文件。
#include "business/Validation.h"

#include "business/MetricCatalog.h" // kSamplingIntervalMin/MaxMs（MQTT §8 冻结区间）

#include <QDateTime>
#include <QTimeZone>

namespace sio {

bool Validation::isValidId(const QString& id)
{
    const int n = id.size();
    if (n < 1 || n > 32)
        return false;
    for (int i = 0; i < n; ++i) {
        const QChar c = id.at(i);
        const bool alnumLower =
            (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
            || (c >= QLatin1Char('0') && c <= QLatin1Char('9'));
        const bool extra = c == QLatin1Char('_') || c == QLatin1Char('-');
        if (i == 0) {
            // 首字符：字母/数字/下划线（不含连字符）
            if (!(alnumLower || c == QLatin1Char('_')))
                return false;
        } else if (!(alnumLower || extra)) {
            return false;
        }
    }
    return true;
}

bool Validation::isValidSamplingInterval(int intervalMs)
{
    return intervalMs >= kSamplingIntervalMinMs
           && intervalMs <= kSamplingIntervalMaxMs;
}

QString Validation::formatMetricValue(double value, int decimals,
                                      const QString& unit)
{
    QString s = QString::number(value, 'f', decimals);
    if (!unit.isEmpty())
        s += QLatin1Char(' ') + unit;
    return s;
}

QString Validation::formatUtcMs(qint64 utcMs)
{
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(utcMs, QTimeZone::utc());
    return dt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
}

QString Validation::formatUtcMsOrUnset(qint64 utcMs, const QString& unsetText)
{
    if (utcMs <= 0)
        return unsetText.isEmpty() ? QStringLiteral("—") : unsetText;
    return formatUtcMs(utcMs);
}

QString Validation::formatElapsedMs(qint64 ms)
{
    if (ms < 0)
        ms = 0;
    const qint64 secs = ms / 1000;
    if (secs < 60)
        return QStringLiteral("%1.%2 s")
            .arg(secs)
            .arg((ms % 1000) / 100, 1, 10, QLatin1Char('0'));
    const qint64 mins = secs / 60;
    if (mins < 60)
        return QStringLiteral("%1:%2 min")
            .arg(mins, 2, 10, QLatin1Char('0'))
            .arg(secs % 60, 2, 10, QLatin1Char('0'));
    const qint64 hours = mins / 60;
    return QStringLiteral("%1:%2:%3 h")
        .arg(hours)
        .arg(mins % 60, 2, 10, QLatin1Char('0'))
        .arg(secs % 60, 2, 10, QLatin1Char('0'));
}

} // namespace sio
