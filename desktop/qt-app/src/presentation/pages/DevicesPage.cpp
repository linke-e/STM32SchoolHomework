// DevicesPage.cpp — 见头文件。
#include "presentation/pages/DevicesPage.h"

#include "business/PageServices.h"
#include "business/DeviceRegistry.h"
#include "business/HistoryService.h"
#include "business/Validation.h"
#include "presentation/widgets/PageFeedback.h"
#include "presentation/theme/Theme.h"

#include <QDateTime>
#include <QHeaderView>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace sio {

DevicesPage::DevicesPage(const PageServices& svc, QWidget* parent)
    : QWidget(parent)
    , m_svc(svc)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);

    auto* topRow = new QHBoxLayout();
    auto* title = new QLabel(QStringLiteral("设备目录（DB 基线 ⊕ 实时状态合并）"), this);
    title->setObjectName(QStringLiteral("pageTitle"));
    m_refreshButton = new QPushButton(QStringLiteral("刷新"), this);
    connect(m_refreshButton, &QPushButton::clicked, this,
            [this]() { m_requestSeq = m_svc.history.requestDevices(); });
    topRow->addWidget(title);
    topRow->addStretch(1);
    topRow->addWidget(m_refreshButton);
    layout->addLayout(topRow);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(7);
    m_table->setHorizontalHeaderLabels(QStringList()
                                       << QStringLiteral("device_id")
                                       << QStringLiteral("状态")
                                       << QStringLiteral("固件版本")
                                       << QStringLiteral("RSSI")
                                       << QStringLiteral("最近上报（last_seen）")
                                       << QStringLiteral("传感器数")
                                       << QStringLiteral("创建时间"));
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setMinimumHeight(180);
    theme::styleTable(m_table);
    connect(m_table, &QTableWidget::currentCellChanged, this,
            [this](int row, int, int, int) {
                if (row < 0) {
                    m_selectedDevice.clear();
                    return;
                }
                m_selectedDevice =
                    m_table->item(row, 0)->text();
                m_sensorSeq = m_svc.history.requestSensors(m_selectedDevice);
            });
    layout->addWidget(m_table, 2);

    auto* sensorTitle = new QLabel(QStringLiteral("传感器明细"), this);
    layout->addWidget(sensorTitle);
    m_sensorTable = new QTableWidget(this);
    m_sensorTable->setColumnCount(4);
    m_sensorTable->setHorizontalHeaderLabels(QStringList()
                                             << QStringLiteral("sensor_id")
                                             << QStringLiteral("sensor_type")
                                             << QStringLiteral("display_name")
                                             << QStringLiteral("enabled"));
    m_sensorTable->horizontalHeader()->setStretchLastSection(true);
    m_sensorTable->verticalHeader()->setVisible(false);
    m_sensorTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    theme::styleTable(m_sensorTable);
    layout->addWidget(m_sensorTable, 1);

    m_overlay = new ui::OverlayLabel(m_table);

    // 实时合并视图驱动 + 异步结果回填
    connect(&m_svc.devices, &DeviceRegistry::summariesChanged, this,
            [this]() { rebuildTable(); });
    connect(&m_svc.devices, &DeviceRegistry::sensorsChanged, this,
            [this](const QString& deviceId) {
                if (deviceId == m_selectedDevice)
                    refreshSensors(deviceId);
            });
    connect(&m_svc.history, &HistoryService::devicesReady, this,
            [this](int requestId, const DeviceListResult& result) {
                if (requestId != m_requestSeq || !result.ok)
                    return;
                // DB 基线回填进 DeviceRegistry（AppContext 也消费同信号做合并；
                // 页面表格由 summariesChanged 驱动重建）
                if (result.rows.isEmpty())
                    m_overlay->showText(QStringLiteral("暂无设备——连接 Broker 并收到"
                                                       "遥测/status 后自动注册"),
                                        theme::c(theme::kTextSecondary));
                else
                    m_overlay->hideOverlay();
            });
    connect(&m_svc.history, &HistoryService::sensorsReady, this,
            [this](int requestId, const SensorListResult& result) {
                if (requestId != m_sensorSeq || !result.ok)
                    return;
                refreshSensors(result.deviceId);
            });

    rebuildTable(); // 初始渲染（实时已知设备；DB 基线随 devicesReady 合并）
}

void DevicesPage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    // 每次进入页面刷新目录（轻查询：listDevices）
    m_requestSeq = m_svc.history.requestDevices();
}

void DevicesPage::rebuildTable()
{
    const QList<DeviceSummary> summaries = m_svc.devices.summaries();
    m_table->setRowCount(summaries.size());
    for (int i = 0; i < summaries.size(); ++i) {
        const DeviceSummary& s = summaries[i];
        m_table->setItem(i, 0, new QTableWidgetItem(s.deviceId));

        auto* statusItem = new QTableWidgetItem();
        statusItem->setText(ui::deviceStateText(s.status));
        statusItem->setForeground(ui::deviceStateColor(s.status));
        statusItem->setToolTip(QStringLiteral("devices.status=%1%2")
                                   .arg(s.status,
                                        s.liveKnown
                                            ? QStringLiteral("（实时快照）")
                                            : QStringLiteral("（DB 基线）")));
        m_table->setItem(i, 1, statusItem);

        // 固件版本：空 = 未知（遗嘱）
        m_table->setItem(i, 2,
                         new QTableWidgetItem(s.firmwareVersion.isEmpty()
                                                  ? QStringLiteral("未知")
                                                  : s.firmwareVersion));

        // O5 重点项一：optional RSSI → nullopt = 未知（遗嘱）
        m_table->setItem(i, 3,
                         new QTableWidgetItem(s.wifiRssiDbm.has_value()
                                                  ? QStringLiteral("%1 dBm")
                                                        .arg(*s.wifiRssiDbm)
                                                  : QStringLiteral("未知")));

        m_table->setItem(i, 4,
                         new QTableWidgetItem(
                             s.lastSeenUtcMs.has_value()
                                 ? Validation::formatUtcMs(*s.lastSeenUtcMs)
                                       + QStringLiteral("（UTC）")
                                 : QStringLiteral("—")));
        m_table->setItem(i, 5, new QTableWidgetItem(QString::number(s.sensorCount)));
        m_table->setItem(i, 6,
                         new QTableWidgetItem(
                             s.createdAtUtcMs.has_value()
                                 ? Validation::formatUtcMs(*s.createdAtUtcMs)
                                 : QStringLiteral("—")));
    }
    if (summaries.isEmpty())
        m_overlay->showText(QStringLiteral("暂无设备——连接 Broker 并收到遥测/status 后自动注册"),
                            theme::c(theme::kTextSecondary));
    else
        m_overlay->hideOverlay();
}

void DevicesPage::refreshSensors(const QString& deviceId)
{
    if (deviceId != m_selectedDevice) {
        m_sensorTable->setRowCount(0);
        return;
    }
    const QList<SensorRow> sensors = m_svc.devices.sensors(deviceId);
    m_sensorTable->setRowCount(sensors.size());
    for (int i = 0; i < sensors.size(); ++i) {
        const SensorRow& r = sensors[i];
        m_sensorTable->setItem(i, 0, new QTableWidgetItem(r.sensorId));
        m_sensorTable->setItem(i, 1, new QTableWidgetItem(r.sensorType));
        m_sensorTable->setItem(i, 2, new QTableWidgetItem(r.displayName));
        m_sensorTable->setItem(i, 3,
                               new QTableWidgetItem(r.enabled
                                                        ? QStringLiteral("启用")
                                                        : QStringLiteral("停用")));
    }
}

} // namespace sio
