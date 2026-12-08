// MainWindow.h — 主窗口：统一布局 + 左侧导航 + 状态栏（Scope 1）。
#ifndef SIO_PRESENTATION_MAINWINDOW_H
#define SIO_PRESENTATION_MAINWINDOW_H

#include <QMainWindow>

class QLabel;
class QListWidget;
class QStackedWidget;
class QTimer;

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
    // CR-T03-7：接收/丢弃/入库计数常驻状态栏（跨归属改动，Agent 04 复核
    // 通过 2026-12-08：位置=永久区右侧、线程模型=1s 原子快照轮询、样式已统一）
    QLabel* m_statsLabel = nullptr;
    QTimer* m_statsTimer = nullptr;
    void updateIngestStats();
};

} // namespace sio

#endif // SIO_PRESENTATION_MAINWINDOW_H
