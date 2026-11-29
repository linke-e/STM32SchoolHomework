// PageFeedback.cpp — 见头文件。
#include "presentation/widgets/PageFeedback.h"

#include <QEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QTableWidgetItem>
#include <QVariant>

namespace sio {
namespace ui {

QColor severityColor(const QString& severity)
{
    if (severity == QLatin1String("error"))
        return QColor(0xc0, 0x2c, 0x2c);
    if (severity == QLatin1String("warning"))
        return QColor(0xc8, 0x7a, 0x0a);
    return QColor(0x2f, 0x6f, 0x3f);
}

QColor deviceStateColor(const QString& state)
{
    if (state == QLatin1String("online"))
        return QColor(0x1e, 0x8e, 0x3e);
    if (state == QLatin1String("offline"))
        return QColor(0xc0, 0x2c, 0x2c);
    return QColor(0x8a, 0x94, 0xa0);
}

QString deviceStateText(const QString& state)
{
    if (state == QLatin1String("online"))
        return QStringLiteral("在线");
    if (state == QLatin1String("offline"))
        return QStringLiteral("离线");
    return QStringLiteral("未知");
}

QColor commandStatusColor(const QString& status)
{
    if (status == QLatin1String("success"))
        return QColor(0x1e, 0x8e, 0x3e);
    if (status == QLatin1String("pending"))
        return QColor(0x1f, 0x6f, 0xeb);
    if (status == QLatin1String("timeout"))
        return QColor(0xc8, 0x7a, 0x0a);
    // rejected / error 归并"失败"（红），细节保留 tooltip/详情
    return QColor(0xc0, 0x2c, 0x2c);
}

QString commandStatusText(const QString& status)
{
    if (status == QLatin1String("pending"))
        return QStringLiteral("等待中");
    if (status == QLatin1String("success"))
        return QStringLiteral("成功");
    if (status == QLatin1String("timeout"))
        return QStringLiteral("超时");
    if (status == QLatin1String("rejected") || status == QLatin1String("error"))
        return QStringLiteral("失败"); // 归并展示；error_code 细节进 tooltip/详情
    return status;
}

void styleStatusItem(QTableWidgetItem* item, const QString& status,
                     const QString& tooltipSuffix)
{
    if (!item)
        return;
    item->setText(commandStatusText(status));
    item->setForeground(commandStatusColor(status));
    QString tip = QStringLiteral("status=%1").arg(status);
    if (!tooltipSuffix.isEmpty())
        tip += QStringLiteral(" · ") + tooltipSuffix;
    item->setToolTip(tip);
}

// ---------------------------------------------------------------- OverlayLabel

OverlayLabel::OverlayLabel(QWidget* host)
    : QLabel(host)
    , m_host(host)
{
    setAlignment(Qt::AlignCenter);
    setWordWrap(true);
    setVisible(false);
    if (m_host)
        m_host->installEventFilter(this);
}

void OverlayLabel::showText(const QString& text, const QColor& color)
{
    setText(text);
    setStyleSheet(
        QStringLiteral("background: rgba(255,255,255,190); color: %1; "
                       "font-size: 12pt; padding: 8px;")
            .arg(color.name()));
    refit();
    raise();
    setVisible(true);
}

void OverlayLabel::hideOverlay()
{
    setVisible(false);
}

void OverlayLabel::refit()
{
    if (m_host)
        setGeometry(m_host->rect());
}

void OverlayLabel::showEvent(QShowEvent* event)
{
    QLabel::showEvent(event);
    // 宿主在隐藏期间的 resize 事件不同步派发到子覆盖层——首次显示时重排。
    refit();
}

bool OverlayLabel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_host && event->type() == QEvent::Resize) {
        auto* rev = static_cast<QResizeEvent*>(event);
        Q_UNUSED(rev);
        refit();
    }
    return QLabel::eventFilter(watched, event);
}

} // namespace ui
} // namespace sio
