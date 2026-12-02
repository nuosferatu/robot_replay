cmake_minimum_required(VERSION 3.16)

project(external_algo_example VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 通过独立 CMake 子工程引入 Robot Replay Algo SDK（零 Qt6 / 零主程序耦合）
set(ROBOT_REPLAY_ALGO_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH
    "Path to robot_replay/algo_sdk directory")
add_subdirectory("${ROBOT_REPLAY_ALGO_SDK_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/robot_replay_algo_sdk")

add_executable(external_algo_server
    example_algo_server.cc
)

target_link_libraries(external_algo_server
    PRIVATE
        robot_replay::algo_sdk
)

# 若外部第三方静态库含非 PIC 重定位（如 libperceptor.a），可直接在独立子工程中追加：
# target_link_options(external_algo_server PRIVATE -no-pie -Wl,--no-as-needed)
