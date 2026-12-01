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

option(ROBOT_REPLAY_BUILD_GUI "Build Qt6 GUI application and OpenGL renderer" ON)
option(ROBOT_REPLAY_BUILD_TESTS "Build unit tests for core modules" ON)
option(ROBOT_REPLAY_ENABLE_GRPC "Enable out-of-process gRPC algorithm bridge and echo server" ON)

if(ROBOT_REPLAY_BUILD_GUI)
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick OpenGL Test)
    qt_standard_project_setup(REQUIRES 6.5)
endif()

set(ROBOT_REPLAY_GRPC_AVAILABLE OFF)
if(ROBOT_REPLAY_ENABLE_GRPC)
    find_program(PROTOC_EXECUTABLE protoc)
    find_program(GRPC_CPP_PLUGIN_EXECUTABLE grpc_cpp_plugin)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(GRPC_DEPS QUIET IMPORTED_TARGET grpc++ protobuf)
    endif()

    if(PROTOC_EXECUTABLE AND GRPC_CPP_PLUGIN_EXECUTABLE AND TARGET PkgConfig::GRPC_DEPS)
        set(ROBOT_REPLAY_GRPC_AVAILABLE ON)
        message(STATUS "Robot Replay gRPC bridge enabled (protoc: ${PROTOC_EXECUTABLE})")
    else()
        message(WARNING
            "ROBOT_REPLAY_ENABLE_GRPC is ON, but protoc/grpc_cpp_plugin/grpc++/protobuf were not all found; "
            "skipping gRPC algorithm bridge targets.")
    endif()
endif()

add_subdirectory(src/core)
add_subdirectory(src/algo)
if(ROBOT_REPLAY_GRPC_AVAILABLE)
    add_subdirectory(src/rpc)
endif()
if(ROBOT_REPLAY_BUILD_GUI)
    add_subdirectory(src/render)
    add_subdirectory(src/ui)
    add_subdirectory(src/app)
endif()

if(ROBOT_REPLAY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
