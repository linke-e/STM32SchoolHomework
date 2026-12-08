// Theme.h — 界面主题唯一来源（T-04R：普鲁士蓝 #003153 ＋ 雾灰 #E5DDD7）。
//
// 规则（TASK_04_UI_REFRESH §2/§3/§5，R1 判据）：
//   - 全应用样式集中在 theme/theme.qss，应用级设置一次（Theme::apply）；
//   - presentation/ 下除 theme/、docs/、demo/ 外，代码中不得出现写死的
//     六位十六进制颜色；随状态变色的文字与曲线绘制一律取本头文件常量；
//   - #003153 与 #E5DDD7 两个基色冻结不可改；派生色如有微调须记录于
//     RPT-T04-002（当前有两处：kSuccess/kWarning 因对比度加深，见下）；
//   - 静态外观走 QSS 选择器（objectName/动态属性），动态颜色走本文件。
#ifndef SIO_PRESENTATION_THEME_THEME_H
#define SIO_PRESENTATION_THEME_THEME_H

#include <QColor>
#include <QString>
#include <QVariant>
#include <QtGlobal>

class QApplication;
class QListWidget;
class QTableWidget;
class QWidget;

namespace sio {
namespace theme {

// ---- 颜色角色（TASK_04_UI_REFRESH §3；十六进制字面量只允许出现在 theme/ 目录） ----
constexpr QRgb kPrimary = 0x003153;        // 主色：导航栏背景/主按钮/页面标题/表头/第一条曲线
constexpr QRgb kPrimaryHover = 0x0B4A70;   // 主色悬停
constexpr QRgb kPrimaryPressed = 0x00243D; // 主色按下/导航栏当前项
constexpr QRgb kOnPrimary = 0xFFFFFF;      // 主色上的文字和图标
constexpr QRgb kWindow = 0xE5DDD7;         // 窗口背景（雾灰，冻结）
// 卡片/输入框/表格底色：用户 2026-12-08 追加指示改为与窗口同色 #E5DDD7
//（层次由边框承担；任务书 §3 的 #F6F1ED 待 Agent 00 更新任务书后对齐）。
constexpr QRgb kCard = 0xE5DDD7;
constexpr QRgb kBorder = 0xCFC3BA;         // 边框/分隔线/曲线图网格线
constexpr QRgb kText = kPrimary;           // 正文文字（同主色）
constexpr QRgb kTextSecondary = 0x4A5A67;  // 次要文字（说明/单位/时间）
constexpr QRgb kSuccess = 0x1B7038;        // 成功/设备在线——原 #1E7A3C，加深见 RPT-T04-002（交替行/窗口底对比度 <4.5）
constexpr QRgb kWarning = 0x825400;        // 警告/命令等待中/超时——原 #9A6200，加深理由同上
constexpr QRgb kError = 0xB3261E;          // 错误/设备离线
constexpr QRgb kCurve2 = 0x3E7CA6;         // 第二条曲线
constexpr QRgb kCurve3 = 0xB5651D;         // 第三条曲线

// QRgb → QColor（供绘制/表格前景/动态样式使用）。
inline QColor c(QRgb rgb) { return QColor(rgb); }

// ---- 应用级装配（main.cpp 调一次） ----
QFont appFont();               // Microsoft YaHei UI 11pt（§4）
void apply(QApplication* app); // 统一字体 + 装载 theme.qss（含 Q_INIT_RESOURCE 防裁剪）

// ---- 控件尺寸（§4；只管尺寸，不含颜色） ----
constexpr int kTableRowHeight = 32; // 表格行高（要求 ≥30）
constexpr int kNavItemHeight = 46;  // 导航项高度（要求 ≥44）
void styleTable(QTableWidget* table); // 行高 + 交替行
void styleNavList(QListWidget* nav);  // 每项 sizeHint

// ---- 动态属性状态（QSS 属性选择器 + 重抛光；值未变时不重抛） ----
void setPropertyState(QWidget* w, const char* name, const QString& value);
void setPropertyState(QWidget* w, const char* name, bool value);

} // namespace theme
} // namespace sio

#endif // SIO_PRESENTATION_THEME_THEME_H
