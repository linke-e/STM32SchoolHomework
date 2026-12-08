// MainWindow.cpp — 见头文件。
#include "presentation/MainWindow.h"

#include "business/AppContext.h"
#include "infrastructure/diagnostics/IngestStats.h"
#include "presentation/pages/CommandsPage.h"
#include "presentation/pages/DashboardPage.h"
#include "presentation/pages/DevicesPage.h"
#include "presentation/pages/EventsPage.h"
#include "presentation/pages/HistoryPage.h"
#include "presentation/pages/SettingsPage.h"

#include <QDateTime>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

namespace sio {

MainWindow::MainWindow(AppContext& ctx, QWidget* parent)
    : QMainWindow(parent)
    , m_ctx(ctx)
{
    setWindowTitle(QStringLiteral("STM32 物联网数据采集上位机"));
    resize(1180, 760);
    buildUi();

    connect(&ctx.connectionState(), &ConnectionState::changed, this,
            [this](bool up) {
                m_connLabel->setText(
                    up ? QStringLiteral("● Broker 已连接")
                       : QStringLiteral("● Broker 未连接（自动重连中）"));
                m_connLabel->setStyleSheet(
                    up ? QStringLiteral("color:#1e8e3e; font-weight:600;")
                       : QStringLiteral("color:#c02c2c; font-weight:600;"));
            });
    connect(&ctx.connectionState(), &ConnectionState::errorOccurred, this,
            [this](const AppError& error) {
                showStatusMessage(error.toString(), true);
            });

    // 初始连接状态（initialize 可能已连接）
    const bool up = ctx.brokerConnected();
    m_connLabel->setText(up ? QStringLiteral("● Broker 已连接")
                            : QStringLiteral("● Broker 未连接（自动重连中）"));
    m_connLabel->setStyleSheet(
        up ? QStringLiteral("color:#1e8e3e; font-weight:600;")
           : QStringLiteral("color:#c02c2c; font-weight:600;"));

    // CR-T03-7：接收/丢弃/入库计数常驻状态栏（1 s 刷新）。用途：区分
    // 「没收到 / 收到被丢弃 / 写库失败」——2026-12-07 那次「在线但不入库」
    // 现场无法区分这三类。跨归属改动（presentation）：Agent 04 复核通过
    //（2026-12-08）——addPermanentWidget 右侧不被临时消息遮蔽；IngestStats
    // 为纯原子快照（1 Hz UI 线程轮询，无阻塞无跨线程违规）；分层注记：
    // presentation 直读 diagnostics 属 00 批准的 CR-T03-7 诊断例外（只读、
    // 非 MQTT/SQL），后续如扩展计数优先改走业务层。
    m_statsTimer = new QTimer(this);
    m_statsTimer->setInterval(1000);
    connect(m_statsTimer, &QTimer::timeout, this, &MainWindow::updateIngestStats);
    m_statsTimer->start();
    updateIngestStats();
}

void MainWindow::updateIngestStats()
{
    const IngestStatsSnapshot s = IngestStats::instance().snapshot();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QString text = QStringLiteral("收 %1 · 丢弃 %2 · 入库 %3 条/%4 行 · 失败 %5")
                       .arg(s.received)
                       .arg(s.droppedValidation + s.droppedDuplicate)
                       .arg(s.ingestedMessages)
                       .arg(s.ingestedRows)
                       .arg(s.ingestFailed);
    if (IngestStats::instance().ingestStalled(now, 120000)) {
        const qint64 idle = (s.lastIngestOkUtcMs > 0
                                 ? now - s.lastIngestOkUtcMs
                                 : now - s.firstReceiveUtcMs)
                            / 1000;
        text += QStringLiteral(" · ⚠ 已 %1 秒无入库").arg(idle);
        m_statsLabel->setStyleSheet(QStringLiteral("color:#c02c2c; font-weight:600;"));
    } else {
        // 与状态栏次级文案同一色板（原 #555 与全局 #6b7786 不一致，复核时统一）
        m_statsLabel->setStyleSheet(QStringLiteral("color:#6b7786;"));
    }
    m_statsLabel->setText(text);
    const auto fmt = [](qint64 ms) {
        return ms > 0 ? QDateTime::fromMSecsSinceEpoch(ms).toString(
                            QStringLiteral("HH:mm:ss"))
                      : QStringLiteral("—");
    };
    m_statsLabel->setToolTip(
        QStringLiteral("最近收到：%1\n最近成功入库：%2\n最近入库失败：%3\n"
                       "连续失败：%4\n丢弃明细：校验 %5 / 重复 %6")
            .arg(fmt(s.lastReceiveUtcMs), fmt(s.lastIngestOkUtcMs),
                 fmt(s.lastIngestFailUtcMs))
            .arg(s.consecutiveIngestFailures)
            .arg(s.droppedValidation)
            .arg(s.droppedDuplicate));
}

void MainWindow::buildUi()
{
    auto* central = new QWidget(this);
    auto* layout = new QHBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // ---- 左侧导航 ----
    m_nav = new QListWidget(central);
    m_nav->setFixedWidth(168);
    m_nav->setObjectName(QStringLiteral("navList"));
    const QStringList entries = {
        QStringLiteral("仪表盘"),
        QStringLiteral("设备"),
        QStringLiteral("历史数据"),
        QStringLiteral("命令"),
        QStringLiteral("事件/告警"),
        QStringLiteral("设置"),
    };
    m_nav->addItems(entries);
    m_nav->setCurrentRow(0);
    m_nav->setStyleSheet(QStringLiteral(
        "QListWidget { background:#1f2937; color:#cfd8e3; border:none; "
        "font-size: 11pt; outline: 0; }"
        "QListWidget::item { height: 44px; padding-left: 16px; }"
        "QListWidget::item:selected { background:#1f6feb; color:white; }"));

    // ---- 页面栈（页面依赖 = PageServices；不触达装配根） ----
    const PageServices svc = m_ctx.services();
    m_pages = new QStackedWidget(central);
    m_pages->addWidget(new DashboardPage(svc, m_pages)); // 0
    m_pages->addWidget(new DevicesPage(svc, m_pages));   // 1
    m_pages->addWidget(new HistoryPage(svc, m_pages));   // 2
    m_pages->addWidget(new CommandsPage(svc, m_pages));  // 3
    m_pages->addWidget(new EventsPage(svc, m_pages));    // 4
    m_pages->addWidget(new SettingsPage(svc, m_pages));  // 5

    connect(m_nav, &QListWidget::currentRowChanged, m_pages,
            &QStackedWidget::setCurrentIndex);

    layout->addWidget(m_nav);
    layout->addWidget(m_pages, 1);
    setCentralWidget(central);

    // ---- 状态栏 ----
    m_connLabel = new QLabel(QStringLiteral("● 初始化…"), this);
    m_errorLabel = new QLabel(QString(), this);
    m_errorLabel->setStyleSheet(QStringLiteral("color:#c02c2c;"));
    statusBar()->addWidget(m_connLabel);
    statusBar()->addWidget(m_errorLabel, 1);
    m_statsLabel = new QLabel(this); // CR-T03-7：接收/丢弃/入库计数（04 复核通过）
    m_statsLabel->setObjectName(QStringLiteral("ingestStats"));
    statusBar()->addPermanentWidget(m_statsLabel);
    // 数据路径：临时消息（10 s 自动清除）。注意 Qt 语义——临时消息会遮蔽
    // addWidget 加入的普通控件（connLabel/errorLabel），超时 0 会**永久**遮蔽
    // （此前未设超时，M2 起连接指示一直不可见，2026-12-08 复核时修正）；
    // 永久区（m_statsLabel）不受临时消息影响。
    statusBar()->showMessage(
        QStringLiteral("数据路径：%1")
            .arg(QFileInfo(m_ctx.config().databasePath).absolutePath()),
        10000);
}

void MainWindow::showStatusMessage(const QString& message, bool isError)
{
    // 错误文本可能很长 → 截断显示，全文进 tooltip + 日志（Logger 已有）
    const QString elided = fontMetrics().elidedText(message, Qt::ElideMiddle, 620);
    if (isError)
        statusBar()->clearMessage(); // 立即清除临时消息，避免错误行被其遮蔽
    m_errorLabel->setText(elided);
    m_errorLabel->setStyleSheet(isError ? QStringLiteral("color:#c02c2c;")
                                        : QStringLiteral("color:#6b7786;"));
    m_errorLabel->setToolTip(message);
}

} // namespace sio
