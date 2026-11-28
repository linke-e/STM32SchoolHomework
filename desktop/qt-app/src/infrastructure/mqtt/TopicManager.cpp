// TopicManager.cpp — 见头文件。
#include "infrastructure/mqtt/TopicManager.h"

#include "infrastructure/protocol/MessageValidator.h"
#include "infrastructure/protocol/Registries.h"

namespace sio {

QString TopicManager::deviceTopic(const QString& deviceId, const QString& leaf)
{
    if (!registry::isValidId(deviceId))
        return QString();
    return QStringLiteral("%1%2/%3")
        .arg(QLatin1String(registry::kTopicRootPrefix), deviceId, leaf);
}

bool TopicManager::parse(const QString& topic, ParsedTopic* out)
{
    const QString prefix = QLatin1String(registry::kTopicRootPrefix);
    if (!topic.startsWith(prefix))
        return false;
    const QString rest = topic.mid(prefix.size());
    const qsizetype slash = rest.indexOf(u'/');
    if (slash <= 0 || slash == rest.size() - 1
        || rest.indexOf(u'/', slash + 1) != -1)
        return false;
    const QString dev = rest.left(slash);
    const QString leaf = rest.mid(slash + 1);
    if (!registry::isValidId(dev))
        return false;
    MsgType t;
    if (!msgTypeFromName(leaf, &t))
        return false;
    if (out) {
        out->deviceId = dev;
        out->leaf = leaf;
    }
    return true;
}

QList<QString> TopicManager::subscriptionFilters()
{
    const QString prefix = QLatin1String(registry::kTopicRootPrefix);
    return {
        prefix + QStringLiteral("+/telemetry"),
        prefix + QStringLiteral("+/status"),
        prefix + QStringLiteral("+/event"),
        prefix + QStringLiteral("+/response"),
    };
}

} // namespace sio
