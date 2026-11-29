# src/business/CMakeLists.txt — 业务层（Agent 04 所有权；ADR-0006 提案）
#
# 目标：iot_business（静态库；仅依赖 iot_infrastructure 的 FROZEN 公共 API）。
# 职责：TelemetryMonitor（实时聚合）/ DeviceRegistry（目录合并）/ CommandService
#（命令状态机）/ HistoryService（异步查询 + CSV）/ AppContext（装配根）。
add_library(iot_business STATIC
    MetricCatalog.cpp
    Validation.cpp
    TelemetryMonitor.cpp
    DeviceRegistry.cpp
    CommandService.cpp
    HistoryService.cpp
    AppContext.cpp
    # header-only Q_OBJECT 类（AUTOMOC 需显式列入目标源以生成 moc）
    EventsFeed.h
    PageServices.h
)
target_include_directories(iot_business PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
# iot_infrastructure 已 PUBLIC 传递 Qt6::Core/Network/Sql/Mqtt
target_link_libraries(iot_business PUBLIC iot_infrastructure)
target_compile_definitions(iot_business PRIVATE QT_NO_CAST_FROM_ASCII)
