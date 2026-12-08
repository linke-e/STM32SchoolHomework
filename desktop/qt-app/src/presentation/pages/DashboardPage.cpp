// DashboardPage.cpp — 见头文件。
#include "presentation/pages/DashboardPage.h"

#include "business/PageServices.h"
#include "business/DeviceRegistry.h"
#include "business/MetricCatalog.h"
#include "business/Validation.h"
#include "presentation/widgets/LineChartWidget.h"
#include "presentation/widgets/PageFeedback.h"
#include "presentation/theme/Theme.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QVBoxLayout>

namespace sio {

DashboardPage::DashboardPage(const PageServices& svc, QWidget* parent)
    : QWidget(parent)
    , m_svc(svc)
{
    buildUi();

    // 实时驱动：遥测/状态/目录变化 → 刷新
    connect(&m_svc.telemetry, &TelemetryMonitor::telemetryArrived, this,
            [this](const QString&) { refreshAll(); });
    connect(&m_svc.telemetry, &TelemetryMonitor::deviceStateChanged, this,
            [this](const QString&) { refreshAll(); });
    connect(&m_svc.devices, &DeviceRegistry::summariesChanged, this,
            [this]() { rebuildDeviceList(); });
    connect(&m_svc.devices, &DeviceRegistry::sensorsChanged, this,
            [this](const QString&) { refreshStrip(); });

    rebuildDeviceList();
    refreshAll();
}

void DashboardPage::buildUi()
{
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(16, 16, 16, 16);
    rootLayout->setSpacing(16);

    // ---- 顶部：设备选择 + 横幅 ----
    auto* topRow = new QHBoxLayout();
    auto* pageTitle = new QLabel(QStringLiteral("仪表盘"), this);
    pageTitle->setObjectName(QStringLiteral("pageTitle"));
    topRow->addWidget(pageTitle);
    topRow->addSpacing(16);
    m_deviceCombo = new QComboBox(this);
    m_deviceCombo->setMinimumWidth(220);
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this,
            [this](int) { refreshAll(); });
    topRow->addWidget(new QLabel(QStringLiteral("设备："), this));
    topRow->addWidget(m_deviceCombo);
    topRow->addStretch(1);
    rootLayout->addLayout(topRow);

    m_banner = new QLabel(this);
    m_banner->setObjectName(QStringLiteral("banner"));
    m_banner->setWordWrap(true);
    m_banner->hide();
    rootLayout->addWidget(m_banner);

    // ---- 指标卡片行 ----
    auto* cardsRow = new QHBoxLayout();
    cardsRow->setSpacing(8);
    for (const MetricSpec& spec : MetricCatalog::all()) {
        auto* frame = new QFrame(this);
        frame->setObjectName(QStringLiteral("cardFrame"));
        frame->setMinimumHeight(112);
        auto* layout = new QVBoxLayout(frame);
        layout->setContentsMargins(16, 8, 16, 8);
        auto* title = new QLabel(spec.label, frame);
        title->setObjectName(QStringLiteral("cardTitle"));
        auto* value = new QLabel(QStringLiteral("—"), frame);
        value->setObjectName(QStringLiteral("cardValue"));
        auto* sub = new QLabel(QString(), frame);
        sub->setObjectName(QStringLiteral("cardSub"));
        sub->setWordWrap(true);
        layout->addWidget(title);
        layout->addWidget(value);
        layout->addWidget(sub);
        MetricCardWidgets card{ frame, value, sub };
        m_cards.insert(spec.key, card);
        cardsRow->addWidget(frame, 1);
    }

    // 设备状态卡
    {
        auto* frame = new QFrame(this);
        frame->setObjectName(QStringLiteral("cardFrame"));
        frame->setMinimumHeight(112);
        auto* layout = new QVBoxLayout(frame);
        layout->setContentsMargins(16, 8, 16, 8);
        auto* title = new QLabel(QStringLiteral("设备状态"), frame);
        title->setObjectName(QStringLiteral("cardTitle"));
        m_stateValue = new QLabel(QStringLiteral("—"), frame);
        m_stateValue->setObjectName(QStringLiteral("cardValue"));
        m_stateSub = new QLabel(QString(), frame);
        m_stateSub->setObjectName(QStringLiteral("cardSub"));
        m_stateSub->setWordWrap(true);
        layout->addWidget(title);
        layout->addWidget(m_stateValue);
        layout->addWidget(m_stateSub);
        cardsRow->addWidget(frame, 1);
    }
    rootLayout->addLayout(cardsRow);

    // ---- 更新时间行（Scope 2：更新时间） ----
    {
        auto* frame = new QFrame(this);
        frame->setObjectName(QStringLiteral("cardFrame"));
        auto* layout = new QHBoxLayout(frame);
        layout->setContentsMargins(16, 8, 16, 8);
        auto* title = new QLabel(QStringLiteral("最近更新："), frame);
        title->setObjectName(QStringLiteral("cardTitle"));
        m_updateValue = new QLabel(QStringLiteral("—"), frame);
        m_updateSub = new QLabel(QString(), frame);
        m_updateSub->setObjectName(QStringLiteral("cardSub"));
        layout->addWidget(title);
        layout->addWidget(m_updateValue);
        layout->addSpacing(16);
        layout->addWidget(m_updateSub);
        layout->addStretch(1);
        rootLayout->addWidget(frame);
    }

    // ---- 实时曲线行 ----
    auto* curvesRow = new QHBoxLayout();
    curvesRow->setSpacing(8);
    for (const MetricSpec& spec : MetricCatalog::all()) {
        auto* chart = new LineChartWidget(this);
        chart->setTitle(spec.label);
        chart->setUnit(spec.unit);
        // 曲线配色（§3 角色）：温度=主色、湿度=第二条、光照=第三条
        chart->setLineColor(spec.key == QLatin1String("temperature_c")
                                ? theme::c(theme::kPrimary)
                            : spec.key == QLatin1String("humidity_rh")
                                ? theme::c(theme::kCurve2)
                                : theme::c(theme::kCurve3));
        chart->setPlaceholderText(QStringLiteral("等待遥测…"));
        chart->setMinimumHeight(150);
        m_curves.insert(spec.key, chart);
        curvesRow->addWidget(chart, 1);
    }
    rootLayout->addLayout(curvesRow, 1);

    // ---- 传感器健康条 ----
    m_strip = new QTableWidget(this);
    m_strip->setColumnCount(6);
    m_strip->setHorizontalHeaderLabels(QStringList()
                                       << QStringLiteral("传感器")
                                       << QStringLiteral("类型")
                                       << QStringLiteral("状态")
                                       << QStringLiteral("错误码")
                                       << QStringLiteral("说明")
                                       << QStringLiteral("被拒收指标"));
    m_strip->horizontalHeader()->setStretchLastSection(true);
    m_strip->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_strip->verticalHeader()->setVisible(false);
    m_strip->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_strip->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_strip->setMaximumHeight(150);
    theme::styleTable(m_strip);
    rootLayout->addWidget(m_strip);
}

void DashboardPage::rebuildDeviceList()
{
    const QString previous = selectedDevice();
    const QList<DeviceSummary> summaries = m_svc.devices.summaries();
    m_deviceCombo->blockSignals(true);
    m_deviceCombo->clear();
    for (const DeviceSummary& s : summaries)
        m_deviceCombo->addItem(s.deviceId, s.deviceId);
    if (!previous.isEmpty()) {
        const int idx = m_deviceCombo->findData(previous);
        if (idx >= 0)
            m_deviceCombo->setCurrentIndex(idx);
    }
    m_deviceCombo->blockSignals(false);
    refreshAll();
}

QString DashboardPage::selectedDevice() const
{
    return m_deviceCombo->currentData().toString();
}

// ---------------------------------------------------------------- 呈现判定

DashboardPage::MetricDisplay DashboardPage::metricDisplay(
    const QString& deviceId, const QString& metricKey) const
{
    // 呈现判定优先级（O5 重点项之二）：
    //   1. status≠ok 的传感器 → SensorError（显示错误码，绝不显示数值）
    //   2. status=ok 且期望指标缺失且 rejectedMetricCount>0 → InvalidRejected
    //      （显示"无效"，非 0）
    //   3. 有有效样本 → Valid（数值+单位）
    //   4. 无数据 → NoData（"—"）
    MetricDisplay out;
    const QList<SensorLive> sensors = m_svc.telemetry.sensorHealth(deviceId);
    for (const SensorLive& sensor : sensors) {
        const QList<QString> expected =
            MetricCatalog::expectedMetricKeys(sensor.sensorType);
        if (!expected.contains(metricKey))
            continue;

        if (sensor.status != QLatin1String("ok")) {
            out.view = MetricView::SensorError;
            out.sensorId = sensor.sensorId;
            out.errorCode = sensor.errorCode;
            out.errorMessage = sensor.errorMessage;
            out.sensorStatus = sensor.status;
            return out;
        }
        if (sensor.missingExpectedKeys.contains(metricKey)
            && sensor.rejectedMetricCount > 0) {
            out.view = MetricView::InvalidRejected;
            out.sensorId = sensor.sensorId;
            out.rejectedCount = sensor.rejectedMetricCount;
            out.receivedAtUtc = sensor.receivedAtUtc;
            return out;
        }
        const auto metric =
            m_svc.telemetry.latestMetric(deviceId, sensor.sensorId, metricKey);
        if (metric.has_value()) {
            out.view = MetricView::Valid;
            out.sensorId = sensor.sensorId;
            out.value = metric->value;
            out.unit = metric->unit;
            out.receivedAtUtc = metric->receivedAtUtc;
            out.deviceTimestampUtc = metric->deviceTimestampUtc;
            return out;
        }
        // status=ok 且缺失但 rejectedMetricCount==0（该周期未上报）
        out.view = MetricView::NoData;
        out.sensorId = sensor.sensorId;
        return out;
    }
    return out;
}

// ---------------------------------------------------------------- 刷新

void DashboardPage::refreshAll()
{
    refreshBanner();
    refreshCards();
    refreshCurves();
    refreshStrip();
}

void DashboardPage::refreshBanner()
{
    const QString deviceId = selectedDevice();
    if (!m_svc.connection.connected()) {
        m_banner->setText(
            QStringLiteral("Broker 未连接——实时数据暂停（可在设置页应用并重连）"));
        m_banner->show();
        return;
    }
    if (deviceId.isEmpty()) {
        m_banner->setText(
            QStringLiteral("暂无设备——连接 Broker 后收到遥测/status 即自动注册"));
        m_banner->show();
        return;
    }
    const QString state = m_svc.telemetry.deviceState(deviceId);
    if (state == QLatin1String("offline")) {
        m_banner->setText(
            QStringLiteral("设备离线（status=offline，遗嘱/最后状态）——命令发送已禁用"));
        m_banner->show();
        return;
    }
    m_banner->hide();
}

void DashboardPage::refreshCards()
{
    const QString deviceId = selectedDevice();

    // 指标卡片
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) {
        const MetricSpec* spec = MetricCatalog::find(it.key());
        MetricCardWidgets card = it.value();
        const MetricDisplay disp = metricDisplay(deviceId, it.key());
        switch (disp.view) {
        case MetricView::Valid: {
            // 数值恒带单位；0 是合法样本，正常显示"0 单位"（与无效区分）
            card.value->setText(Validation::formatMetricValue(
                disp.value, spec ? spec->decimals : 1, disp.unit));
            QString sub = QStringLiteral("sensor=%1 · 到达 %2")
                              .arg(disp.sensorId,
                                   disp.receivedAtUtc.isValid()
                                       ? disp.receivedAtUtc.toLocalTime().toString(
                                             QStringLiteral("HH:mm:ss.zzz"))
                                       : QStringLiteral("—"));
            // 设备时间可能未同步（无效 QDateTime →"未同步"，不得显示 epoch 0）
            sub += disp.deviceTimestampUtc.isValid()
                       ? QStringLiteral(" · 设备时间 %1")
                             .arg(disp.deviceTimestampUtc.toLocalTime().toString(
                                 QStringLiteral("HH:mm:ss")))
                       : QStringLiteral(" · 设备时间未同步");
            card.sub->setText(sub);
            theme::setPropertyState(card.value, "dataState",
                                    QStringLiteral("normal"));
            break;
        }
        case MetricView::InvalidRejected:
            // **无效呈现**：显示"无效"而非 0（rejectedMetricCount 项未绘制）
            card.value->setText(QStringLiteral("无效"));
            theme::setPropertyState(card.value, "dataState",
                                    QStringLiteral("invalid"));
            card.sub->setText(
                QStringLiteral("sensor=%1 · %2 项越界/未注册被拒收（不入库、不绘制为 0）")
                    .arg(disp.sensorId)
                    .arg(disp.rejectedCount));
            break;
        case MetricView::SensorError:
            card.value->setText(QStringLiteral("—"));
            theme::setPropertyState(card.value, "dataState",
                                    QStringLiteral("error"));
            card.sub->setText(
                QStringLiteral("sensor=%1 · 传感器错误 %2（%3）%4")
                    .arg(disp.sensorId)
                    .arg(disp.errorCode)
                    .arg(MetricCatalog::errorCodeLabel(disp.errorCode),
                         disp.errorMessage));
            break;
        case MetricView::NoData:
            card.value->setText(QStringLiteral("—"));
            theme::setPropertyState(card.value, "dataState",
                                    QStringLiteral("normal"));
            card.sub->setText(disp.sensorId.isEmpty()
                                  ? QStringLiteral("无该指标数据")
                                  : QStringLiteral("sensor=%1 · 本周期未上报")
                                        .arg(disp.sensorId));
            break;
        }
    }

    // 设备状态卡
    if (deviceId.isEmpty()) {
        m_stateValue->setText(QStringLiteral("—"));
        theme::setPropertyState(m_stateValue, "dataState",
                                QStringLiteral("unknown"));
        m_stateSub->setText(QString());
        m_updateValue->setText(QStringLiteral("—"));
        m_updateSub->setText(QString());
        return;
    }
    const QString state = m_svc.telemetry.deviceState(deviceId);
    m_stateValue->setText(ui::deviceStateText(state));
    theme::setPropertyState(m_stateValue, "dataState", state);

    // O5 重点项之一：optional 未知 RSSI / 空固件 = 未知
    QStringList stateDetail;
    if (const auto st = m_svc.telemetry.lastStatus(deviceId); st.has_value()) {
        if (st->wifiRssiDbm.has_value())
            stateDetail << QStringLiteral("RSSI %1 dBm").arg(*st->wifiRssiDbm);
        else
            stateDetail << QStringLiteral("RSSI 未知（遗嘱）");
        stateDetail << (st->firmwareVersion.isEmpty()
                            ? QStringLiteral("固件未知（遗嘱）")
                            : QStringLiteral("固件 %1").arg(st->firmwareVersion));
    } else {
        stateDetail << QStringLiteral("尚未收到 status 消息");
    }
    m_stateSub->setText(stateDetail.join(QStringLiteral(" · ")));

    // 更新时间卡
    const auto latest = m_svc.telemetry.latestTelemetry(deviceId);
    if (latest.has_value()) {
        m_updateValue->setText(latest->receivedAtUtc.toLocalTime().toString(
            QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")));
        QString sub = QStringLiteral("message_id=%1 · sequence=%2")
                          .arg(latest->messageId)
                          .arg(latest->sequence);
        if (latest->deviceTimestampUtc.isValid())
            sub += QStringLiteral(" · 设备时间 %1（本地）")
                       .arg(latest->deviceTimestampUtc.toLocalTime().toString(
                           QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        else
            sub += QStringLiteral(" · 设备时间未同步（timestamp_utc_ms=null）");
        m_updateSub->setText(sub);
    } else {
        m_updateValue->setText(QStringLiteral("—"));
        m_updateSub->setText(QString());
    }
}

void DashboardPage::refreshCurves()
{
    const QString deviceId = selectedDevice();
    for (auto it = m_curves.cbegin(); it != m_curves.cend(); ++it) {
        const QString metricKey = it.key();
        QVector<QPointF> points;
        const QList<QString> sensorIds =
            m_svc.telemetry.sensorIdsOfMetric(deviceId, metricKey);
        if (!sensorIds.isEmpty()) {
            const QVector<LiveSample> series = m_svc.telemetry.liveSeries(
                deviceId, sensorIds.first(), metricKey);
            points.reserve(series.size());
            for (const LiveSample& s : series)
                points.append(QPointF(double(s.tUtcMs), s.value));
        }
        it.value()->setSamples(points);
    }
}

void DashboardPage::refreshStrip()
{
    const QString deviceId = selectedDevice();
    m_strip->setRowCount(0);
    const QList<SensorLive> sensors = m_svc.telemetry.sensorHealth(deviceId);
    for (const SensorLive& s : sensors) {
        const int row = m_strip->rowCount();
        m_strip->insertRow(row);
        m_strip->setItem(row, 0, new QTableWidgetItem(s.sensorId));
        m_strip->setItem(
            row, 1,
            new QTableWidgetItem(MetricCatalog::sensorTypeLabel(s.sensorType)));

        auto* statusItem = new QTableWidgetItem();
        if (s.status == QLatin1String("ok"))
            statusItem->setText(QStringLiteral("正常"));
        else if (s.status == QLatin1String("error"))
            statusItem->setText(QStringLiteral("错误"));
        else if (s.status == QLatin1String("unavailable"))
            statusItem->setText(QStringLiteral("未接入"));
        else
            statusItem->setText(s.status); // 未知类型原样展示
        statusItem->setForeground(ui::severityColor(
            s.status == QLatin1String("ok") ? QStringLiteral("info")
                                            : QStringLiteral("error")));
        m_strip->setItem(row, 2, statusItem);

        m_strip->setItem(
            row, 3,
            new QTableWidgetItem(s.errorCode == 0
                                     ? QStringLiteral("—")
                                     : QString::number(s.errorCode)));
        QString desc = s.errorMessage;
        if (desc.isEmpty() && s.status == QLatin1String("unavailable"))
            desc = QStringLiteral("传感器未配置/未接入（2003）");
        m_strip->setItem(row, 4, new QTableWidgetItem(desc));
        // rejectedMetricCount →"无效"呈现（不画 0 的表格侧说明）
        QString rejected;
        if (s.rejectedMetricCount > 0) {
            rejected = QStringLiteral("无效 %1 项（%2）——不入库、不绘制为 0")
                           .arg(s.rejectedMetricCount)
                           .arg(s.missingExpectedKeys.join(QStringLiteral(", ")));
        } else if (s.status == QLatin1String("ok")) {
            rejected = QStringLiteral("—");
        }
        m_strip->setItem(row, 5, new QTableWidgetItem(rejected));
    }
}

} // namespace sio
