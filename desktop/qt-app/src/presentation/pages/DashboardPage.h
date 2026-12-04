// DashboardPage.h — 仪表盘页：温度/湿度/光照/更新时间/设备状态 + 实时曲线。
//
// 呈现契约落点：
//   - 数值卡片恒带单位；无效样本显示"无效"（非 0），0 值显示"0 单位"；
//   - 设备时间未同步（无效 QDateTime）显示"未同步"；
//   - 曲线：TelemetryMonitor 有界序列（≤600 点）。
#ifndef SIO_PRESENTATION_DASHBOARDPAGE_H
#define SIO_PRESENTATION_DASHBOARDPAGE_H

#include "business/PageServices.h"

#include <QComboBox>
#include <QFrame>
#include <QHash>
#include <QLabel>
#include <QTableWidget>
#include <QWidget>

namespace sio {


class LineChartWidget;
namespace ui {
class OverlayLabel;
} // namespace ui

class DashboardPage : public QWidget {
    Q_OBJECT
public:
    explicit DashboardPage(const PageServices& svc, QWidget* parent = nullptr);

private:
    struct MetricCardWidgets {
        QFrame* frame = nullptr;
        QLabel* value = nullptr;
        QLabel* sub = nullptr;
    };

    void buildUi();
    void rebuildDeviceList();
    QString selectedDevice() const;
    void refreshAll();
    void refreshBanner();
    void refreshCards();
    void refreshCurves();
    void refreshStrip();

    // 解析指标 → 呈现语义（返回 sensorId 与呈现类别）。
    enum class MetricView { Valid, InvalidRejected, SensorError, NoData };
    struct MetricDisplay {
        MetricView view = MetricView::NoData;
        QString sensorId;
        double value = 0.0;
        QString unit;
        QDateTime receivedAtUtc;
        QDateTime deviceTimestampUtc;
        int rejectedCount = 0;
        int errorCode = 0;
        QString errorMessage;
        QString sensorStatus;
    };
    MetricDisplay metricDisplay(const QString& deviceId,
                                const QString& metricKey) const;

    // CR-T03-3 修复：值成员（原 const PageServices& 绑定 MainWindow::buildUi()
    // 的栈局部变量 → buildUi 返回后悬垂，首次 summariesChanged 即崩溃）。
    // PageServices 可拷贝（引用 + std::function 重新绑定同目标），副本
    // 生命周期与页面一致。
    const PageServices m_svc;
    QComboBox* m_deviceCombo = nullptr;
    QLabel* m_banner = nullptr;

    QHash<QString, MetricCardWidgets> m_cards;   // key = metricKey
    QLabel* m_stateValue = nullptr;              // 设备状态卡
    QLabel* m_stateSub = nullptr;
    QLabel* m_updateValue = nullptr;             // 更新时间卡
    QLabel* m_updateSub = nullptr;

    QHash<QString, LineChartWidget*> m_curves;   // key = metricKey
    QTableWidget* m_strip = nullptr;             // 传感器健康条
    ui::OverlayLabel* m_overlay = nullptr;
};

} // namespace sio

#endif // SIO_PRESENTATION_DASHBOARDPAGE_H
