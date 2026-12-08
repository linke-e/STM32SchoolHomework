// CommandsPage.cpp — 见头文件。
#include "presentation/pages/CommandsPage.h"

#include "business/PageServices.h"
#include "business/CommandService.h"
#include "business/DeviceRegistry.h"
#include "business/MetricCatalog.h"
#include "business/Validation.h"
#include "presentation/widgets/PageFeedback.h"
#include "presentation/theme/Theme.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace sio {

CommandsPage::CommandsPage(const PageServices& svc, QWidget* parent)
    : QWidget(parent)
    , m_svc(svc)
{
    buildUi();

    connect(&m_svc.devices, &DeviceRegistry::summariesChanged, this,
            [this]() { rebuildDeviceList(); });
    connect(&m_svc.commands, &CommandService::commandUpdated, this,
            [this](const QString& commandId) {
                m_currentFocusId = commandId;
                refreshCurrentCard();
                refreshSendGate();
                refreshHistoryTable();
            });
    connect(&m_svc.commands, &CommandService::lateResponse, this,
            [this](const QString& commandId, const QString& heldStatus,
                   const QString& lateResult, const QString& lateMessage) {
                // 迟到响应提示（终态保持；API_USAGE §5.5）
                refreshCurrentCard();
                QMessageBox::information(
                    this, QStringLiteral("迟到响应"),
                    QStringLiteral("命令 %1 已处于终态“%2”，之后收到迟到响应"
                                   "（result=%3，%4）——终态保持不变。")
                        .arg(commandId, ui::commandStatusText(heldStatus),
                             lateResult, lateMessage));
            });
    connect(&m_svc.connection, &ConnectionState::changed, this,
            [this](bool) { refreshSendGate(); });
    connect(&m_svc.telemetry, &TelemetryMonitor::deviceStateChanged, this,
            [this](const QString&) { refreshSendGate(); });
    // 历史查询回填（AppContext 已把结果登记进 CommandService；此处重渲染）
    connect(&m_svc.history, &HistoryService::commandsReady, this,
            [this](int requestId, const CommandsResult& result) {
                if (requestId != m_historySeq || !result.ok)
                    return;
                refreshHistoryTable();
            });

    // pending 卡的耗时刷新
    m_elapsedTimer = new QTimer(this);
    m_elapsedTimer->setInterval(500);
    connect(m_elapsedTimer, &QTimer::timeout, this,
            [this]() { refreshCurrentCard(); });
    m_elapsedTimer->start();

    rebuildDeviceList();
    refreshSendGate();
    refreshHistoryTable();
}

void CommandsPage::buildUi()
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);

    // ---- 发送区 ----
    auto* sendRow = new QHBoxLayout();
    m_deviceCombo = new QComboBox(this);
    m_deviceCombo->setMinimumWidth(200);
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this,
            [this](int) {
                refreshSendGate();
                refreshCurrentCard();
            });

    m_intervalSpin = new QSpinBox(this);
    m_intervalSpin->setRange(kSamplingIntervalMinMs, kSamplingIntervalMaxMs);
    m_intervalSpin->setSingleStep(500);
    m_intervalSpin->setValue(kSamplingIntervalDefaultMs);
    m_intervalSpin->setSuffix(QStringLiteral(" ms"));
    m_intervalSpin->setGroupSeparatorShown(true);
    m_intervalSpin->setToolTip(
        QStringLiteral("set_sampling_interval.interval_ms：2000–3600000 ms"
                       "（MQTT §8 白名单；含端点）"));

    for (int preset : { 2000, 5000, 10000, 30000, 60000, 300000 }) {
        auto* btn = new QPushButton(QStringLiteral("%1").arg(preset), this);
        btn->setToolTip(QStringLiteral("预设 %1 ms").arg(preset));
        connect(btn, &QPushButton::clicked, this,
                [this, preset]() { m_intervalSpin->setValue(preset); });
        sendRow->addWidget(btn);
    }

    m_sendButton = new QPushButton(QStringLiteral("发送命令"), this);
    m_sendButton->setObjectName(QStringLiteral("primaryButton"));
    connect(m_sendButton, &QPushButton::clicked, this, [this]() {
        const QString deviceId = selectedDevice();
        const int interval = m_intervalSpin->value();
        const auto outcome = m_svc.commands.sendSamplingInterval(deviceId, interval);
        if (!outcome.ok) {
            QMessageBox::warning(this, QStringLiteral("无法发送"),
                                 CommandService::sendCheckText(outcome.failure));
            return;
        }
        refreshSendGate();
    });

    sendRow->addWidget(new QLabel(QStringLiteral("设备"), this));
    sendRow->addWidget(m_deviceCombo);
    sendRow->addWidget(new QLabel(QStringLiteral("采集周期"), this));
    sendRow->addWidget(m_intervalSpin);
    sendRow->addStretch(1);
    sendRow->addWidget(m_sendButton);
    layout->addLayout(sendRow);

    m_gateReason = new QLabel(QString(), this);
    m_gateReason->setObjectName(QStringLiteral("gateReason"));
    m_gateReason->setProperty("gate", QStringLiteral("warn"));
    layout->addWidget(m_gateReason);

    // ---- 当前命令卡 ----
    {
        auto* frame = new QFrame(this);
        frame->setObjectName(QStringLiteral("cardFrame"));
        auto* cardLayout = new QVBoxLayout(frame);
        cardLayout->setContentsMargins(16, 8, 16, 8);
        m_cardTitle = new QLabel(QStringLiteral("当前命令：无"), frame);
        m_cardTitle->setObjectName(QStringLiteral("cardTitle"));
        m_cardDetail = new QLabel(QString(), frame);
        m_cardDetail->setWordWrap(true);
        m_cardDetail->setObjectName(QStringLiteral("cardSub"));
        cardLayout->addWidget(m_cardTitle);
        cardLayout->addWidget(m_cardDetail);
        layout->addWidget(frame);
    }

    // ---- 历史表 ----
    auto* historyRow = new QHBoxLayout();
    auto* historyTitle = new QLabel(QStringLiteral("命令历史"), this);
    historyTitle->setObjectName(QStringLiteral("pageTitle"));
    historyRow->addWidget(historyTitle);
    historyRow->addStretch(1);
    historyRow->addWidget(new QLabel(QStringLiteral("状态过滤"), this));
    m_statusFilter = new QComboBox(this);
    m_statusFilter->addItems(QStringList()
                             << QStringLiteral("全部")
                             << QStringLiteral("pending")
                             << QStringLiteral("success")
                             << QStringLiteral("rejected")
                             << QStringLiteral("error")
                             << QStringLiteral("timeout"));
    connect(m_statusFilter, &QComboBox::currentIndexChanged, this,
            [this](int) { refreshHistoryTable(); });
    historyRow->addWidget(m_statusFilter);
    layout->addLayout(historyRow);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(7);
    m_table->setHorizontalHeaderLabels(QStringList()
                                       << QStringLiteral("发起时间（UTC）")
                                       << QStringLiteral("设备")
                                       << QStringLiteral("command_id")
                                       << QStringLiteral("命令")
                                       << QStringLiteral("状态")
                                       << QStringLiteral("error_code")
                                       << QStringLiteral("消息"));
    m_table->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Stretch);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    theme::styleTable(m_table);
    m_tableOverlay = new ui::OverlayLabel(m_table);
    layout->addWidget(m_table, 1);

    auto* hint = new QLabel(
        QStringLiteral("超时判定：自发布起 %1 ms（Qt 本地，必须 > ESP 最坏预算 4200 ms）；"
                       "迟到响应只提示不改终态。")
            .arg(m_svc.configOf().commandTimeoutMs),
        this);
    hint->setObjectName(QStringLiteral("hintLabel"));
    layout->addWidget(hint);
}

void CommandsPage::rebuildDeviceList()
{
    const QString previous = selectedDevice();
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
    refreshSendGate();
}

QString CommandsPage::selectedDevice() const
{
    return m_deviceCombo->currentData().toString();
}

void CommandsPage::refreshSendGate()
{
    const QString deviceId = selectedDevice();
    if (deviceId.isEmpty()) {
        m_sendButton->setEnabled(false);
        m_gateReason->setText(QStringLiteral("暂无设备——无法发送命令"));
        return;
    }
    const auto check = m_svc.commands.checkSendable(
        deviceId, m_intervalSpin->value());
    const bool ok = check == CommandService::SendCheck::Ok;
    m_sendButton->setEnabled(ok);
    m_gateReason->setText(ok ? QStringLiteral("就绪。")
                             : CommandService::sendCheckText(check));
    theme::setPropertyState(m_gateReason, "gate",
                            ok ? QStringLiteral("ok") : QStringLiteral("warn"));
    m_sendButton->setToolTip(ok ? QString()
                                : CommandService::sendCheckText(check));
}

void CommandsPage::refreshCurrentCard()
{
    // 聚焦该设备最近一条会话内记录（pending 优先；否则最新 commandUpdated）
    const QString deviceId = selectedDevice();
    const CommandUiRecord* focus = m_svc.commands.record(m_currentFocusId);
    if (!focus || focus->deviceId != deviceId) {
        // 回退：该设备最新记录
        qint64 newest = -1;
        for (auto it = m_svc.commands.records().cbegin();
             it != m_svc.commands.records().cend(); ++it) {
            if (it->deviceId != deviceId)
                continue;
            const qint64 t = it->sentAtUtcMs;
            if (t > newest) {
                newest = t;
                focus = &it.value();
            }
        }
    }
    if (!focus) {
        m_cardTitle->setText(QStringLiteral("当前命令：无"));
        m_cardDetail->setText(QString());
        return;
    }

    const QString statusText = ui::commandStatusText(focus->status);
    QString title = QStringLiteral("当前命令：%1 · 状态：%2")
                        .arg(focus->command, statusText);
    if (focus->status == QLatin1String("pending")) {
        const qint64 elapsed =
            QDateTime::currentMSecsSinceEpoch() - focus->sentAtUtcMs;
        title += QStringLiteral(" · 已等待 %1")
                     .arg(Validation::formatElapsedMs(elapsed));
    }
    if (focus->late)
        title += QStringLiteral(" · 迟到响应已收到（终态保持）");
    m_cardTitle->setText(title);
    // 状态以文字+颜色双通道呈现；等待中/超时同为警告色（见 theme.qss）
    const QString cmdState =
        focus->status == QLatin1String("pending")   ? QStringLiteral("pending")
        : focus->status == QLatin1String("success") ? QStringLiteral("success")
        : focus->status == QLatin1String("timeout") ? QStringLiteral("timeout")
                                                    : QStringLiteral("fail");
    theme::setPropertyState(m_cardTitle, "cmdState", cmdState);

    // 详情：command_id + error_code 细节（error 归并展示但细节保留于此）
    QStringList detail;
    detail << QStringLiteral("command_id=%1").arg(focus->commandId);
    detail << QStringLiteral("发起 %1（UTC）")
                  .arg(Validation::formatUtcMs(focus->sentAtUtcMs));
    if (focus->completedAtUtcMs.has_value())
        detail << QStringLiteral("完成 %1（UTC）")
                      .arg(Validation::formatUtcMs(*focus->completedAtUtcMs));
    if (focus->errorCode != 0)
        detail << QStringLiteral("error_code=%1（%2）")
                      .arg(focus->errorCode)
                      .arg(MetricCatalog::errorCodeLabel(focus->errorCode));
    if (!focus->message.isEmpty())
        detail << focus->message;
    if (!focus->applied.isEmpty()) {
        QStringList kv;
        for (auto ait = focus->applied.cbegin(); ait != focus->applied.cend(); ++ait)
            kv << QStringLiteral("%1=%2").arg(ait.key(), ait.value().toString());
        detail << QStringLiteral("applied: %1").arg(kv.join(QStringLiteral(", ")));
    }
    if (!focus->lateNote.isEmpty())
        detail << focus->lateNote;
    m_cardDetail->setText(detail.join(QStringLiteral("　")));
}

void CommandsPage::refreshHistoryTable()
{
    const QString deviceId = selectedDevice();
    m_table->setRowCount(0);
    if (deviceId.isEmpty()) {
        m_tableOverlay->showText(QStringLiteral("暂无设备"),
                                 theme::c(theme::kTextSecondary));
        return;
    }

    // 历史：DB 查询（工作线程）+ 会话内跟踪记录合并展示。
    // DB 查询条件：时间范围取"近 7 天"（命令历史体量小，单页 1000 足够）。
    qint64 fromMs = QDateTime::currentMSecsSinceEpoch() - 7 * 24 * 3600 * 1000LL;
    CommandQuery q;
    q.deviceId = deviceId;
    q.fromUtcMs = fromMs;
    q.toUtcMs = QDateTime::currentMSecsSinceEpoch();
    const QString filter = m_statusFilter->currentIndex() == 0
                               ? QString()
                               : m_statusFilter->currentText();
    q.statusFilter = filter;
    m_historySeq = m_svc.history.requestCommands(q);

    // 会话内跟踪记录（含 pending——DB 行在响应后才迁移，实时卡必须来自内存）
    const auto& records = m_svc.commands.records();
    for (auto it = records.cbegin(); it != records.cend(); ++it) {
        const CommandUiRecord& r = it.value();
        if (r.deviceId != deviceId)
            continue;
        if (!filter.isEmpty() && r.status != filter)
            continue;
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        m_table->setItem(row, 0,
                         new QTableWidgetItem(Validation::formatUtcMs(r.sentAtUtcMs)));
        m_table->setItem(row, 1, new QTableWidgetItem(r.deviceId));
        m_table->setItem(row, 2, new QTableWidgetItem(r.commandId));
        m_table->setItem(row, 3, new QTableWidgetItem(r.command));
        auto* statusItem = new QTableWidgetItem();
        ui::styleStatusItem(statusItem, r.status,
                            r.errorCode != 0
                                ? QStringLiteral("error_code=%1（%2）")
                                      .arg(r.errorCode)
                                      .arg(MetricCatalog::errorCodeLabel(r.errorCode))
                                : QString());
        if (r.late)
            statusItem->setText(statusItem->text() + QStringLiteral(" *"));
        m_table->setItem(row, 4, statusItem);
        m_table->setItem(row, 5,
                         new QTableWidgetItem(r.errorCode == 0
                                                  ? QStringLiteral("—")
                                                  : QString::number(r.errorCode)));
        QString msg = r.message;
        if (r.late && !r.lateNote.isEmpty())
            msg += QStringLiteral("（%1）").arg(r.lateNote);
        m_table->setItem(row, 6, new QTableWidgetItem(msg));
    }
    if (m_table->rowCount() == 0)
        m_tableOverlay->showText(QStringLiteral("暂无命令记录"),
                                 theme::c(theme::kTextSecondary));
    else
        m_tableOverlay->hideOverlay();
}

} // namespace sio
