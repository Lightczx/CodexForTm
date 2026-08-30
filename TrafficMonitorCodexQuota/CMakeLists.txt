cmake_minimum_required(VERSION 3.20)

project(TrafficMonitorCodexQuota VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(TM_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/TrafficMonitorSDK")

if(NOT EXISTS "${TM_SDK_DIR}/include/PluginInterface.h")
    message(FATAL_ERROR
        "TrafficMonitor SDK header is missing. Restore third_party/TrafficMonitorSDK/include/PluginInterface.h.")
endif()

add_library(TrafficMonitorCodexQuota SHARED
    "src/CodexQuotaPlugin.cpp"
    "src/CodexUsageClient.cpp"
)

target_include_directories(TrafficMonitorCodexQuota PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${TM_SDK_DIR}/include"
)

target_compile_definitions(TrafficMonitorCodexQuota PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

if(MSVC)
    target_compile_options(TrafficMonitorCodexQuota PRIVATE /W4 /permissive- /utf-8)
endif()

target_link_libraries(TrafficMonitorCodexQuota PRIVATE winhttp)

set_target_properties(TrafficMonitorCodexQuota PROPERTIES
    OUTPUT_NAME "TrafficMonitorCodexQuota"
    PREFIX ""
)

include(CTest)
if(BUILD_TESTING)
    add_executable(CodexUsageClientTests
        "tests/CodexUsageClientTests.cpp"
        "src/CodexUsageClient.cpp"
    )

    target_include_directories(CodexUsageClientTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(CodexUsageClientTests PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )

    if(MSVC)
        target_compile_options(CodexUsageClientTests PRIVATE /W4 /permissive- /utf-8)
    endif()

    target_link_libraries(CodexUsageClientTests PRIVATE winhttp)
    add_test(NAME CodexUsageClientTests COMMAND CodexUsageClientTests)

    add_executable(TrafficMonitorPluginAbiTests
        "tests/TrafficMonitorPluginAbiTests.cpp"
    )
    target_include_directories(TrafficMonitorPluginAbiTests PRIVATE "${TM_SDK_DIR}/include")
    target_compile_definitions(TrafficMonitorPluginAbiTests PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    if(MSVC)
        target_compile_options(TrafficMonitorPluginAbiTests PRIVATE /W4 /permissive- /utf-8)
    endif()
    add_test(
        NAME TrafficMonitorPluginAbiTests
        COMMAND TrafficMonitorPluginAbiTests "$<TARGET_FILE:TrafficMonitorCodexQuota>"
    )
endif()
