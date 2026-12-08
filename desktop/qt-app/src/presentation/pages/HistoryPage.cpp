// HistoryPage.cpp — 见头文件。
//
// 查询约束（DATABASE_SCHEMA §7 冻结）：全部查询经 HistoryService 工作线程；
// 强制 device_id + 时间范围 + LIMIT；分页为游标式（Page::nextCursor*）。
// 已知限制（§3）：默认页 1000 行 ≈ 5 秒采样下 83 分钟，更长时间范围请分页浏览。
#include "presentation/pages/HistoryPage.h"

#include "business/PageServices.h"
#include "business/DeviceRegistry.h"
#include "business/MetricCatalog.h"
#include "business/Validation.h"
#include "presentation/widgets/LineChartWidget.h"
#include "presentation/widgets/PageFeedback.h"
#include "presentation/theme/Theme.h"

#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace sio {

namespace {
constexpr qint64 kHour = 3600 * 1000LL;
} // namespace

HistoryPage::HistoryPage(const PageServices& svc, QWidget* parent)
    : QWidget(parent)
    , m_svc(svc)
{
    buildUi();

    connect(&m_svc.devices, &DeviceRegistry::summariesChanged, this,
            [this]() { rebuildDeviceList(); });
    connect(&m_svc.history, &HistoryService::seriesReady, this,
            [this](int requestId, const SeriesResult& result) {
                if (requestId != m_seriesSeq)
                    return;
                if (!result.ok) {
                    m_chartOverlay->showText(
                        QStringLiteral("曲线查询失败：%1").arg(result.error),
                        theme::c(theme::kError));
                    return;
                }
                QVector<QPointF> points;
                points.reserve(result.page.items.size());
                for (const SeriesPoint& p : result.page.items)
                    points.append(QPointF(double(p.receivedAtUtcMs), p.value));
                m_chart->setSamples(points);
                if (points.isEmpty())
                    m_chartOverlay->showText(QStringLiteral("该时间段无该指标数据"),
                                             theme::c(theme::kTextSecondary));
                else
                    m_chartOverlay->hideOverlay();
            });
    connect(&m_svc.history, &HistoryService::valueRowsReady, this,
            [this](int requestId, const ValueRowsResult& result) {
                if (requestId != m_rowsSeq)
                    return;
                if (!result.ok) {
                    m_tableOverlay->showText(
                        QStringLiteral("查询失败：%1").arg(result.error),
                        theme::c(theme::kError));
                    m_prevButton->setEnabled(false);
                    m_nextButton->setEnabled(false);
                    return;
                }
                const Page<ValueRow>& page = result.page;
                m_hasMore = page.hasMore && !page.items.isEmpty();
                m_table->setRowCount(page.items.size());
                for (int i = 0; i < page.items.size(); ++i) {
                    const ValueRow& r = page.items[i];
                    m_table->setItem(
                        i, 0,
                        new QTableWidgetItem(
                            Validation::formatUtcMs(r.receivedAtUtcMs)));
                    m_table->setItem(i, 1, new QTableWidgetItem(r.deviceId));
                    m_table->setItem(i, 2, new QTableWidgetItem(r.sensorId));
                    m_table->setItem(i, 3, new QTableWidgetItem(r.metricKey));
                    // 值恒带单位（UI 边界）；DB 仅存有效样本
                    m_table->setItem(
                        i, 4,
                        new QTableWidgetItem(QStringLiteral("%1 %2")
                                                 .arg(QString::number(r.value, 'g', 12),
                                                      r.unit)));
                    m_table->setItem(
                        i, 5,
                        new QTableWidgetItem(
                            r.deviceTimestampUtcMs.has_value()
                                ? Validation::formatUtcMs(*r.deviceTimestampUtcMs)
                                : QStringLiteral("未同步")));
                }
                m_rowsTotalSeen =
                    qint64(m_cursorStack.size() - 1) * kDefaultPageLimit
                    + page.items.size();
                refreshPaginationLabel();
                if (page.items.isEmpty())
                    m_tableOverlay->showText(QStringLiteral("该时间段无数据"),
                                             theme::c(theme::kTextSecondary));
                else
                    m_tableOverlay->hideOverlay();
            });
    connect(&m_svc.history, &HistoryService::csvProgress, this,
            [this](int exportId, qint64 rows, int batches) {
                if (exportId != m_exportSeq)
                    return;
                Q_UNUSED(batches);
                m_exportButton->setText(
                    QStringLiteral("导出中… %1 行").arg(rows));
            });
    connect(&m_svc.history, &HistoryService::csvFinished, this,
            [this](int exportId, const CsvExportResult& result) {
                if (exportId != m_exportSeq)
                    return;
                m_exportButton->setText(QStringLiteral("导出 CSV"));
                m_exportButton->setEnabled(true);
                QString msg;
                if (result.ok) {
                    msg = QStringLiteral("导出完成：%1（%2 行 / %3 批）")
                              .arg(QFileInfo(result.filePath).absolutePath())
                              .arg(result.rowsWritten)
                              .arg(result.batches);
                } else if (result.cancelled) {
                    msg = QStringLiteral("导出已取消（已写入 %1 行）")
                              .arg(result.rowsWritten);
                } else {
                    msg = QStringLiteral("导出失败：%1").arg(result.error);
                }
                if (window())
                    window()->setWindowTitle(
                        QStringLiteral("STM32 物联网数据采集——%1").arg(msg));
                QMessageBox::information(this, QStringLiteral("CSV 导出"), msg);
            });

    rebuildDeviceList();
    rebuildMetricList();
    applyPreset(0);
}

void HistoryPage::buildUi()
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);

    // ---- 筛选行 ----
    auto* filterRow = new QHBoxLayout();
    m_deviceCombo = new QComboBox(this);
    m_deviceCombo->setMinimumWidth(180);
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this,
            [this](int) { rebuildMetricList(); });

    m_metricCombo = new QComboBox(this);
    m_metricCombo->setMinimumWidth(200);

    m_presetCombo = new QComboBox(this);
    m_presetCombo->addItems(QStringList()
                            << QStringLiteral("最近 1 小时")
                            << QStringLiteral("最近 6 小时")
                            << QStringLiteral("最近 24 小时")
                            << QStringLiteral("最近 7 天")
                            << QStringLiteral("自定义"));
    connect(m_presetCombo, &QComboBox::currentIndexChanged, this,
            [this](int idx) { applyPreset(idx); });

    m_fromEdit = new QDateTimeEdit(this);
    m_toEdit = new QDateTimeEdit(this);
    for (auto* edit : { m_fromEdit, m_toEdit }) {
        edit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        edit->setCalendarPopup(true);
    }

    m_queryButton = new QPushButton(QStringLiteral("查询"), this);
    m_exportButton = new QPushButton(QStringLiteral("导出 CSV"), this);

    filterRow->addWidget(new QLabel(QStringLiteral("设备"), this));
    filterRow->addWidget(m_deviceCombo);
    filterRow->addWidget(new QLabel(QStringLiteral("指标"), this));
    filterRow->addWidget(m_metricCombo);
    filterRow->addWidget(new QLabel(QStringLiteral("范围"), this));
    filterRow->addWidget(m_presetCombo);
    filterRow->addWidget(m_fromEdit);
    filterRow->addWidget(new QLabel(QStringLiteral("→"), this));
    filterRow->addWidget(m_toEdit);
    filterRow->addWidget(m_queryButton);
    filterRow->addWidget(m_exportButton);
    layout->addLayout(filterRow);

    auto* hint = new QLabel(
        QStringLiteral("显示本地时区时间；查询/导出在工作线程执行（不冻结 UI）；"
                       "分页游标式，每页最多 %1 行。")
            .arg(kDefaultPageLimit),
        this);
    hint->setObjectName(QStringLiteral("hintLabel"));
    layout->addWidget(hint);

    // ---- 曲线 ----
    m_chart = new LineChartWidget(this);
    m_chart->setLineColor(theme::c(theme::kPrimary));
    m_chart->setMinimumHeight(200);
    m_chartOverlay = new ui::OverlayLabel(m_chart);
    layout->addWidget(m_chart, 2);

    // ---- 表格 + 分页 ----
    m_table = new QTableWidget(this);
    m_table->setColumnCount(6);
    m_table->setHorizontalHeaderLabels(QStringList()
                                       << QStringLiteral("到达时间（UTC）")
                                       << QStringLiteral("设备")
                                       << QStringLiteral("传感器")
                                       << QStringLiteral("指标")
                                       << QStringLiteral("值")
                                       << QStringLiteral("设备时间"));
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    theme::styleTable(m_table);
    m_tableOverlay = new ui::OverlayLabel(m_table);
    layout->addWidget(m_table, 3);

    auto* pagerRow = new QHBoxLayout();
    m_prevButton = new QPushButton(QStringLiteral("← 上一页"), this);
    m_nextButton = new QPushButton(QStringLiteral("下一页 →"), this);
    m_prevButton->setEnabled(false);
    m_nextButton->setEnabled(false);
    m_pageLabel = new QLabel(QString(), this);
    m_pageLabel->setObjectName(QStringLiteral("hintLabel"));
    pagerRow->addWidget(m_prevButton);
    pagerRow->addWidget(m_pageLabel);
    pagerRow->addStretch(1);
    pagerRow->addWidget(m_nextButton);
    layout->addLayout(pagerRow);

    connect(m_queryButton, &QPushButton::clicked, this, [this]() { runQuery(); });
    connect(m_exportButton, &QPushButton::clicked, this, [this]() { exportCsv(); });
    connect(m_nextButton, &QPushButton::clicked, this, [this]() { nextPage(); });
    connect(m_prevButton, &QPushButton::clicked, this, [this]() { prevPage(); });

    m_tableOverlay->showText(QStringLiteral("选择设备/指标与时间范围后查询"),
                             theme::c(theme::kTextSecondary));
    m_chartOverlay->showText(QStringLiteral("查询后显示指标曲线"),
                             theme::c(theme::kTextSecondary));
}

void HistoryPage::rebuildDeviceList()
{
    const QString previous = m_deviceCombo->currentData().toString();
    m_deviceCombo->blockSignals(true);
    m_deviceCombo->clear();
    for (const DeviceSummary& s : m_svc.devices.summaries())
        m_deviceCombo->addItem(s.deviceId, s.deviceId);
    if (!previous.isEmpty()) {
        const int idx = m_deviceCombo->findData(previous);
        if (idx >= 0)
            m_deviceCombo->setCurrentIndex(idx);
    }
    m_deviceCombo->blockSignals(false);
}

void HistoryPage::rebuildMetricList()
{
    m_metricCombo->clear();
    // 指标下拉 = 注册表全量（DATA_SCHEMA §2）；sensor 列显示运行期归属
    const QString deviceId = m_deviceCombo->currentData().toString();
    for (const MetricSpec& spec : MetricCatalog::all()) {
        const QList<QString> sensors =
            m_svc.telemetry.sensorIdsOfMetric(deviceId, spec.key);
        QString label = QStringLiteral("%1（%2）")
                            .arg(spec.label, spec.key);
        if (!sensors.isEmpty())
            label += QStringLiteral(" · %1").arg(sensors.join(QStringLiteral("/")));
        m_metricCombo->addItem(label, spec.key);
    }
}

void HistoryPage::applyPreset(int presetIndex)
{
    const QDateTime now = QDateTime::currentDateTime();
    qint64 spanMs = kHour;
    switch (presetIndex) {
    case 0: spanMs = 1 * kHour; break;
    case 1: spanMs = 6 * kHour; break;
    case 2: spanMs = 24 * kHour; break;
    case 3: spanMs = 7 * 24 * kHour; break;
    default: return; // 自定义：保留用户值
    }
    m_toEdit->setDateTime(now);
    m_fromEdit->setDateTime(now.addMSecs(-spanMs));
}

void HistoryPage::runQuery()
{
    const QString deviceId = m_deviceCombo->currentData().toString();
    if (deviceId.isEmpty())
        return;

    const qint64 fromMs = m_fromEdit->dateTime().toMSecsSinceEpoch();
    const qint64 toMs = m_toEdit->dateTime().toMSecsSinceEpoch();

    // 曲线（首页）：SeriesQuery.sensorId 必填（冻结查询语义）——从实时归属反查；
    // 反查失败（应用重启后归属未知）时跳过曲线，表格与导出照常。
    const QString metricKey = m_metricCombo->currentData().toString();
    const QList<QString> sensors =
        m_svc.telemetry.sensorIdsOfMetric(deviceId, metricKey);
    if (!sensors.isEmpty()) {
        SeriesQuery seriesQuery;
        seriesQuery.deviceId = deviceId;
        seriesQuery.sensorId = sensors.first();
        seriesQuery.metricKey = metricKey;
        seriesQuery.fromUtcMs = fromMs;
        seriesQuery.toUtcMs = toMs;
        m_chartOverlay->showText(QStringLiteral("查询中…"), theme::c(theme::kTextSecondary));
        m_seriesSeq = m_svc.history.requestSeries(seriesQuery);
    } else {
        m_chart->clear();
        m_chartOverlay->showText(
            QStringLiteral("该指标当前无实时归属 sensor（重启后曲线归属不可用；"
                           "表格与导出不受影响）"),
            theme::c(theme::kTextSecondary));
        m_seriesSeq = 0;
    }

    // 表格（首页）
    m_cursorStack.clear();
    m_cursorStack.append(Cursor{}); // 首页 = 无游标
    m_rowsTotalSeen = 0;
    ValueRowQuery rowsQuery;
    rowsQuery.deviceId = deviceId;
    rowsQuery.fromUtcMs = fromMs;
    rowsQuery.toUtcMs = toMs;
    m_tableOverlay->showText(QStringLiteral("查询中…"), theme::c(theme::kTextSecondary));
    m_rowsSeq = m_svc.history.requestValueRows(rowsQuery);
    refreshPaginationLabel();
}

void HistoryPage::nextPage()
{
    if (m_cursorStack.isEmpty() || !m_hasMore)
        return;
    const Cursor& last = m_cursorStack.last();
    const QString deviceId = m_deviceCombo->currentData().toString();
    ValueRowQuery q;
    q.deviceId = deviceId;
    // 时间范围沿用当前编辑框（与首页一致）
    q.fromUtcMs = m_fromEdit->dateTime().toMSecsSinceEpoch();
    q.toUtcMs = m_toEdit->dateTime().toMSecsSinceEpoch();
    q.cursorUtcMs = last.utcMs;
    q.cursorMessageId = last.id;
    m_cursorStack.append(last);
    m_tableOverlay->showText(QStringLiteral("查询中…"), theme::c(theme::kTextSecondary));
    m_rowsSeq = m_svc.history.requestValueRows(q);
    refreshPaginationLabel();
}

void HistoryPage::prevPage()
{
    if (m_cursorStack.size() <= 1)
        return;
    m_cursorStack.removeLast();
    const Cursor& cur = m_cursorStack.last();
    const QString deviceId = m_deviceCombo->currentData().toString();
    ValueRowQuery q;
    q.deviceId = deviceId;
    q.fromUtcMs = m_fromEdit->dateTime().toMSecsSinceEpoch();
    q.toUtcMs = m_toEdit->dateTime().toMSecsSinceEpoch();
    if (cur.utcMs.has_value()) {
        q.cursorUtcMs = cur.utcMs;
        q.cursorMessageId = cur.id;
    }
    m_tableOverlay->showText(QStringLiteral("查询中…"), theme::c(theme::kTextSecondary));
    m_rowsSeq = m_svc.history.requestValueRows(q);
    refreshPaginationLabel();
}

void HistoryPage::refreshPaginationLabel()
{
    const int page = qMax(0, m_cursorStack.size() - 1);
    m_pageLabel->setText(QStringLiteral("第 %1 页 · 每页 ≤ %2 行")
                             .arg(page + 1)
                             .arg(kDefaultPageLimit));
    m_prevButton->setEnabled(m_cursorStack.size() > 1);
    m_nextButton->setEnabled(m_hasMore);
}

void HistoryPage::exportCsv()
{
    const QString deviceId = m_deviceCombo->currentData().toString();
    if (deviceId.isEmpty())
        return;
    if (m_svc.history.csvBusy()) {
        QMessageBox::information(this, QStringLiteral("导出"),
                                 QStringLiteral("已有导出进行中——可稍后再试或取消。"));
        return;
    }
    const QString defaultName = QStringLiteral(
                                    "telemetry_%1_%2.csv")
                                    .arg(deviceId,
                                         QDateTime::currentDateTime()
                                             .toString(QStringLiteral(
                                                 "yyyyMMdd_HHmmss")));
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出 CSV"), defaultName,
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty())
        return;

    CsvExportSpec spec;
    spec.deviceId = deviceId;
    spec.fromUtcMs = m_fromEdit->dateTime().toMSecsSinceEpoch();
    spec.toUtcMs = m_toEdit->dateTime().toMSecsSinceEpoch();
    spec.filePath = path;
    m_exportSeq = m_exportSeq == 0 ? 1 : m_exportSeq + 1;
    m_exportButton->setEnabled(false);
    m_exportButton->setText(QStringLiteral("导出中…"));
    if (!m_svc.history.startCsvExport(spec)) {
        m_exportButton->setEnabled(true);
        m_exportButton->setText(QStringLiteral("导出 CSV"));
        QMessageBox::warning(this, QStringLiteral("导出"),
                             QStringLiteral("导出线程忙碌，请稍后再试。"));
    }
}

} // namespace sio
