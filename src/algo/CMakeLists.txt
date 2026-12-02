# 纯 C++ 算法头文件接口库（零 gRPC / 零 Protobuf / 零 Qt / 零回放框架依赖）
add_library(robot_replay_algo_api INTERFACE)
add_library(robot_replay::algo_api ALIAS robot_replay_algo_api)

target_include_directories(robot_replay_algo_api
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_compile_features(robot_replay_algo_api INTERFACE cxx_std_17)

# 纯 C++ 测试算法静态库（Echo / Passthrough）
add_library(echo_algo STATIC
    algo_module.h
    echo_algo.h
    echo_algo.cc
)

target_link_libraries(echo_algo
    PUBLIC
        robot_replay_algo_api
)

target_compile_features(echo_algo PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(echo_algo PRIVATE /W4)
else()
    target_compile_options(echo_algo PRIVATE -Wall -Wextra -Wpedantic)
endif()
