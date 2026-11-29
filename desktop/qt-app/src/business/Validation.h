// Validation.h — 业务层提交前校验（任务书「实现的接口」：ID/命令经
// DATA_SCHEMA §1 格式校验后再提交；MQTT §8 参数区间）。
//
// 契约依据：
//   - ID 正则 ^[a-z0-9_][a-z0-9_-]{0,31}$，**精确整串匹配**（不允许首尾空白/
//     换行；DATA_SCHEMA v1.2.1 §1——行尾锚点陷阱由 QRegularExpression::
//     anchoredPattern + \z 语义规避：本工程改用逐字符判定，语义等价且无正则
//     引擎歧义）。
//   - set_sampling_interval 参数恰为 {interval_ms}，2000–3600000（MQTT §8）。
// 校验失败在 UI/业务层就地拒绝，不发 publishCommand（infrastructure 的
// buildCommandEnvelope 二次校验是最后防线）。
#ifndef SIO_BUSINESS_VALIDATION_H
#define SIO_BUSINESS_VALIDATION_H

#include <QString>
#include <QtGlobal>

namespace sio {

class Validation {
public:
    // DATA_SCHEMA §1 ID 格式：ASCII 小写字母/数字/下划线/连字符，1–32 字符，
    // 首字符为字母/数字/下划线；整串精确匹配（适用 device_id/sensor_id/
    // command_id）。
    static bool isValidId(const QString& id);

    // set_sampling_interval 参数区间（MQTT §8，含端点）。
    static bool isValidSamplingInterval(int intervalMs);

    // 呈现用数值/时间格式化（单位恒显示；无效 QDateTime → "未同步"）。
    static QString formatMetricValue(double value, int decimals,
                                     const QString& unit);
    static QString formatUtcMs(qint64 utcMs);            // yyyy-MM-dd HH:mm:ss.zzz
    static QString formatUtcMsOrUnset(qint64 utcMs, const QString& unsetText);
    static QString formatElapsedMs(qint64 ms);
};

} // namespace sio

#endif // SIO_BUSINESS_VALIDATION_H
