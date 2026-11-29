// SettingsPage.h — 设置页（Scope 8）：Broker 地址/端口/Client ID/认证配置入口。
#ifndef SIO_PRESENTATION_SETTINGSPAGE_H
#define SIO_PRESENTATION_SETTINGSPAGE_H

#include "infrastructure/mqtt/MqttConfig.h"
#include "business/PageServices.h"

#include <QWidget>

class QLineEdit;
class QSpinBox;
class QLabel;
class QPushButton;

namespace sio {



class SettingsPage : public QWidget {
    Q_OBJECT
public:
    explicit SettingsPage(const PageServices& svc, QWidget* parent = nullptr);

private:
    void buildUi();
    void refreshFromConfig();
    MqttConfig configFromFields() const;

    const PageServices& m_svc;
    QLineEdit* m_hostEdit = nullptr;
    QSpinBox* m_portSpin = nullptr;
    QSpinBox* m_keepAliveSpin = nullptr;
    QLineEdit* m_usernameEdit = nullptr;
    QLineEdit* m_passwordEdit = nullptr;
    QLineEdit* m_clientIdPrefixEdit = nullptr;
    QLabel* m_infoLabel = nullptr;      // 数据库路径/命令超时/凭据说明
    QLabel* m_connLabel = nullptr;      // 连接状态
    QPushButton* m_saveButton = nullptr;
    QPushButton* m_applyButton = nullptr;
};

} // namespace sio

#endif // SIO_PRESENTATION_SETTINGSPAGE_H
