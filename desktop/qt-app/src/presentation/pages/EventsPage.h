// EventsPage.h — 事件/告警页（Scope 7）：实时流 + 历史筛选 + 类型过滤 + 分页。
#ifndef SIO_PRESENTATION_EVENTSPAGE_H
#define SIO_PRESENTATION_EVENTSPAGE_H

#include "business/HistoryService.h"
#include "business/PageServices.h"

#include <QWidget>

#include <optional>

class QComboBox;
class QDateTimeEdit;
class QTableWidget;
class QPushButton;
class QLabel;
class QListWidget;

namespace sio {


namespace ui {
class OverlayLabel;
} // namespace ui

class EventsPage : public QWidget {
    Q_OBJECT
public:
    explicit EventsPage(const PageServices& svc, QWidget* parent = nullptr);

private:
    void buildUi();
    void rebuildDeviceList();
    void appendLiveEvent(const DeviceEvent& event); // 顶部实时流（有界）
    void runQuery();
    void nextPage();
    void prevPage();
    void refreshPaginationLabel(bool hasMore);

    // CR-T03-3 修复：值成员（原 const PageServices& 绑定 MainWindow::buildUi()
    // 的栈局部变量 → buildUi 返回后悬垂，首次 summariesChanged 即崩溃）。
    // PageServices 可拷贝（引用 + std::function 重新绑定同目标），副本
    // 生命周期与页面一致。
    const PageServices m_svc;
    QListWidget* m_liveList = nullptr;
    QComboBox* m_deviceCombo = nullptr;
    QComboBox* m_typeFilter = nullptr;
    QDateTimeEdit* m_fromEdit = nullptr;
    QDateTimeEdit* m_toEdit = nullptr;
    QPushButton* m_queryButton = nullptr;
    QPushButton* m_prevButton = nullptr;
    QPushButton* m_nextButton = nullptr;
    QLabel* m_pageLabel = nullptr;
    QTableWidget* m_table = nullptr;
    ui::OverlayLabel* m_tableOverlay = nullptr;

    int m_eventsSeq = 0;
    QVector<std::optional<qint64>> m_cursorStack; // 事件复合游标（时间+id）
    QVector<std::optional<qint64>> m_cursorIdStack;
    bool m_hasMore = false;
};

} // namespace sio

#endif // SIO_PRESENTATION_EVENTSPAGE_H
