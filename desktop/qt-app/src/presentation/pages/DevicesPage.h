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

    const PageServices& m_svc;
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
