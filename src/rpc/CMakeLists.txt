set(PROTO_DIR "${CMAKE_SOURCE_DIR}/proto")
set(PROTO_FILE "${PROTO_DIR}/algo_service.proto")
set(GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GENERATED_DIR}")

set(PROTO_SRC "${GENERATED_DIR}/algo_service.pb.cc")
set(PROTO_HDR "${GENERATED_DIR}/algo_service.pb.h")
set(GRPC_SRC "${GENERATED_DIR}/algo_service.grpc.pb.cc")
set(GRPC_HDR "${GENERATED_DIR}/algo_service.grpc.pb.h")

add_custom_command(
    OUTPUT "${PROTO_SRC}" "${PROTO_HDR}" "${GRPC_SRC}" "${GRPC_HDR}"
    COMMAND "${PROTOC_EXECUTABLE}"
        --cpp_out="${GENERATED_DIR}"
        --grpc_out="${GENERATED_DIR}"
        --plugin=protoc-gen-grpc="${GRPC_CPP_PLUGIN_EXECUTABLE}"
        -I "${PROTO_DIR}"
        "${PROTO_FILE}"
    DEPENDS "${PROTO_FILE}"
    COMMENT "Generating Protobuf and gRPC C++ sources from algo_service.proto"
)

# 1. 公共协议生成库（Protobuf + gRPC Stub/Service）
add_library(robot_replay_proto STATIC
    ${PROTO_SRC}
    ${PROTO_HDR}
    ${GRPC_SRC}
    ${GRPC_HDR}
)
add_library(robot_replay::proto ALIAS robot_replay_proto)

target_include_directories(robot_replay_proto
    PUBLIC
        "${GENERATED_DIR}"
)

target_link_libraries(robot_replay_proto
    PUBLIC
        PkgConfig::GRPC_DEPS
)

target_compile_features(robot_replay_proto PUBLIC cxx_std_17)

# 2. 独立算法进程宿主框架库（仅依赖纯算法接口与 Proto，不依赖 echo_algo 或 robot_replay_core）
add_library(robot_replay_algo_runner STATIC
    algo_message_codec.h
    algo_message_codec.cc
    algo_runner.h
    algo_runner.cc
)
add_library(robot_replay::algo_runner ALIAS robot_replay_algo_runner)

target_include_directories(robot_replay_algo_runner
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/..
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

# 3. 封装测试静态库 libecho_algo.a 的独立算法可执行进程
add_executable(echo_algo_server
    echo_algo_server_main.cc
)

target_link_libraries(echo_algo_server
    PRIVATE
        robot_replay_algo_runner
        echo_algo
)

target_compile_features(echo_algo_server PRIVATE cxx_std_20)

if(MSVC)
    target_compile_options(echo_algo_server PRIVATE /W4)
else()
    target_compile_options(echo_algo_server PRIVATE -Wall -Wextra -Wpedantic)
endif()

# 4. 回放侧 gRPC 适配层、子进程托管、通用桥接与 Echo 工作区
add_library(robot_replay_rpc STATIC
    record_codec.h
    record_codec.cc
    subprocess_manager.h
    subprocess_manager.cc
    algo_rpc_client.h
    algo_rpc_client.cc
    grpc_algo_bridge.h
    grpc_algo_bridge.cc
    grpc_echo_workspace.h
    grpc_echo_workspace.cc
    tof_dynamic_obstacle_sim_workspace.h
    tof_dynamic_obstacle_sim_workspace.cc
)

target_include_directories(robot_replay_rpc
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_compile_definitions(robot_replay_rpc
    PRIVATE
        ROBOT_REPLAY_ECHO_SERVER_BIN="$<TARGET_FILE:echo_algo_server>"
)

target_link_libraries(robot_replay_rpc
    PUBLIC
        robot_replay_core
        robot_replay_proto
)

target_compile_features(robot_replay_rpc PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(robot_replay_rpc PRIVATE /W4)
else()
    target_compile_options(robot_replay_rpc PRIVATE -Wall -Wextra -Wpedantic)
endif()
