// Theme.cpp — 见头文件。
#include "presentation/theme/Theme.h"

#include "infrastructure/logging/Logger.h"

#include <QApplication>
#include <QFile>
#include <QHeaderView>
#include <QListWidget>
#include <QSize>
#include <QStyle>
#include <QTableWidget>
#include <QVariant>
#include <QWidget>

// 静态库资源去重：qrc 对象无外部符号引用会被链接器裁剪，
// Q_INIT_RESOURCE 产生引用使其保留（须在全局命名空间——匿名命名空间内
// 触发 C5046，与 infrastructure/MigrationRunner.cpp 同一模式）。
void initThemeResource()
{
    Q_INIT_RESOURCE(theme);
}

namespace sio {
namespace theme {

QFont appFont()
{
    // §4 + 用户 2026-12-08 追加指示：全应用统一"微软雅黑"（Microsoft YaHei），
    // 正文 11pt（缺字体时 Qt 自动回退系统默认）。
    return QFont(QStringLiteral("Microsoft YaHei"), 11);
}

void apply(QApplication* app)
{
    initThemeResource();
    app->setFont(appFont());

    QFile qss(QStringLiteral(":/presentation/theme/theme.qss"));
    if (!qss.open(QIODevice::ReadOnly | QIODevice::Text)) {
        Logger::instance().log(LogLevel::Warning, QStringLiteral("ui.theme"),
                               QStringLiteral("主题样式表加载失败（回退系统默认外观）：/presentation/theme/theme.qss"));
        return;
    }
    app->setStyleSheet(QString::fromUtf8(qss.readAll()));
}

void styleTable(QTableWidget* table)
{
    if (!table)
        return;
    table->verticalHeader()->setDefaultSectionSize(kTableRowHeight);
    table->setAlternatingRowColors(true);
}

void styleNavList(QListWidget* nav)
{
    if (!nav)
        return;
    // QSS 对 ::item 的 height 支持不可靠 → 用 sizeHint 保证 ≥44px（§4）。
    for (int i = 0; i < nav->count(); ++i) {
        QListWidgetItem* item = nav->item(i);
        const QSize hint = item->sizeHint();
        item->setSizeHint(QSize(hint.width(), qMax(hint.height(), kNavItemHeight)));
    }
}

void setPropertyState(QWidget* w, const char* name, const QString& value)
{
    if (!w)
        return;
    const QVariant previous = w->property(name);
    if (previous.isValid() && previous.toString() == value)
        return;
    w->setProperty(name, value);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

void setPropertyState(QWidget* w, const char* name, bool value)
{
    setPropertyState(w, name, QVariant(value).toString());
}

} // namespace theme
} // namespace sio
