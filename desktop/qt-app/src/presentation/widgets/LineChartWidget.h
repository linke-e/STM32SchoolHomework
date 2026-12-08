// LineChartWidget.h — 自绘折线图（QPainter；不引入 Qt Charts 依赖，ADR-0006 §4-C）。
//
// 呈现契约（INTERFACE_CONTRACTS §UI 边界 / 任务书 UI Acceptance）：
//   - **无效样本不得绘制为 0**：y 为 NaN 的样本为"断点"——折线在该处断开，
//     不产生任何像素（O5 重点项之二的曲线侧实现）；
//   - 单位恒显示（右上角副标题）；
//   - 点数超宽时按像素列 min/max 降采样（保峰），避免 >1000 点糊屏且保 O(宽)。
#ifndef SIO_PRESENTATION_LINECHARTWIDGET_H
#define SIO_PRESENTATION_LINECHARTWIDGET_H

#include <QColor>
#include <QPair>
#include <QPointF>
#include <QVector>
#include <QWidget>

namespace sio {

class LineChartWidget : public QWidget {
    Q_OBJECT
public:
    explicit LineChartWidget(QWidget* parent = nullptr);

    void setTitle(const QString& title);
    void setUnit(const QString& unit);
    void setLineColor(const QColor& color); // 曲线颜色（主题角色，T-04R）
    void setPlaceholderText(const QString& text);

    // 样本序列（x = UTC ms，时间升序）。**y 为 NaN = 无效/缺失样本（断点）**。
    void setSamples(const QVector<QPointF>& points);
    void clear();

    // 仅绘制窗口内的样本（实时页与历史页共用；缺省 = 全量）。
    void setWindowRange(qint64 fromUtcMs, qint64 toUtcMs);
    void resetWindowRange();

    // ---- 供单元测试的纯函数（不触碰绘制状态） ----
    // 有效连续段（闭区间索引；NaN 断段；全 NaN/空 → 空表）。
    struct Segment {
        int from = -1;
        int to = -1;
    };
    static QVector<Segment> buildSegments(const QVector<QPointF>& points);
    // y 范围（NaN 忽略；全 NaN/空 → {0,1}；min==max → ±1 扩展；5% 边距）。
    static QPair<double, double> yRangeFor(const QVector<QPointF>& points);
    // 像素列 min/max 降采样（保峰；输出按原索引升序，NaN 列断开）。
    static QVector<QPointF> decimate(const QVector<QPointF>& points,
                                     int maxColumns);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QRectF plotRect() const;

    QString m_title;
    QString m_unit;
    QString m_placeholder;
    QVector<QPointF> m_points; // 原始样本（时间升序；NaN = 断点）
    QColor m_lineColor;        // 曲线颜色（主题常量，默认=第一条曲线主色）
    bool m_hasWindow = false;
    qint64 m_windowFromMs = 0;
    qint64 m_windowToMs = 0;
    QPoint m_hoverPos;
    bool m_hovering = false;
};

} // namespace sio

#endif // SIO_PRESENTATION_LINECHARTWIDGET_H
