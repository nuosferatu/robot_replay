cmake_minimum_required(VERSION 3.22)

project(robot_replay
    VERSION 0.1.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 在 macOS（Homebrew）、Linux 和 Windows 上支持标准 Qt6 查找路径
if(APPLE)
    enable_language(OBJCXX)
    if(EXISTS "/opt/homebrew/opt/qt")
        list(APPEND CMAKE_PREFIX_PATH "/opt/homebrew/opt/qt")
    endif()
elseif(MSVC)
    # 统一 MSVC 源码与执行字符集为 UTF-8，与 macOS / Linux 行为严格一致
    add_compile_options(/utf-8)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick OpenGL Test)

qt_standard_project_setup(REQUIRES 6.5)

option(ROBOT_REPLAY_BUILD_TESTS "Build unit tests for core modules" ON)

add_subdirectory(src/core)
add_subdirectory(src/render)
add_subdirectory(src/ui)
add_subdirectory(src/app)

if(ROBOT_REPLAY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
