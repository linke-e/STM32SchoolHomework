// Registries.cpp — 冻结注册表镜像的实现。依据见 Registries.h。
#include "infrastructure/protocol/Registries.h"

#include <QRegularExpression>

namespace sio {
namespace registry {

namespace {
// ID：^[a-z0-9_][a-z0-9_-]{0,31}$（DATA_SCHEMA §1；精确整串匹配）
const QRegularExpression& idRegex()
{
    static const QRegularExpression re(
        QStringLiteral("^[a-z0-9_][a-z0-9_-]{0,31}$"));
    return re;
}
// message_id：^[A-Za-z0-9_-]{1,64}$（DATA_SCHEMA §1）
const QRegularExpression& messageIdRegex()
{
    static const QRegularExpression re(
        QStringLiteral("^[A-Za-z0-9_-]{1,64}$"));
    return re;
}
// schema_version：^[0-9]+\.[0-9]+$（DATA_SCHEMA §6）
const QRegularExpression& schemaVersionRegex()
{
    static const QRegularExpression re(
        QStringLiteral("^[0-9]+\\.[0-9]+$"));
    return re;
}

// 精确整串匹配：`$` 在 Qt/PCRE 中会放行单个尾随换行（判据缺陷 OD-1 的根源），
// 因此除锚点外还必须比较捕获终点与输入长度。
bool fullMatch(const QString& s, const QRegularExpression& re)
{
    const QRegularExpressionMatch m = re.match(s);
    return m.hasMatch() && m.capturedStart(0) == 0 && m.capturedEnd(0) == s.size();
}
} // namespace

bool isValidId(const QString& id)
{
    return fullMatch(id, idRegex());
}

bool isValidMessageId(const QString& id)
{
    return fullMatch(id, messageIdRegex());
}

bool isSchemaVersionFormat(const QString& v)
{
    return fullMatch(v, schemaVersionRegex());
}

bool isCompatibleSchemaVersion(const QString& v)
{
    if (!isSchemaVersionFormat(v))
        return false;
    const int dot = v.indexOf(u'.');
    const QString major = v.left(dot);
    // 主版本号按字符串精确比较："01" ≠ "1"（ADR-0005 J6 追认为裁决）。
    return major == QLatin1String(kSchemaVersionMajor);
}

const MetricSpec* findMetric(const QString& key)
{
    for (const MetricSpec& m : kMetrics) {
        if (key == QLatin1String(m.key))
            return &m;
    }
    return nullptr;
}

bool metricOutOfRange(const QString& key, double v)
{
    const MetricSpec* m = findMetric(key);
    if (!m)
        return false; // 未注册 metric 无范围判定（接收方忽略并告警）
    return v < m->min || v > m->max;
}

bool isSensorStatus(const QString& s)
{
    return s == QLatin1String(kSensorStatusOk)
        || s == QLatin1String(kSensorStatusError)
        || s == QLatin1String(kSensorStatusUnavailable);
}

bool isKnownSensorType(const QString& t)
{
    return t == QLatin1String(kSensorTypeDht22) || t == QLatin1String(kSensorTypeBh1750);
}

const EventSpec* findEvent(const QString& type)
{
    for (const EventSpec& e : kEventTypes) {
        if (type == QLatin1String(e.type))
            return &e;
    }
    return nullptr;
}

const CommandSpec* findCommand(const QString& name)
{
    for (const CommandSpec& c : kCommands) {
        if (name == QLatin1String(c.name))
            return &c;
    }
    return nullptr;
}

QString checkCommandParameters(const CommandSpec& spec, const QVariantMap& params,
                               QString* outOfRangeName)
{
    if (outOfRangeName)
        outOfRangeName->clear();

    if (spec.hasInterval) {
        // 恰为 {interval_ms}：多、少键均违规（1002）；值须为 JSON 整数字面量语义
        // （调用方用严格解析保证 Int），范围 2000–3600000（1003）。
        if (params.size() != 1)
            return QStringLiteral("parameters 键集必须恰为 {interval_ms}");
        if (!params.contains(QLatin1String("interval_ms")))
            return QStringLiteral("parameters 缺少 interval_ms");
        const QVariant v = params.value(QLatin1String("interval_ms"));
        const int tid = v.typeId();
        if (tid != QMetaType::LongLong && tid != QMetaType::Int
            && tid != QMetaType::UInt && tid != QMetaType::ULongLong) {
            // 注意：QString("5000") 可隐式 toLongLong，必须按 typeId 拒绝。
            return QStringLiteral("interval_ms 类型错误（须为 JSON 整数）");
        }
        const qlonglong iv = v.toLongLong();
        if (iv < spec.intervalMin || iv > spec.intervalMax) {
            if (outOfRangeName)
                *outOfRangeName = QStringLiteral("interval_ms");
            return QStringLiteral("interval_ms 越界 [2000, 3600000]（含端点）");
        }
        return {};
    }
    // 无参命令：恰为 {}（携带参数同样 1002）
    if (!params.isEmpty())
        return QStringLiteral("无参命令不得携带参数");
    return {};
}

bool isValidResult(const QString& r)
{
    return r == QLatin1String("success") || r == QLatin1String("rejected")
        || r == QLatin1String("error") || r == QLatin1String("timeout");
}

bool resultCodeConsistent(const QString& result, qint64 errorCode, QString* outViolation)
{
    if (outViolation)
        outViolation->clear();

    auto bad = [&](const QString& why) {
        if (outViolation)
            *outViolation = why;
        return false;
    };

    if (result == QLatin1String("success"))
        return errorCode == 0
            ? true
            : bad(QStringLiteral("success 时 error_code 必须为 0"));
    if (result == QLatin1String("rejected"))
        return (errorCode >= 1001 && errorCode <= 1004)
            ? true
            : bad(QStringLiteral("rejected 时 error_code 必须为 1001–1004"));
    if (result == QLatin1String("error"))
        return errorCode == 1005
            ? true
            : bad(QStringLiteral("error 时 error_code 必须为 1005"));
    if (result == QLatin1String("timeout"))
        return errorCode == 1006
            ? true
            : bad(QStringLiteral("timeout 时 error_code 必须为 1006"));
    return bad(QStringLiteral("未知 result 值"));
}

bool isPrintableAscii(const QString& s)
{
    for (const QChar c : s) {
        if (c.unicode() < 0x20 || c.unicode() > 0x7E)
            return false;
    }
    return true;
}

bool isShortPrintableAscii(const QString& s, int maxLen)
{
    return !s.isEmpty() && s.size() <= maxLen && isPrintableAscii(s);
}

} // namespace registry
} // namespace sio
