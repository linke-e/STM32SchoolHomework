// HistoryPage.h — 历史页（Scope 5）：时间筛选、分页/限量、表格和曲线。
#ifndef SIO_PRESENTATION_HISTORYPAGE_H
#define SIO_PRESENTATION_HISTORYPAGE_H

#include "business/HistoryService.h"
#include "business/PageServices.h"

#include <QDateTime>
#include <QWidget>

class QComboBox;
class QDateTimeEdit;
class QTableWidget;
class QPushButton;
class QLabel;

namespace sio {


class LineChartWidget;
namespace ui {
class OverlayLabel;
} // namespace ui

class HistoryPage : public QWidget {
    Q_OBJECT
public:
    explicit HistoryPage(const PageServices& svc, QWidget* parent = nullptr);

private:
    void buildUi();
    void rebuildDeviceList();
    void rebuildMetricList();
    void applyPreset(int presetIndex); // 时间范围预设
    void runQuery();                   // 曲线 + 表格（首页）
    void nextPage();
    void prevPage();
    void refreshPaginationLabel();
    void exportCsv();

    // 游标栈（上一页 = 弹栈；下一页 = 压栈）
    struct Cursor {
        std::optional<qint64> utcMs;
        std::optional<QString> id;
    };

    // CR-T03-3 修复：值成员（原 const PageServices& 绑定 MainWindow::buildUi()
    // 的栈局部变量 → buildUi 返回后悬垂，首次 summariesChanged 即崩溃）。
    // PageServices 可拷贝（引用 + std::function 重新绑定同目标），副本
    // 生命周期与页面一致。
    const PageServices m_svc;
    QComboBox* m_deviceCombo = nullptr;
    QComboBox* m_metricCombo = nullptr;   // data: metricKey
    QComboBox* m_presetCombo = nullptr;
    QDateTimeEdit* m_fromEdit = nullptr;
    QDateTimeEdit* m_toEdit = nullptr;
    QPushButton* m_queryButton = nullptr;
    QPushButton* m_prevButton = nullptr;
    QPushButton* m_nextButton = nullptr;
    QPushButton* m_exportButton = nullptr;
    QLabel* m_pageLabel = nullptr;
    LineChartWidget* m_chart = nullptr;
    QTableWidget* m_table = nullptr;
    ui::OverlayLabel* m_chartOverlay = nullptr;
    ui::OverlayLabel* m_tableOverlay = nullptr;

    // 查询状态（requestId 过期过滤；游标栈分页）
    int m_seriesSeq = 0;
    int m_rowsSeq = 0;
    int m_exportSeq = 0;
    QVector<Cursor> m_cursorStack; // [0] = 首页
    bool m_hasMore = false;
    qint64 m_rowsTotalSeen = 0;
};

} // namespace sio

#endif // SIO_PRESENTATION_HISTORYPAGE_H
