// SettingsPage.cpp — 见头文件。
//
// 凭据策略（AGENTS.md）：密码输入框回显屏蔽；保存仅写仓库外用户 INI
//（%APPDATA%/stm32-iot/qt-app.ini，AppConfig::load 的默认读取路径）；
// 日志经 maskedDescription 掩码，无明文。
#include "presentation/pages/SettingsPage.h"

#include "business/PageServices.h"
#include "presentation/theme/Theme.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace sio {

SettingsPage::SettingsPage(const PageServices& svc, QWidget* parent)
    : QWidget(parent)
    , m_svc(svc)
{
    buildUi();
    refreshFromConfig();
    connect(&m_svc.connection, &ConnectionState::changed, this,
            [this](bool up) {
                m_connLabel->setText(
                    up ? QStringLiteral("● 已连接 Broker")
                       : QStringLiteral("● 未连接（自动重连中，退避 1s×2 上限 60s）"));
                theme::setPropertyState(m_connLabel, "conn",
                                        up ? QStringLiteral("up")
                                           : QStringLiteral("down"));
            });
}

void SettingsPage::buildUi()
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);

    auto* title = new QLabel(QStringLiteral("Broker 连接（MQTT 3.1.1，CleanSession=true）"), this);
    title->setObjectName(QStringLiteral("pageTitle"));
    layout->addWidget(title);

    auto* form = new QVBoxLayout();
    form->setSpacing(8);

    auto* hostRow = new QHBoxLayout();
    hostRow->addWidget(new QLabel(QStringLiteral("Broker 地址"), this));
    m_hostEdit = new QLineEdit(this);
    hostRow->addWidget(m_hostEdit, 1);
    hostRow->addWidget(new QLabel(QStringLiteral("端口"), this));
    m_portSpin = new QSpinBox(this);
    m_portSpin->setRange(1, 65535);
    m_portSpin->setValue(1883);
    hostRow->addWidget(m_portSpin);
    form->addLayout(hostRow);

    auto* keepAliveRow = new QHBoxLayout();
    keepAliveRow->addWidget(new QLabel(QStringLiteral("Keep Alive（秒）"), this));
    m_keepAliveSpin = new QSpinBox(this);
    m_keepAliveSpin->setRange(15, 120); // MQTT §1 可配范围
    keepAliveRow->addWidget(m_keepAliveSpin);
    keepAliveRow->addWidget(
        new QLabel(QStringLiteral("（协议允许 15–120 s，默认 30）"), this));
    keepAliveRow->addStretch(1);
    form->addLayout(keepAliveRow);

    auto* authRow = new QHBoxLayout();
    authRow->addWidget(new QLabel(QStringLiteral("用户名"), this));
    m_usernameEdit = new QLineEdit(this);
    authRow->addWidget(m_usernameEdit, 1);
    authRow->addWidget(new QLabel(QStringLiteral("密码"), this));
    m_passwordEdit = new QLineEdit(this);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_passwordEdit->setPlaceholderText(QStringLiteral("留空 = 匿名（本地 EMQX 开发默认）"));
    authRow->addWidget(m_passwordEdit, 1);
    form->addLayout(authRow);

    auto* clientIdRow = new QHBoxLayout();
    clientIdRow->addWidget(new QLabel(QStringLiteral("Client ID 前缀"), this));
    m_clientIdPrefixEdit = new QLineEdit(this);
    clientIdRow->addWidget(m_clientIdPrefixEdit);
    clientIdRow->addWidget(
        new QLabel(QStringLiteral("（后缀每次连接随机生成：前缀_<8hex>）"), this));
    clientIdRow->addStretch(1);
    form->addLayout(clientIdRow);
    layout->addLayout(form);

    // ---- 状态与信息 ----
    m_connLabel = new QLabel(QString(), this);
    m_connLabel->setObjectName(QStringLiteral("connLabel"));
    m_connLabel->setProperty("conn", QStringLiteral("down"));
    layout->addWidget(m_connLabel);

    m_infoLabel = new QLabel(QString(), this);
    m_infoLabel->setWordWrap(true);
    m_infoLabel->setObjectName(QStringLiteral("hintLabel"));
    layout->addWidget(m_infoLabel);

    // ---- 动作行 ----
    auto* actionRow = new QHBoxLayout();
    m_saveButton = new QPushButton(QStringLiteral("保存配置"), this);
    m_saveButton->setToolTip(
        QStringLiteral("写入用户 INI：%APPDATA%/stm32-iot/qt-app.ini"
                       "（仓库外；重启后生效）"));
    m_applyButton = new QPushButton(QStringLiteral("应用并重连"), this);
    m_applyButton->setObjectName(QStringLiteral("primaryButton"));
    actionRow->addWidget(m_saveButton);
    actionRow->addWidget(m_applyButton);
    actionRow->addStretch(1);
    layout->addLayout(actionRow);
    layout->addStretch(1);

    connect(m_saveButton, &QPushButton::clicked, this, [this]() {
        const MqttConfig cfg = configFromFields();
        QString error;
        if (m_svc.saveConfigOf(cfg, &error)) {
            QMessageBox::information(
                this, QStringLiteral("保存配置"),
                QStringLiteral("已保存到用户配置（仓库外 INI）。重启后自动加载；"
                               "如需立即生效请点“应用并重连”。"));
        } else {
            QMessageBox::warning(this, QStringLiteral("保存配置"), error);
        }
    });
    connect(m_applyButton, &QPushButton::clicked, this, [this]() {
        const MqttConfig cfg = configFromFields();
        // 校验失败经 AppContext::errorOccurred 上报（5003 config_invalid）
        if (m_svc.reconnectOf(cfg))
            QMessageBox::information(
                this, QStringLiteral("应用配置"),
                QStringLiteral("正在以新配置重连 Broker…"));
        else
            QMessageBox::warning(this, QStringLiteral("应用配置"),
                                 QStringLiteral("配置非法——详见状态栏错误"));
    });
}

void SettingsPage::refreshFromConfig()
{
    const AppConfig& full = m_svc.appConfigOf();
    const MqttConfig& cfg = full.mqtt;
    m_hostEdit->setText(cfg.host);
    m_portSpin->setValue(cfg.port);
    m_keepAliveSpin->setValue(cfg.keepAliveSec);
    m_usernameEdit->setText(cfg.username);
    m_passwordEdit->setText(cfg.password);
    m_clientIdPrefixEdit->setText(cfg.clientIdPrefix);

    m_infoLabel->setText(
        QStringLiteral("数据库：%1\n命令超时：%2 ms（自发布起算，必须 > ESP 最坏预算 "
                       "4200 ms）\n重连：指数退避 %3 ms ×%4 上限 %5 ms\n"
                       "凭据：仅保存于仓库外用户 INI；日志/界面均不回显明文。")
            .arg(QFileInfo(full.databasePath).absolutePath())
            .arg(cfg.commandTimeoutMs)
            .arg(cfg.reconnectInitialMs)
            .arg(cfg.reconnectMultiplier)
            .arg(cfg.reconnectMaxMs));
}

MqttConfig SettingsPage::configFromFields() const
{
    MqttConfig cfg = m_svc.appConfigOf().mqtt; // 保留不可编辑项（commandTimeoutMs 等）
    cfg.host = m_hostEdit->text().trimmed();
    cfg.port = quint16(m_portSpin->value());
    cfg.keepAliveSec = quint16(m_keepAliveSpin->value());
    cfg.username = m_usernameEdit->text();
    cfg.password = m_passwordEdit->text();
    cfg.clientIdPrefix = m_clientIdPrefixEdit->text().trimmed();
    return cfg;
}

} // namespace sio
