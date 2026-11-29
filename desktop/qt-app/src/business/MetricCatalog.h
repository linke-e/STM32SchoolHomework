// MetricCatalog.h — 呈现层指标目录（DATA_SCHEMA v1.2.1 §2 注册表的 UI 派生视图）。
//
// 注意（数据来源）：注册表本体是 Agent 00 的协议冻结数据；本类**复制**其三个
// 已注册指标为呈现常量（键/单位/精度/标签/期望指标-传感器类型映射），用于：
//   - Dashboard 指标卡片与历史页指标下拉的静态目录；
//   - "期望指标集"推导：status=ok 且期望指标缺失 + rejectedMetricCount>0
//     → 呈现"无效"（而非 0）——O5 重点项之二（REC-T04-O5-001 §1）。
// 注册表新增指标必须经 ADR（DATA_SCHEMA §2 冻结）→ 本表同步走同一 ADR，
// 不存在静默漂移面。infrastructure 内部注册表（Registries.h）非公共 API，
// 业务/呈现层不得直接引用（API_USAGE §2 边界）。
#ifndef SIO_BUSINESS_METRICCATALOG_H
#define SIO_BUSINESS_METRICCATALOG_H

#include <QList>
#include <QString>
#include <QtGlobal>

namespace sio {

// 单个已注册指标的呈现元数据（字段语义 = DATA_SCHEMA §2 列）。
struct MetricSpec {
    QString key;        // metric key（注册表键）
    QString unit;       // 单位（恒显示；UI 边界冻结）
    QString label;      // 中文标签
    int decimals = 1;   // 数值精度（注册表"数值精度"列）
    double minValue = 0.0; // 有效范围下限（含端点；仅展示/区间提示用——判定在解析层）
    double maxValue = 0.0;
};

// 命令白名单参数约束（MQTT_PROTOCOL v1.2 §8，冻结）：
inline constexpr int kSamplingIntervalMinMs = 2000;
inline constexpr int kSamplingIntervalMaxMs = 3600000;
inline constexpr int kSamplingIntervalDefaultMs = 5000;

class MetricCatalog {
public:
    // 全部已注册指标（注册表序：DHT22 两项 + BH1750 一项）。
    static const QList<MetricSpec>& all();

    // 按 key 查找；未注册返回 nullptr（呈现层对未注册键不构造卡片）。
    static const MetricSpec* find(const QString& metricKey);

    // 传感器类型 → 期望指标键集（DHT22 → temperature_c/humidity_rh；
    // BH1750 → illuminance_lux；未知类型 → 空集，UI 按未知类型展示）。
    // 返回键序 = 注册表序。
    static QList<QString> expectedMetricKeys(const QString& sensorType);

    // 传感器类型中文标签（未知类型原样返回 + "（未知类型）"由调用方拼接）。
    static QString sensorTypeLabel(const QString& sensorType);

    // DATA_SCHEMA §5 错误码 → 简短中文（呈现辅助；协议语义以注册表为准）。
    static QString errorCodeLabel(int code);
};

} // namespace sio

#endif // SIO_BUSINESS_METRICCATALOG_H
