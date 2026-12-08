// tst_presentation_widgets.cpp — LineChartWidget/PageFeedback（Qt Test，offscreen）。
//
// 覆盖（UI Acceptance：曲线不把无效样本画成 0；降采样保峰）：
//   - buildSegments：NaN 断段语义（无效样本不产生线段/像素——"不画 0"的结构
//     保证）；
//   - yRangeFor：NaN 忽略、单值扩展；
//   - decimate：像素列 min/max 保峰 + NaN 列断开（输出无 NaN——无效样本绝不
//     被绘制为任何数值）；
//   - offscreen 渲染冒烟（grab 无崩溃、图像非空）。
#include "presentation/widgets/PageFeedback.h"
#include "presentation/widgets/LineChartWidget.h"

#include <QImage>
#include <QSignalSpy>
#include <QTest>

#include <cmath>

namespace sio {

namespace {
// offscreen 平台（无显示环境可跑；必须先于 QApplication 建立）
const bool kOffscreenReady = []() {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    // offscreen 平台无内建字体目录——指向系统字体（freetype 加载；失败仅回退）
    qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
    return true;
}();

QPointF pt(qint64 tMs, double v)
{
    return QPointF(double(tMs), v);
}
} // namespace

class TstPresentationWidgets : public QObject {
    Q_OBJECT

private slots:
    void offscreenReady()
    {
        QVERIFY(kOffscreenReady);
        QCOMPARE(QGuiApplication::platformName(), QStringLiteral("offscreen"));
    }

    // ---- buildSegments：断线语义 ----
    void buildSegmentsGapSemantics()
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        QVector<QPointF> points = { pt(0, 1.0), pt(1, 2.0), pt(2, nan),
                                    pt(3, 3.0), pt(4, nan), pt(5, nan),
                                    pt(6, 0.0) };
        const auto segments = LineChartWidget::buildSegments(points);
        QCOMPARE(segments.size(), 3);
        QCOMPARE(segments[0].from, 0);
        QCOMPARE(segments[0].to, 1);
        QCOMPARE(segments[1].from, 3);
        QCOMPARE(segments[1].to, 3);
        QCOMPARE(segments[2].from, 6);
        QCOMPARE(segments[2].to, 6);

        // 全 NaN / 空 → 无段
        QVERIFY(LineChartWidget::buildSegments({ pt(0, nan), pt(1, nan) }).isEmpty());
        QVERIFY(LineChartWidget::buildSegments({}).isEmpty());

        // 无 NaN → 单段全覆盖
        const auto full = LineChartWidget::buildSegments({ pt(0, 1), pt(1, 2) });
        QCOMPARE(full.size(), 1);
        QCOMPARE(full[0].from, 0);
        QCOMPARE(full[0].to, 1);
    }

    // ---- yRangeFor ----
    void yRangeIgnoresInvalid()
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        // NaN 不参与范围（无效样本不影响轴）
        const auto r = LineChartWidget::yRangeFor({ pt(0, 10), pt(1, nan),
                                                   pt(2, 20) });
        QVERIFY(r.first < 10.0 && r.second > 20.0);
        // 单值 → ±1 扩展
        const auto single = LineChartWidget::yRangeFor({ pt(0, 5.0) });
        QCOMPARE(single.first, 4.0);
        QCOMPARE(single.second, 6.0);
        // 全无效 → 缺省 {0,1}
        const auto empty = LineChartWidget::yRangeFor({ pt(0, nan) });
        QCOMPARE(empty.first, 0.0);
        QCOMPARE(empty.second, 1.0);
    }

    // ---- decimate：保峰 + NaN 列不产出任何点 ----
    void decimatePreservesExtremesAndGaps()
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        // 1000 点，峰值在 i=500
        QVector<QPointF> points;
        for (int i = 0; i < 1000; ++i)
            points.append(pt(i, i == 500 ? 100.0 : 1.0));
        const auto out = LineChartWidget::decimate(points, 100);
        QVERIFY(out.size() <= 200); // ≤ 2×列数
        QVERIFY(out.size() >= 2);
        bool peakKept = false;
        for (const QPointF& p : out)
            if (p.y() == 100.0)
                peakKept = true;
        QVERIFY(peakKept); // 极值不被降采样吞掉

        // NaN（无效样本）语义：
        //  a) 输入 ≤ maxColumns：直通（NaN 保留，由 buildSegments 在绘制期断段
        //     ——无效样本不产生线段/像素，绝不画 0）
        QVector<QPointF> gappy = { pt(0, 1.0), pt(1, nan), pt(2, nan),
                                   pt(3, 5.0) };
        const auto gOut = LineChartWidget::decimate(gappy, 4);
        QCOMPARE(gOut.size(), 4);
        //  b) 输入 > maxColumns：NaN 列推进但不出点——输出不含 NaN
        QVector<QPointF> gappyWide;
        for (int i = 0; i < 100; ++i)
            gappyWide.append(pt(i, (i >= 40 && i <= 60) ? nan : 2.0));
        const auto gWide = LineChartWidget::decimate(gappyWide, 10);
        for (const QPointF& p : gWide)
            QVERIFY(!std::isnan(p.y()));
        QVERIFY(gWide.size() <= 20);
    }

    // ---- offscreen 渲染冒烟 ----
    void renderSmoke()
    {
        LineChartWidget chart;
        chart.resize(400, 260);
        const double nan = std::numeric_limits<double>::quiet_NaN();
        QVector<QPointF> points;
        for (int i = 0; i < 300; ++i)
            points.append(pt(i, i == 150 ? nan : 20.0 + std::sin(i / 10.0) * 3));
        chart.setTitle(QStringLiteral("温度"));
        chart.setUnit(QStringLiteral("°C"));
        chart.setSamples(points);
        const QImage img = chart.grab().toImage();
        QCOMPARE(img.width(), 400);
        QCOMPARE(img.height(), 260);
        // 中心应为曲线/背景像素（无崩溃即通过核心断言；这里验证渲染非全白——
        // 有线段着色存在）
        bool anyColored = false;
        for (int y = 30; y < img.height() && !anyColored; ++y) // 跳过标题区（标题同为普鲁士蓝）
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.blue() > 70 && c.red() < 40 && c.green() < 80) { // 线色 #003153 附近
                    anyColored = true;
                    break;
                }
            }
        QVERIFY(anyColored);

        // 空数据 + 占位文案渲染不崩溃
        LineChartWidget empty;
        empty.resize(200, 120);
        empty.setPlaceholderText(QStringLiteral("等待遥测…"));
        const QImage emptyImg = empty.grab().toImage();
        QCOMPARE(emptyImg.width(), 200);
    }

    // ---- PageFeedback：状态文案/颜色（呈现契约） ----
    void feedbackHelpers()
    {
        // error 归并"失败"展示（原始 status 保留于 tooltip 语义由调用方保证）
        QCOMPARE(ui::commandStatusText(QStringLiteral("rejected")),
                 QStringLiteral("失败"));
        QCOMPARE(ui::commandStatusText(QStringLiteral("error")),
                 QStringLiteral("失败"));
        QCOMPARE(ui::commandStatusText(QStringLiteral("pending")),
                 QStringLiteral("等待中"));
        QCOMPARE(ui::commandStatusText(QStringLiteral("timeout")),
                 QStringLiteral("超时"));
        QCOMPARE(ui::commandStatusText(QStringLiteral("success")),
                 QStringLiteral("成功"));
        // 设备状态文案
        QCOMPARE(ui::deviceStateText(QStringLiteral("online")), QStringLiteral("在线"));
        QCOMPARE(ui::deviceStateText(QStringLiteral("offline")), QStringLiteral("离线"));
        QCOMPARE(ui::deviceStateText(QStringLiteral("unknown")), QStringLiteral("未知"));
        // 着色区分
        QVERIFY(ui::deviceStateColor(QStringLiteral("online"))
                != ui::deviceStateColor(QStringLiteral("offline")));
        QVERIFY(ui::severityColor(QStringLiteral("error"))
                != ui::severityColor(QStringLiteral("info")));

        // OverlayLabel 跟随宿主 resize
        QWidget host;
        host.resize(300, 200);
        ui::OverlayLabel overlay(&host);
        overlay.showText(QStringLiteral("空数据"), QColor(0x8a, 0x94, 0xa0));
        QVERIFY(overlay.isVisibleTo(&host));
        QCOMPARE(overlay.geometry().size(), QSize(300, 200));
        // 隐藏宿主的 resize 事件不同步派发——显示后再 resize（eventFilter 跟随）
        host.show();
        host.resize(500, 240);
        QCOMPARE(overlay.geometry().size(), QSize(500, 240));
        overlay.hideOverlay();
        QVERIFY(!overlay.isVisibleTo(&host));
    }
};

} // namespace sio

QTEST_MAIN(sio::TstPresentationWidgets)
#include "tst_presentation_widgets.moc"
