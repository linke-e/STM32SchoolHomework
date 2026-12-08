# src/presentation/CMakeLists.txt — 呈现层（Agent 04 所有权；ADR-0006 提案）
#
# 目标：iot_presentation（静态库；Qt6::Widgets + iot_business）。
# 组件：MainWindow + 6 页面（Dashboard/Devices/History/Commands/Events/Settings）
# + 自绘 LineChartWidget（不引入 Qt Charts，ADR-0006 §4-C）+ PageFeedback。
add_library(iot_presentation STATIC
    MainWindow.cpp
    widgets/LineChartWidget.cpp
    widgets/PageFeedback.cpp
    pages/DashboardPage.cpp
    pages/DevicesPage.cpp
    pages/HistoryPage.cpp
    pages/CommandsPage.cpp
    pages/EventsPage.cpp
    pages/SettingsPage.cpp
    # 主题唯一来源（T-04R）：QSS 资源 + 颜色常量/尺寸助手
    theme/Theme.cpp
    theme/Theme.h
    theme/theme.qrc
)
target_include_directories(iot_presentation PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(iot_presentation PUBLIC iot_business Qt6::Widgets)
target_compile_definitions(iot_presentation PRIVATE QT_NO_CAST_FROM_ASCII)

# 演示抓图工具（offscreen 渲染页面并输出 PNG；默认关闭——ADR-0006 §3.4）
option(SIO_BUILD_UI_TOOLS "Build UI demo screenshot tool" OFF)
if (SIO_BUILD_UI_TOOLS)
    add_executable(ui_screenshot_tool
        demo/screenshot_tool.cpp
    )
    target_link_libraries(ui_screenshot_tool PRIVATE iot_presentation)
    target_compile_definitions(ui_screenshot_tool PRIVATE QT_NO_CAST_FROM_ASCII)
endif()
