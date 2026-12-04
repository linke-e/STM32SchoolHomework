// CommandsPage.h — 命令页（Scope 6）：修改采集周期 + 四态呈现 + 迟到提示。
//
// 契约落点（INTERFACE_CONTRACTS §命令生命周期 / §UI 边界）：
//   - 至少呈现 pending/success/rejected/timeout 四态；error 归并"失败"展示但
//     保留 error_code 细节（tooltip/详情行）；
//   - 迟到 response → 提示"迟到响应（终态保持）"，不改已呈现终态；
//   - SHOULD：同设备存在 pending 或设备 offline（或状态未知/Broker 未连接）
//     时禁用发送入口并给出原因（tooltip）。
#ifndef SIO_PRESENTATION_COMMANDSPAGE_H
#define SIO_PRESENTATION_COMMANDSPAGE_H

#include <QWidget>
#include "business/PageServices.h"

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimer;

namespace sio {


namespace ui {
class OverlayLabel;
} // namespace ui

class CommandsPage : public QWidget {
    Q_OBJECT
public:
    explicit CommandsPage(const PageServices& svc, QWidget* parent = nullptr);

private:
    void buildUi();
    void rebuildDeviceList();
    void refreshSendGate();   // 发送按钮禁用/tooltip
    void refreshCurrentCard(); // 当前命令卡（本会话跟踪的该设备最新记录）
    void refreshHistoryTable();
    QString selectedDevice() const;

    // CR-T03-3 修复：值成员（原 const PageServices& 绑定 MainWindow::buildUi()
    // 的栈局部变量 → buildUi 返回后悬垂，首次 summariesChanged 即崩溃）。
    // PageServices 可拷贝（引用 + std::function 重新绑定同目标），副本
    // 生命周期与页面一致。
    const PageServices m_svc;
    QComboBox* m_deviceCombo = nullptr;
    QSpinBox* m_intervalSpin = nullptr;
    QPushButton* m_sendButton = nullptr;
    QLabel* m_gateReason = nullptr;
    QLabel* m_cardTitle = nullptr;
    QLabel* m_cardDetail = nullptr;
    QComboBox* m_statusFilter = nullptr;
    QTableWidget* m_table = nullptr;
    ui::OverlayLabel* m_tableOverlay = nullptr;
    QTimer* m_elapsedTimer = nullptr;

    int m_historySeq = 0;
    QString m_currentFocusId; // 当前卡聚焦的 commandId
};

} // namespace sio

#endif // SIO_PRESENTATION_COMMANDSPAGE_H
