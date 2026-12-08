// LineChartWidget.cpp — 见头文件。
#include "presentation/widgets/LineChartWidget.h"

#include "presentation/theme/Theme.h"

#include <QDateTime>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace sio {

namespace {
constexpr int kMarginLeft = 52;
constexpr int kMarginRight = 14;
constexpr int kMarginTop = 26;
constexpr int kMarginBottom = 24;

// "nice" 刻度步长（1/2/5 × 10^n）。
double niceStep(double span, int targetTicks)
{
    if (span <= 0)
        return 1.0;
    const double raw = span / qMax(1, targetTicks);
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    const double norm = raw / mag;
    double factor = 1.0;
    if (norm >= 5.0)
        factor = 5.0;
    else if (norm >= 2.0)
        factor = 2.0;
    return factor * mag;
}

QString xTickLabel(qint64 ms, qint64 spanMs)
{
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(ms);
    if (spanMs >= 48 * 3600 * 1000LL)
        return dt.toString(QStringLiteral("MM-dd HH:mm"));
    return dt.toString(QStringLiteral("HH:mm:ss"));
}
} // namespace

LineChartWidget::LineChartWidget(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setMinimumHeight(120);
    m_lineColor = theme::c(theme::kPrimary); // 第一条曲线 = 主色（§3）
}

void LineChartWidget::setTitle(const QString& title)
{
    m_title = title;
    update();
}

void LineChartWidget::setUnit(const QString& unit)
{
    m_unit = unit;
    update();
}

void LineChartWidget::setLineColor(const QColor& color)
{
    m_lineColor = color;
    update();
}

void LineChartWidget::setPlaceholderText(const QString& text)
{
    m_placeholder = text;
    update();
}

void LineChartWidget::setSamples(const QVector<QPointF>& points)
{
    m_points = points;
    // 输入以时间升序为绘制前提（x0 = 首点）；历史页系列按 DESC 返回（新→旧），
    // 此处统一排序（≤kMaxPageLimit 点，开销可忽略），避免 span ≤ 0 渲染退化。
    std::sort(m_points.begin(), m_points.end(),
              [](const QPointF& a, const QPointF& b) { return a.x() < b.x(); });
    update();
}

void LineChartWidget::clear()
{
    m_points.clear();
    update();
}

void LineChartWidget::setWindowRange(qint64 fromUtcMs, qint64 toUtcMs)
{
    m_windowFromMs = fromUtcMs;
    m_windowToMs = toUtcMs;
    m_hasWindow = true;
    update();
}

void LineChartWidget::resetWindowRange()
{
    m_hasWindow = false;
    update();
}

// ---------------------------------------------------------------- 纯函数

QVector<LineChartWidget::Segment> LineChartWidget::buildSegments(
    const QVector<QPointF>& points)
{
    QVector<Segment> out;
    int start = -1;
    for (int i = 0; i < points.size(); ++i) {
        const bool valid = !std::isnan(points[i].y());
        if (valid && start < 0)
            start = i;
        if ((!valid || i == points.size() - 1) && start >= 0) {
            const int end = valid ? i : i - 1;
            if (end >= start)
                out.append(Segment{ start, end });
            start = -1;
        }
    }
    return out;
}

QPair<double, double> LineChartWidget::yRangeFor(const QVector<QPointF>& points)
{
    double lo = 0.0;
    double hi = 0.0;
    bool any = false;
    for (const QPointF& p : points) {
        if (std::isnan(p.y()))
            continue;
        if (!any) {
            lo = hi = p.y();
            any = true;
        } else {
            lo = qMin(lo, p.y());
            hi = qMax(hi, p.y());
        }
    }
    if (!any)
        return { 0.0, 1.0 };
    if (lo == hi)
        return { lo - 1.0, hi + 1.0 };
    const double pad = (hi - lo) * 0.05;
    return { lo - pad, hi + pad };
}

QVector<QPointF> LineChartWidget::decimate(const QVector<QPointF>& points,
                                           int maxColumns)
{
    if (maxColumns <= 0 || points.size() <= maxColumns)
        return points;
    QVector<QPointF> out;
    out.reserve(maxColumns * 2);
    const double cols = double(maxColumns);
    const double x0 = points.first().x();
    const double x1 = points.last().x();
    const double span = x1 - x0;
    if (span <= 0)
        return points;

    int col = -1;
    int minIdx = -1;
    int maxIdx = -1;
    auto flushColumn = [&]() {
        if (minIdx >= 0 && maxIdx >= 0) {
            if (minIdx < maxIdx) {
                out.append(points[minIdx]);
                out.append(points[maxIdx]);
            } else {
                out.append(points[maxIdx]);
                out.append(points[minIdx]);
            }
        }
        minIdx = maxIdx = -1;
    };
    for (int i = 0; i < points.size(); ++i) {
        const int c = int((points[i].x() - x0) / span * (cols - 1.0));
        if (c != col) {
            flushColumn();
            col = c;
        }
        if (std::isnan(points[i].y()))
            continue; // 无效样本不参与 min/max（列仍推进，产生间隙）
        if (minIdx < 0 || points[i].y() < points[minIdx].y())
            minIdx = i;
        if (maxIdx < 0 || points[i].y() > points[maxIdx].y())
            maxIdx = i;
    }
    flushColumn();
    return out;
}

// ---------------------------------------------------------------- 绘制

QRectF LineChartWidget::plotRect() const
{
    return QRectF(kMarginLeft, kMarginTop,
                  width() - kMarginLeft - kMarginRight,
                  height() - kMarginTop - kMarginBottom);
}

void LineChartWidget::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    // 背景
    painter.fillRect(rect(), theme::c(theme::kWindow));
    const QRectF plot = plotRect();
    painter.fillRect(plot, theme::c(theme::kCard));
    painter.setPen(theme::c(theme::kBorder));
    painter.drawRect(plot.adjusted(0, 0, -1, -1));

    // 标题 + 单位（单位恒显示）
    painter.setPen(theme::c(theme::kText));
    painter.drawText(QRectF(0, 4, width() - kMarginRight, 18),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     m_title.isEmpty() ? QStringLiteral("曲线") : m_title);
    painter.setPen(theme::c(theme::kTextSecondary));
    painter.drawText(QRectF(0, 4, width() - kMarginRight, 18),
                     Qt::AlignRight | Qt::AlignVCenter,
                     m_unit.isEmpty() ? QString()
                                      : QStringLiteral("单位：%1").arg(m_unit));

    // 窗口过滤
    QVector<QPointF> visible;
    if (m_hasWindow) {
        for (const QPointF& p : m_points)
            if (p.x() >= m_windowFromMs && p.x() <= m_windowToMs)
                visible.append(p);
    } else {
        visible = m_points;
    }

    if (visible.isEmpty()) {
        painter.setPen(theme::c(theme::kTextSecondary));
        painter.drawText(plot, Qt::AlignCenter,
                         m_placeholder.isEmpty() ? QStringLiteral("暂无数据")
                                                 : m_placeholder);
        return;
    }

    const double x0 = visible.first().x();
    const double x1 = visible.last().x();
    const double span = x1 > x0 ? x1 - x0 : 1.0;
    const auto yr = yRangeFor(visible);
    const double yLo = yr.first;
    const double yHi = yr.second;
    const double ySpan = yHi - yLo;

    // y 轴刻度
    painter.setPen(theme::c(theme::kTextSecondary));
    QFont small = font();
    small.setPointSizeF(font().pointSizeF() - 1);
    painter.setFont(small);
    const double yStep = niceStep(ySpan, 4);
    for (double v = std::ceil(yLo / yStep) * yStep; v <= yHi; v += yStep) {
        const double frac = (v - yLo) / ySpan;
        const double py = plot.bottom() - frac * plot.height();
        painter.setPen(theme::c(theme::kBorder));
        painter.drawLine(QPointF(plot.left(), py), QPointF(plot.right(), py));
        painter.setPen(theme::c(theme::kTextSecondary));
        painter.drawText(QRectF(0, py - 8, kMarginLeft - 6, 16),
                         Qt::AlignRight | Qt::AlignVCenter,
                         QString::number(v, 'g', 6));
    }

    // x 轴刻度
    const double xStepMs = niceStep(span, 4);
    const double firstTick = std::ceil(x0 / xStepMs) * xStepMs;
    for (double t = firstTick; t <= x1; t += xStepMs) {
        const double frac = (t - x0) / span;
        const double px = plot.left() + frac * plot.width();
        painter.setPen(theme::c(theme::kBorder));
        painter.drawLine(QPointF(px, plot.top()), QPointF(px, plot.bottom()));
        painter.setPen(theme::c(theme::kTextSecondary));
        painter.drawText(QRectF(px - 40, plot.bottom() + 3, 80, 16),
                         Qt::AlignCenter,
                         xTickLabel(qint64(t), qint64(span)));
    }

    // 降采样（像素列）→ 分段绘制（NaN 断线：无效样本不画 0）
    const int maxColumns = qMax(2, int(plot.width()));
    const QVector<QPointF> drawn = decimate(visible, maxColumns);
    const auto segments = buildSegments(drawn);
    const auto mapX = [&](double tMs) {
        return plot.left() + (tMs - x0) / span * plot.width();
    };
    const auto mapY = [&](double v) {
        return plot.bottom() - (v - yLo) / ySpan * plot.height();
    };

    const QColor lineColor = m_lineColor;
    QPen pen(lineColor);
    pen.setWidthF(1.6);
    painter.setPen(pen);
    for (const Segment& seg : segments) {
        if (seg.to <= seg.from && seg.from >= 0) {
            // 单点段：画小圆点（避免不可见）
            painter.drawEllipse(QPointF(mapX(drawn[seg.from].x()),
                                        mapY(drawn[seg.from].y())),
                                2.0, 2.0);
            continue;
        }
        QPainterPath path;
        bool started = false;
        for (int i = seg.from; i <= seg.to; ++i) {
            const QPointF pt(mapX(drawn[i].x()), mapY(drawn[i].y()));
            if (!std::isnan(pt.y())) {
                if (!started) {
                    path.moveTo(pt);
                    started = true;
                } else {
                    path.lineTo(pt);
                }
            }
        }
        painter.drawPath(path);
        if (drawn.size() < 80) { // 稀疏数据补点
            painter.setBrush(lineColor);
            for (int i = seg.from; i <= seg.to; ++i)
                painter.drawEllipse(QPointF(mapX(drawn[i].x()),
                                            mapY(drawn[i].y())),
                                    2.2, 2.2);
            painter.setBrush(Qt::NoBrush);
        }
    }

    // 悬停读数（最近点：值 + 单位 + 时间）
    if (m_hovering && plot.contains(m_hoverPos)) {
        double bestDist = 1e18;
        int bestIdx = -1;
        for (int i = 0; i < drawn.size(); ++i) {
            if (std::isnan(drawn[i].y()))
                continue;
            const double dx = mapX(drawn[i].x()) - m_hoverPos.x();
            const double dy = mapY(drawn[i].y()) - m_hoverPos.y();
            const double d = dx * dx + dy * dy;
            if (d < bestDist) {
                bestDist = d;
                bestIdx = i;
            }
        }
        if (bestIdx >= 0 && bestDist < 40 * 40) {
            const QPointF& p = drawn[bestIdx];
            const QDateTime dt = QDateTime::fromMSecsSinceEpoch(qint64(p.x()));
            const QString valueText =
                m_unit.isEmpty()
                    ? QString::number(p.y(), 'g', 6)
                    : QStringLiteral("%1 %2").arg(QString::number(p.y(), 'g', 6),
                                                  m_unit);
            const QString info = QStringLiteral("%1  %2")
                                     .arg(valueText,
                                          dt.toString(QStringLiteral(
                                              "HH:mm:ss.zzz")));
            painter.setPen(theme::c(theme::kText));
            const QRectF infoRect = QRectF(plot.left() + 6, plot.top() + 4,
                                           plot.width() - 12, 18);
            painter.fillRect(infoRect, theme::c(theme::kCard));
            // 卡片底色与窗口同色后（用户 2026-12-08 指示），读数框靠边框保持可辨
            painter.setPen(theme::c(theme::kBorder));
            painter.drawRect(infoRect.adjusted(0, 0, -1, -1));
            painter.setPen(theme::c(theme::kText));
            painter.drawText(infoRect, Qt::AlignLeft | Qt::AlignVCenter, info);
        }
    }
}

void LineChartWidget::mouseMoveEvent(QMouseEvent* event)
{
    m_hoverPos = event->position().toPoint();
    m_hovering = true;
    update();
}

void LineChartWidget::leaveEvent(QEvent* event)
{
    Q_UNUSED(event);
    m_hovering = false;
    update();
}

} // namespace sio
