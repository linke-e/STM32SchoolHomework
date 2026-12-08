// EventsPage.cpp — 见头文件。
//
// event_type 下拉 = MQTT §6.1 注册表（11 项）∪ DB §4.3 Qt 自建（sensor_error/
// device_status_changed）；db_write_failed 仅日志/错误通道不落库，不进下拉。
#include "presentation/pages/EventsPage.h"

#include "business/PageServices.h"
#include "business/DeviceRegistry.h"
#include "business/Validation.h"
#include "presentation/widgets/PageFeedback.h"
#include "presentation/theme/Theme.h"

#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace sio {

namespace {
// 事件类型注册表（下拉；顺序 = 协议注册表 + DB 自建节）
const char* kEventTypes[] = {
    "gateway_started", "wifi_connected", "wifi_disconnected",
    "mqtt_connected", "mqtt_disconnected", "stm32_heartbeat_lost",
    "stm32_heartbeat_recovered", "uart_error_rate_high",
    "uart_error_rate_recovered", "publish_failed", "schema_mismatch",
    "sensor_error", "device_status_changed",
};
constexpr qint64 kHour = 3600 * 1000LL;
} // namespace

EventsPage::EventsPage(const PageServices& svc, QWidget* parent)
    : QWidget(parent)
    , m_svc(svc)
{
    buildUi();

    connect(&m_svc.events, &EventsFeed::eventArrived, this,
            [this](const DeviceEvent& event) { appendLiveEvent(event); });
    connect(&m_svc.devices, &DeviceRegistry::summariesChanged, this,
            [this]() { rebuildDeviceList(); });
    connect(&m_svc.history, &HistoryService::eventsReady, this,
            [this](int requestId, const EventsResult& result) {
                if (requestId != m_eventsSeq)
                    return;
                if (!result.ok) {
                    m_tableOverlay->showText(
                        QStringLiteral("查询失败：%1").arg(result.error),
                        theme::c(theme::kError));
                    m_prevButton->setEnabled(false);
                    m_nextButton->setEnabled(false);
                    return;
                }
                const Page<EventRow>& page = result.page;
                m_hasMore = page.hasMore && !page.items.isEmpty();
                m_table->setRowCount(page.items.size());
                for (int i = 0; i < page.items.size(); ++i) {
                    const EventRow& ev = page.items[i];
                    m_table->setItem(
                        i, 0,
                        new QTableWidgetItem(Validation::formatUtcMs(ev.occurredAtUtcMs)));
                    m_table->setItem(i, 1, new QTableWidgetItem(ev.deviceId));
                    m_table->setItem(i, 2, new QTableWidgetItem(ev.eventType));
                    auto* sevItem = new QTableWidgetItem(ev.severity);
                    sevItem->setForeground(ui::severityColor(ev.severity));
                    m_table->setItem(i, 3, sevItem);
                    m_table->setItem(i, 4, new QTableWidgetItem(ev.message));
                }
                refreshPaginationLabel(m_hasMore);
                if (page.items.isEmpty())
                    m_tableOverlay->showText(QStringLiteral("该时间段无事件"),
                                             theme::c(theme::kTextSecondary));
                else
                    m_tableOverlay->hideOverlay();
            });

    rebuildDeviceList();

    // 实时流预填（会话内已有事件）
    for (const DeviceEvent& ev : m_svc.events.events())
        appendLiveEvent(ev);
}

void EventsPage::buildUi()
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);

    auto* liveTitle = new QLabel(
        QStringLiteral("实时事件流（会话内，最新在前，上限 200 条）"), this);
    liveTitle->setObjectName(QStringLiteral("pageTitle"));
    layout->addWidget(liveTitle);
    m_liveList = new QListWidget(this);
    m_liveList->setObjectName(QStringLiteral("liveList"));
    m_liveList->setMaximumHeight(140);
    m_liveList->setAlternatingRowColors(true);
    layout->addWidget(m_liveList);

    // ---- 筛选行 ----
    auto* filterRow = new QHBoxLayout();
    m_deviceCombo = new QComboBox(this);
    m_deviceCombo->setMinimumWidth(180);
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this,
            [this](int) { runQuery(); });

    m_typeFilter = new QComboBox(this);
    m_typeFilter->addItem(QStringLiteral("全部类型"), QString());
    for (const char* t : kEventTypes)
        m_typeFilter->addItem(QString::fromLatin1(t), QString::fromLatin1(t));

    m_fromEdit = new QDateTimeEdit(this);
    m_toEdit = new QDateTimeEdit(this);
    for (auto* edit : { m_fromEdit, m_toEdit }) {
        edit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        edit->setCalendarPopup(true);
    }
    const QDateTime now = QDateTime::currentDateTime();
    m_toEdit->setDateTime(now);
    m_fromEdit->setDateTime(now.addMSecs(-6 * kHour));

    m_queryButton = new QPushButton(QStringLiteral("查询"), this);
    filterRow->addWidget(new QLabel(QStringLiteral("设备"), this));
    filterRow->addWidget(m_deviceCombo);
    filterRow->addWidget(new QLabel(QStringLiteral("类型"), this));
    filterRow->addWidget(m_typeFilter);
    filterRow->addWidget(m_fromEdit);
    filterRow->addWidget(new QLabel(QStringLiteral("→"), this));
    filterRow->addWidget(m_toEdit);
    filterRow->addWidget(m_queryButton);
    layout->addLayout(filterRow);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(5);
    m_table->setHorizontalHeaderLabels(QStringList()
                                       << QStringLiteral("发生时间（UTC）")
                                       << QStringLiteral("设备")
                                       << QStringLiteral("类型")
                                       << QStringLiteral("级别")
                                       << QStringLiteral("消息"));
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    theme::styleTable(m_table);
    m_tableOverlay = new ui::OverlayLabel(m_table);
    layout->addWidget(m_table, 1);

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
    connect(m_nextButton, &QPushButton::clicked, this, [this]() { nextPage(); });
    connect(m_prevButton, &QPushButton::clicked, this, [this]() { prevPage(); });

    m_tableOverlay->showText(QStringLiteral("选择设备与时间范围后查询历史事件"),
                             theme::c(theme::kTextSecondary));
}

void EventsPage::rebuildDeviceList()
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

void EventsPage::appendLiveEvent(const DeviceEvent& event)
{
    const QString line = QStringLiteral("%1  [%2] %3 · %4 · %5")
                             .arg(event.occurredAtUtc.isValid()
                                      ? event.occurredAtUtc.toLocalTime().toString(
                                            QStringLiteral("HH:mm:ss.zzz"))
                                      : QStringLiteral("未同步"),
                                  event.severity, event.deviceId,
                                  event.eventType, event.message);
    auto* item = new QListWidgetItem(line, m_liveList);
    item->setForeground(ui::severityColor(event.severity));
    // 保持最新在前（liveEvents 同序），有界
    while (m_liveList->count() > EventsFeed::kMaxLiveEvents) {
        delete m_liveList->takeItem(m_liveList->count() - 1);
    }
}

void EventsPage::runQuery()
{
    const QString deviceId = m_deviceCombo->currentData().toString();
    if (deviceId.isEmpty())
        return;
    EventQuery q;
    q.deviceId = deviceId;
    q.fromUtcMs = m_fromEdit->dateTime().toMSecsSinceEpoch();
    q.toUtcMs = m_toEdit->dateTime().toMSecsSinceEpoch();
    const QVariant typeData = m_typeFilter->currentData();
    if (typeData.isValid() && !typeData.toString().isEmpty())
        q.typeFilter.append(typeData.toString());

    m_cursorStack.clear();
    m_cursorIdStack.clear();
    m_cursorStack.append(std::nullopt);
    m_cursorIdStack.append(std::nullopt);
    m_tableOverlay->showText(QStringLiteral("查询中…"), theme::c(theme::kTextSecondary));
    m_eventsSeq = m_svc.history.requestEvents(q);
    refreshPaginationLabel(false);
}

void EventsPage::nextPage()
{
    if (m_cursorStack.isEmpty() || !m_hasMore)
        return;
    EventQuery q;
    q.deviceId = m_deviceCombo->currentData().toString();
    q.fromUtcMs = m_fromEdit->dateTime().toMSecsSinceEpoch();
    q.toUtcMs = m_toEdit->dateTime().toMSecsSinceEpoch();
    const QVariant typeData = m_typeFilter->currentData();
    if (typeData.isValid() && !typeData.toString().isEmpty())
        q.typeFilter.append(typeData.toString());
    q.cursorUtcMs = m_cursorStack.last();
    q.cursorId = m_cursorIdStack.last();
    m_cursorStack.append(m_cursorStack.last());
    m_cursorIdStack.append(m_cursorIdStack.last());
    m_tableOverlay->showText(QStringLiteral("查询中…"), theme::c(theme::kTextSecondary));
    m_eventsSeq = m_svc.history.requestEvents(q);
    refreshPaginationLabel(false);
}

void EventsPage::prevPage()
{
    if (m_cursorStack.size() <= 1)
        return;
    m_cursorStack.removeLast();
    m_cursorIdStack.removeLast();
    EventQuery q;
    q.deviceId = m_deviceCombo->currentData().toString();
    q.fromUtcMs = m_fromEdit->dateTime().toMSecsSinceEpoch();
    q.toUtcMs = m_toEdit->dateTime().toMSecsSinceEpoch();
    const QVariant typeData = m_typeFilter->currentData();
    if (typeData.isValid() && !typeData.toString().isEmpty())
        q.typeFilter.append(typeData.toString());
    if (m_cursorStack.last().has_value()) {
        q.cursorUtcMs = m_cursorStack.last();
        q.cursorId = m_cursorIdStack.last();
    }
    m_tableOverlay->showText(QStringLiteral("查询中…"), theme::c(theme::kTextSecondary));
    m_eventsSeq = m_svc.history.requestEvents(q);
    refreshPaginationLabel(false);
}

void EventsPage::refreshPaginationLabel(bool hasMore)
{
    const int page = qMax(0, m_cursorStack.size() - 1);
    m_pageLabel->setText(QStringLiteral("第 %1 页 · 每页 ≤ %2 行")
                             .arg(page + 1)
                             .arg(kDefaultPageLimit));
    m_prevButton->setEnabled(m_cursorStack.size() > 1);
    m_nextButton->setEnabled(hasMore);
}

} // namespace sio
