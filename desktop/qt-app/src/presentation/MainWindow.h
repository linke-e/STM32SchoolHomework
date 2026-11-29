// MainWindow.h — 主窗口：统一布局 + 左侧导航 + 状态栏（Scope 1）。
#ifndef SIO_PRESENTATION_MAINWINDOW_H
#define SIO_PRESENTATION_MAINWINDOW_H

#include <QMainWindow>

class QLabel;
class QListWidget;
class QStackedWidget;

namespace sio {

class AppContext;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(AppContext& ctx, QWidget* parent = nullptr);

private:
    void buildUi();
    void showStatusMessage(const QString& message, bool isError);

    AppContext& m_ctx;
    QListWidget* m_nav = nullptr;
    QStackedWidget* m_pages = nullptr;
    QLabel* m_connLabel = nullptr;
    QLabel* m_errorLabel = nullptr;
};

} // namespace sio

#endif // SIO_PRESENTATION_MAINWINDOW_H
