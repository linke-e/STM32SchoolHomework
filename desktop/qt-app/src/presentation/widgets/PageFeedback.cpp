// PageFeedback.cpp — 见头文件。
#include "presentation/widgets/PageFeedback.h"

#include "presentation/theme/Theme.h"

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
        return theme::c(theme::kError);
    if (severity == QLatin1String("warning"))
        return theme::c(theme::kWarning);
    return theme::c(theme::kSuccess); // info
}

QColor deviceStateColor(const QString& state)
{
    if (state == QLatin1String("online"))
        return theme::c(theme::kSuccess);
    if (state == QLatin1String("offline"))
        return theme::c(theme::kError);
    return theme::c(theme::kTextSecondary);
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
        return theme::c(theme::kSuccess);
    if (status == QLatin1String("pending"))
        return theme::c(theme::kWarning);
    if (status == QLatin1String("timeout"))
        return theme::c(theme::kWarning); // 与等待中同色，靠文字区分（T-04R）
    // rejected / error 归并"失败"（红），细节保留 tooltip/详情
    return theme::c(theme::kError);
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
    // 底色/字号/内边距由 theme.qss 的 OverlayLabel 规则提供；此处只覆盖
    // 传入的文字颜色（状态语义色）。
    setStyleSheet(QStringLiteral("color: %1;").arg(color.name()));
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
