# desktop/qt-app/tests — Agent 03 基础设施模块测试（Qt Test）
#
# 覆盖：迁移 001（TV-DB-001~004 语义 + v1.2 裁决覆盖）、Repository 写入规则
# （TV-DB-005~019）、协议校验/幂等（TV-MQTT/TV-PAYLOAD 可映射子集重放）、
# 命令生命周期（TV-CMD-015~018 语义）、查询计划无 SCAN（TV-DB-016）、
# WAL 异常退出恢复（R5，进程级 SIMULATED）。
# 产品版 TV-DB 批量执行器：harness_tvdb_product（供 Agent 05 的 --impl product 桥接）。
find_package(Qt6 REQUIRED COMPONENTS Test Sql)

# 仓库根（只读消费 tests/vectors/** 与 docs——均为 Agent 05 / Agent 00 资产）。
# 注意顺序：必须先对源目录 REALPATH（解析 junction 到真实路径），再词法上溯
# ——若先拼接 `../../..` 会被词法归一越过 junction 根（D:/BuildRequire/..）
# 导致 REALPATH 得到错误结果（D:/）。
get_filename_component(SIO_TESTS_REAL "${CMAKE_CURRENT_SOURCE_DIR}" REALPATH)
get_filename_component(SIO_REPO_ROOT "${SIO_TESTS_REAL}/../../.." REALPATH)
set(SIO_REPO_ROOT "${SIO_REPO_ROOT}" CACHE INTERNAL "repo root (realpath)" FORCE)
# 注：cmake 的 REALPATH 不解析 Windows junction（实测）；junction 构建下
# 此值会退化为错误路径，但测试进程运行时的 SIO_REPO_ROOT 环境变量优先
# （见 vectorPath/repoRoot() 的覆盖逻辑）——junction 构建跑 ctest 前须
# 设置该环境变量指向真实仓库根（API_USAGE §1）。in-repo 构建无需。

function(sio_add_test NAME)
    add_executable(${NAME} ${NAME}.cpp)
    target_include_directories(${NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(${NAME} PRIVATE
        SIO_REPO_ROOT="${SIO_REPO_ROOT}")
    target_link_libraries(${NAME} PRIVATE iot_infrastructure Qt6::Test Qt6::Sql)
    add_test(NAME ${NAME} COMMAND ${NAME})
    # 仓库根解析（vectorPath/repoRoot()）：in-repo 构建用编译期宏；
    # junction 构建须在 ctest 前导出 SIO_REPO_ROOT 环境变量指向真实仓库根
    #（勿在此处用 ENVIRONMENT 注入——cmake REALPATH 不解析 junction，
    # 注入值会是错误路径且覆盖用户环境变量）
    set_tests_properties(${NAME} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT6_BIN_DIR}")
endfunction()

# 供测试进程定位 Qt DLL（Windows 运行时 PATH 前置）
get_filename_component(QT6_BIN_DIR "${Qt6_DIR}/../../../bin" ABSOLUTE CACHE)

# 批量数据行数（默认对齐 REVIEW_T05-001 E2 量级的一半，保证测试时长可控；
# 门禁证据跑默认值即可覆盖查询计划形态，计时仅记录不作硬断言）
set(SIO_TVDB_BULK_N "60000" CACHE STRING "Rows per device for query-plan bulk test")

sio_add_test(tst_migration)
sio_add_test(tst_repository)
sio_add_test(tst_protocol_validation)
sio_add_test(tst_command_flow)
sio_add_test(tst_queryplans)
target_compile_definitions(tst_queryplans PRIVATE SIO_TVDB_BULK_N=${SIO_TVDB_BULK_N})
sio_add_test(tst_wal_recovery)

# ---- Agent 04 UI/Business 模块测试（ADR-0006 提案；Agent 05 复跑义务不变） ----
# sio_add_test 链接 iot_infrastructure；此处目标额外链接 Agent 04 库。
function(sio_add_ui_test NAME)
    add_executable(${NAME} ${NAME}.cpp)
    target_include_directories(${NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(${NAME} PRIVATE
        SIO_REPO_ROOT="${SIO_REPO_ROOT}")
    target_link_libraries(${NAME} PRIVATE iot_presentation Qt6::Test Qt6::Sql)
    # iot_presentation 传递 iot_business → iot_infrastructure（含 Widgets）
    add_test(NAME ${NAME} COMMAND ${NAME})
    set_tests_properties(${NAME} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT6_BIN_DIR}")
endfunction()

sio_add_ui_test(tst_business_commands)
sio_add_ui_test(tst_business_telemetry)
sio_add_ui_test(tst_business_history)
sio_add_ui_test(tst_presentation_widgets)

add_executable(harness_tvdb_product harness_tvdb_product/main.cpp)
target_include_directories(harness_tvdb_product PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(harness_tvdb_product PRIVATE SIO_REPO_ROOT="${SIO_REPO_ROOT}")
target_link_libraries(harness_tvdb_product PRIVATE iot_infrastructure Qt6::Sql)
add_test(NAME harness_tvdb_product COMMAND harness_tvdb_product --out "${CMAKE_CURRENT_BINARY_DIR}/tvdb_product_report")
set_tests_properties(harness_tvdb_product PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT6_BIN_DIR}")
