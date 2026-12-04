// DevicesPage.h — 设备页（Scope 4）：device_id、状态、固件版本、最近上报。
#ifndef SIO_PRESENTATION_DEVICESPAGE_H
#define SIO_PRESENTATION_DEVICESPAGE_H

#include <QWidget>
#include "business/PageServices.h"

class QTableWidget;
class QPushButton;

namespace sio {


namespace ui {
class OverlayLabel;
} // namespace ui

class DevicesPage : public QWidget {
    Q_OBJECT
public:
    explicit DevicesPage(const PageServices& svc, QWidget* parent = nullptr);

private:
    void rebuildTable();
    void refreshSensors(const QString& deviceId);
    void showEvent(QShowEvent* event) override;

    // CR-T03-3 修复：值成员（原 const PageServices& 绑定 MainWindow::buildUi()
    // 的栈局部变量 → buildUi 返回后悬垂，首次 summariesChanged 即崩溃）。
    // PageServices 可拷贝（引用 + std::function 重新绑定同目标），副本
    // 生命周期与页面一致。
    const PageServices m_svc;
    QTableWidget* m_table = nullptr;
    QTableWidget* m_sensorTable = nullptr;
    QPushButton* m_refreshButton = nullptr;
    ui::OverlayLabel* m_overlay = nullptr;
    int m_requestSeq = 0; // 目录刷新请求 id（过期响应过滤）
    int m_sensorSeq = 0;
    QString m_selectedDevice;
};

} // namespace sio

#endif // SIO_PRESENTATION_DEVICESPAGE_H
