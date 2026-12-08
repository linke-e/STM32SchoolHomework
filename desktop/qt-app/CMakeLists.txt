# desktop/qt-app/CMakeLists.txt — Qt 上位机工程根构建文件
#
# 所有权（ADR-0005 J5 指派）：本根构建文件维护者 = Agent 03；Agent 04
# （presentation/business）在同一工程内追加自己的目标（变更走 ADR 流程）。
#
# 构建示例（MSVC x64 开发环境 / Ninja）：
#   cmake -G Ninja -DCMAKE_BUILD_TYPE=Release ^
#         -DCMAKE_PREFIX_PATH="D:/BuildRequire/Qt/6.11.2/msvc2022_64" ^
#         -S desktop/qt-app -B desktop/qt-app/build
#   cmake --build desktop/qt-app/build --parallel
# 详见 src/infrastructure/docs/API_USAGE.md。
cmake_minimum_required(VERSION 3.21)

project(iot_qt_app VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if (MSVC)
    add_compile_options(/W4 /permissive- /Zc:preprocessor /utf-8)
endif()

find_package(Qt6 6.2 REQUIRED COMPONENTS Core Gui Network Sql Widgets Mqtt)

# ---- 基础设施静态库（Agent 03 所有权：src/infrastructure/**） ----
add_library(iot_infrastructure STATIC
    src/infrastructure/protocol/Registries.cpp
    src/infrastructure/protocol/StrictJson.cpp
    src/infrastructure/protocol/MessageValidator.cpp
    src/infrastructure/protocol/Mappers.cpp
    src/infrastructure/diagnostics/IngestStats.cpp
    src/infrastructure/database/DatabaseManager.cpp
    src/infrastructure/database/MigrationRunner.cpp
    src/infrastructure/database/SqlUtil.cpp
    src/infrastructure/database/DeviceRepository.cpp
    src/infrastructure/database/TelemetryRepository.cpp
    src/infrastructure/database/EventRepository.cpp
    src/infrastructure/database/CommandRepository.cpp
    src/infrastructure/mqtt/MqttConfig.cpp
    src/infrastructure/mqtt/TopicManager.cpp
    src/infrastructure/mqtt/MqttService.cpp
    src/infrastructure/mqtt/MqttWorker.cpp
    src/infrastructure/logging/Logger.cpp
    src/infrastructure/config/AppConfig.cpp
    resources/infra_migrations.qrc   # 迁移脚本内嵌资源（挂库上，随消费者链接生效）
)
target_include_directories(iot_infrastructure PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(iot_infrastructure
    PUBLIC Qt6::Core Qt6::Network Qt6::Sql Qt6::Mqtt)
target_compile_definitions(iot_infrastructure PRIVATE QT_NO_CAST_FROM_ASCII)

# ---- 业务层静态库（Agent 04 所有权：src/business/**；ADR-0006 提案） ----
add_subdirectory(src/business)

# ---- 呈现层静态库（Agent 04 所有权：src/presentation/**；ADR-0006 提案） ----
add_subdirectory(src/presentation)

# ---- 应用可执行（完整装配；main.cpp → Agent 04，ADR-0005 J5 / ADR-0006） ----
add_executable(qt_app
    src/main.cpp
)
target_link_libraries(qt_app PRIVATE iot_presentation Qt6::Widgets)


option(QT_INFRA_BUILD_TESTS "Build infrastructure module tests" ON)
if (QT_INFRA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
