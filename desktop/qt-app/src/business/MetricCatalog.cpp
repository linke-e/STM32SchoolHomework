// MetricCatalog.cpp — 见头文件（DATA_SCHEMA §2 / MQTT §8 / DATA_SCHEMA §5 派生）。
#include "business/MetricCatalog.h"

namespace sio {

const QList<MetricSpec>& MetricCatalog::all()
{
    // 注册表序（DATA_SCHEMA §2）：DHT22.temperature_c → DHT22.humidity_rh
    // → BH1750.illuminance_lux；范围含端点。
    static const QList<MetricSpec> kCatalog = {
        { QStringLiteral("temperature_c"), QStringLiteral("°C"),
          QStringLiteral("温度"), 1, -40.0, 80.0 },
        { QStringLiteral("humidity_rh"), QStringLiteral("%RH"),
          QStringLiteral("湿度"), 1, 0.0, 100.0 },
        { QStringLiteral("illuminance_lux"), QStringLiteral("lx"),
          QStringLiteral("光照"), 1, 0.0, 54612.5 },
    };
    return kCatalog;
}

const MetricSpec* MetricCatalog::find(const QString& metricKey)
{
    for (const MetricSpec& spec : all()) {
        if (spec.key == metricKey)
            return &spec;
    }
    return nullptr;
}

QList<QString> MetricCatalog::expectedMetricKeys(const QString& sensorType)
{
    QList<QString> keys;
    if (sensorType == QLatin1String("DHT22")) {
        keys << QStringLiteral("temperature_c") << QStringLiteral("humidity_rh");
    } else if (sensorType == QLatin1String("BH1750")) {
        keys << QStringLiteral("illuminance_lux");
    }
    return keys; // 未知类型 → 空集（UI 按"未知类型"展示，不构造期望卡片）
}

QString MetricCatalog::sensorTypeLabel(const QString& sensorType)
{
    if (sensorType == QLatin1String("DHT22"))
        return QStringLiteral("DHT22 温湿度");
    if (sensorType == QLatin1String("BH1750"))
        return QStringLiteral("BH1750 光照");
    return sensorType.isEmpty() ? QStringLiteral("未知类型")
                                : sensorType + QStringLiteral("（未知类型）");
}

QString MetricCatalog::errorCodeLabel(int code)
{
    // DATA_SCHEMA §5 V1.0 码表的呈现短文案（完整语义以注册表为准）。
    switch (code) {
    case 0: return QStringLiteral("ok");
    case 1001: return QStringLiteral("命令不在白名单");
    case 1002: return QStringLiteral("参数缺失/类型错误/键集不符");
    case 1003: return QStringLiteral("参数越界");
    case 1004: return QStringLiteral("device_id 不匹配");
    case 1005: return QStringLiteral("命令执行失败/超时");
    case 1006: return QStringLiteral("命令超时（无响应）");
    case 2001: return QStringLiteral("传感器读取失败");
    case 2002: return QStringLiteral("读数超出有效范围");
    case 2003: return QStringLiteral("传感器未配置/未接入");
    case 3001: return QStringLiteral("UART CRC 校验失败");
    case 3002: return QStringLiteral("帧长非法");
    case 3003: return QStringLiteral("接收缓冲区溢出");
    case 4001: return QStringLiteral("Wi-Fi 断开");
    case 4002: return QStringLiteral("MQTT 连接断开");
    case 5001: return QStringLiteral("数据库打开失败");
    case 5002: return QStringLiteral("数据库写入失败");
    case 5003: return QStringLiteral("本地配置非法");
    case 5004: return QStringLiteral("MQTT 发布被拒绝");
    case 5005: return QStringLiteral("迁移失败");
    default: return QStringLiteral("未注册错误码");
    }
}

} // namespace sio
