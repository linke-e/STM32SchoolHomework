// MainWindow.cpp — 见头文件。
#include "presentation/MainWindow.h"

#include "business/AppContext.h"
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
    statusBar()->showMessage(
        QStringLiteral("数据路径：%1")
            .arg(QFileInfo(m_ctx.config().databasePath).absolutePath()));
}

void MainWindow::showStatusMessage(const QString& message, bool isError)
{
    // 错误文本可能很长 → 截断显示，全文进 tooltip + 日志（Logger 已有）
    const QString elided = fontMetrics().elidedText(message, Qt::ElideMiddle, 620);
    m_errorLabel->setText(elided);
    m_errorLabel->setStyleSheet(isError ? QStringLiteral("color:#c02c2c;")
                                        : QStringLiteral("color:#6b7786;"));
    m_errorLabel->setToolTip(message);
}

} // namespace sio
