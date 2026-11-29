// PageFeedback.h — 页面公共呈现辅助：状态着色、覆盖层提示（空态/加载/错误）。
#ifndef SIO_PRESENTATION_PAGEFEEDBACK_H
#define SIO_PRESENTATION_PAGEFEEDBACK_H

#include <QColor>
#include <QLabel>
#include <QString>

class QTableWidgetItem;

namespace sio {
namespace ui {

// severity（info/warning/error）着色。
QColor severityColor(const QString& severity);
// 设备状态（online/offline/unknown）着色与文案。
QColor deviceStateColor(const QString& state);
QString deviceStateText(const QString& state);
// 命令状态（pending/success/rejected/error/timeout）着色与呈现文案
// （error 归并展示为"失败"，原始 status 保留于 tooltip——契约要求保留
// error_code 细节）。
QColor commandStatusColor(const QString& status);
QString commandStatusText(const QString& status);

// 表格状态单元格着色（前景 + tooltip 保留原始状态字面量）。
void styleStatusItem(QTableWidgetItem* item, const QString& status,
                     const QString& tooltipSuffix = QString());

// 覆盖层标签：宿主 widget 的居中提示（空数据/加载中/错误）。
// 宿主 resize 时自动跟随（eventFilter）。宿主析构自动安全（Qt 父子关系）。
class OverlayLabel : public QLabel {
    Q_OBJECT
public:
    explicit OverlayLabel(QWidget* host);

    void showText(const QString& text, const QColor& color);
    void hideOverlay();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    QWidget* m_host;
    void refit();
};

} // namespace ui
} // namespace sio

#endif // SIO_PRESENTATION_PAGEFEEDBACK_H
