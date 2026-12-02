cmake_minimum_required(VERSION 3.16)

# Robot Replay 独立算法进程 CMake 子工程 SDK：
# 供任意外部第三方算法库工程（含私有静态库/动态库、OpenCV 3.4.15、-no-pie、MNN 等独立构建环境）
# 通过 add_subdirectory(<robot_replay>/algo_sdk ...) 直接引入，零 Qt6 / 零 robot_replay_core 依赖。

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(robot_replay_algo_sdk VERSION 0.1.0 LANGUAGES CXX)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

get_filename_component(ROBOT_REPLAY_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(ROBOT_REPLAY_SDK_PROTO_DIR "${ROBOT_REPLAY_SDK_ROOT}/proto")
set(ROBOT_REPLAY_SDK_SRC_DIR "${ROBOT_REPLAY_SDK_ROOT}/src")

# 1. 查找 protoc、grpc_cpp_plugin 与 grpc++ / protobuf（允许父工程提前指定变量或目标）
if(NOT PROTOC_EXECUTABLE)
    find_program(PROTOC_EXECUTABLE protoc REQUIRED)
endif()
if(NOT GRPC_CPP_PLUGIN_EXECUTABLE)
    find_program(GRPC_CPP_PLUGIN_EXECUTABLE grpc_cpp_plugin REQUIRED)
endif()
if(NOT TARGET PkgConfig::GRPC_DEPS)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GRPC_DEPS REQUIRED IMPORTED_TARGET grpc++ protobuf)
endif()

# 2. 纯头文件算法接口库（robot_replay::algo_api）
if(NOT TARGET robot_replay_algo_api)
    add_library(robot_replay_algo_api INTERFACE)
    add_library(robot_replay::algo_api ALIAS robot_replay_algo_api)
    target_include_directories(robot_replay_algo_api
        INTERFACE
            "${ROBOT_REPLAY_SDK_SRC_DIR}"
    )
    target_compile_features(robot_replay_algo_api INTERFACE cxx_std_17)
endif()

# 3. 公共 gRPC / Protobuf 协议库（robot_replay::proto）
if(NOT TARGET robot_replay_proto)
    set(SDK_PROTO_FILE "${ROBOT_REPLAY_SDK_PROTO_DIR}/algo_service.proto")
    set(SDK_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
    file(MAKE_DIRECTORY "${SDK_GENERATED_DIR}")

    set(SDK_PROTO_SRC "${SDK_GENERATED_DIR}/algo_service.pb.cc")
    set(SDK_PROTO_HDR "${SDK_GENERATED_DIR}/algo_service.pb.h")
    set(SDK_GRPC_SRC "${SDK_GENERATED_DIR}/algo_service.grpc.pb.cc")
    set(SDK_GRPC_HDR "${SDK_GENERATED_DIR}/algo_service.grpc.pb.h")

    add_custom_command(
        OUTPUT "${SDK_PROTO_SRC}" "${SDK_PROTO_HDR}" "${SDK_GRPC_SRC}" "${SDK_GRPC_HDR}"
        COMMAND "${PROTOC_EXECUTABLE}"
            --cpp_out="${SDK_GENERATED_DIR}"
            --grpc_out="${SDK_GENERATED_DIR}"
            --plugin=protoc-gen-grpc="${GRPC_CPP_PLUGIN_EXECUTABLE}"
            -I "${ROBOT_REPLAY_SDK_PROTO_DIR}"
            "${SDK_PROTO_FILE}"
        DEPENDS "${SDK_PROTO_FILE}"
        COMMENT "[robot_replay_algo_sdk] Generating Protobuf & gRPC C++ sources"
    )

    add_library(robot_replay_proto STATIC
        "${SDK_PROTO_SRC}"
        "${SDK_PROTO_HDR}"
        "${SDK_GRPC_SRC}"
        "${SDK_GRPC_HDR}"
    )
    add_library(robot_replay::proto ALIAS robot_replay_proto)

    target_include_directories(robot_replay_proto
        PUBLIC
            "${SDK_GENERATED_DIR}"
    )
    target_link_libraries(robot_replay_proto
        PUBLIC
            PkgConfig::GRPC_DEPS
    )
    target_compile_features(robot_replay_proto PUBLIC cxx_std_17)
endif()

# 4. 独立算法进程宿主框架库（robot_replay::algo_runner）
if(NOT TARGET robot_replay_algo_runner)
    add_library(robot_replay_algo_runner STATIC
        "${ROBOT_REPLAY_SDK_SRC_DIR}/rpc/algo_message_codec.h"
        "${ROBOT_REPLAY_SDK_SRC_DIR}/rpc/algo_message_codec.cc"
        "${ROBOT_REPLAY_SDK_SRC_DIR}/rpc/algo_runner.h"
        "${ROBOT_REPLAY_SDK_SRC_DIR}/rpc/algo_runner.cc"
    )
    add_library(robot_replay::algo_runner ALIAS robot_replay_algo_runner)

    target_include_directories(robot_replay_algo_runner
        PUBLIC
            "${ROBOT_REPLAY_SDK_SRC_DIR}"
    )
    target_link_libraries(robot_replay_algo_runner
        PUBLIC
            robot_replay_algo_api
            robot_replay_proto
    )
    target_compile_features(robot_replay_algo_runner PUBLIC cxx_std_17)

    if(MSVC)
        target_compile_options(robot_replay_algo_runner PRIVATE /W4)
    else()
        target_compile_options(robot_replay_algo_runner PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

# 5. 一站式聚合目标（外部子工程直接 link robot_replay::algo_sdk 即可）
if(NOT TARGET robot_replay_algo_sdk)
    add_library(robot_replay_algo_sdk INTERFACE)
    add_library(robot_replay::algo_sdk ALIAS robot_replay_algo_sdk)
    target_link_libraries(robot_replay_algo_sdk
        INTERFACE
            robot_replay_algo_api
            robot_replay_proto
            robot_replay_algo_runner
    )
endif()
