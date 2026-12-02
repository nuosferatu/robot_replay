cmake_minimum_required(VERSION 3.16)

project(tof_dynamic_obstacle_sim VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(ROBOT_REPLAY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(ROBOT_REPLAY_ALGO_SDK_DIR "${ROBOT_REPLAY_ROOT}/algo_sdk" CACHE PATH
    "Path to robot_replay/algo_sdk directory")
set(SHARE_DIR_PATH "${ROBOT_REPLAY_ROOT}/SHARE_DIR" CACHE PATH
    "Path to SHARE_DIR containing 3rdparty dependencies and runtime")

# 1. 引入 Robot Replay 独立算法进程 SDK（零 Qt6 / 零主程序核心库依赖）
add_subdirectory("${ROBOT_REPLAY_ALGO_SDK_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/robot_replay_algo_sdk")

# 2. 使用 SHARE_DIR/3rdparty 内的 Nezha、OpenCV 3.4.15 与运行时依赖（无外部仓库路径依赖）
set(PATH_THIRDPARTY "${SHARE_DIR_PATH}/3rdparty")
set(OpenCV_DIR "${PATH_THIRDPARTY}/opencv/3.4.15/share/OpenCV" CACHE PATH
    "OpenCV 3.4.15 configuration for Nezha SDK" FORCE)
find_package(OpenCV 3.4.15 EXACT CONFIG REQUIRED NO_DEFAULT_PATH)
find_package(OpenMP REQUIRED)

set(NEZHA_RUNTIME_DIR "${PATH_THIRDPARTY}/runtime" CACHE PATH
    "Directory containing Nezha runtime shared libraries")
set(NEZHA_RUNTIME_LIBRARIES)
foreach(LIBRARY_NAME inferbackend MNN2 mbedtls mbedx509 mbedcrypto)
    find_library(NEZHA_${LIBRARY_NAME}_LIBRARY NAMES ${LIBRARY_NAME}
        HINTS "${NEZHA_RUNTIME_DIR}" NO_DEFAULT_PATH)
    if(NOT NEZHA_${LIBRARY_NAME}_LIBRARY)
        message(FATAL_ERROR
            "Nezha runtime library '${LIBRARY_NAME}' not found in ${NEZHA_RUNTIME_DIR}")
    endif()
    list(APPEND NEZHA_RUNTIME_LIBRARIES "${NEZHA_${LIBRARY_NAME}_LIBRARY}")
endforeach()

function(add_nezha_sdk_target)
    include("${PATH_THIRDPARTY}/nezha/cmake/perceptor_project.cmake")
endfunction()
add_nezha_sdk_target()
target_link_libraries(perceptor INTERFACE OpenMP::OpenMP_CXX ${NEZHA_RUNTIME_LIBRARIES})

set(NEZHA_DEFAULT_TOF_CONFIG_PATH
    "/workspace/SHARE_DIR/tof_dynamic_obstacle_sim/dynamic_obstacle_tof.conf")

# 3. 构建独立 gRPC 算法进程可执行文件 tof_dynamic_obstacle_sim
add_executable(tof_dynamic_obstacle_sim
    tof_dynamic_obstacle_sim.h
    tof_dynamic_obstacle_sim.cc
    main.cc
)

target_include_directories(tof_dynamic_obstacle_sim
    SYSTEM PRIVATE
        ${OpenCV_INCLUDE_DIRS}
)

target_compile_definitions(tof_dynamic_obstacle_sim
    PRIVATE
        NEZHA_DEFAULT_TOF_CONFIG_PATH="${NEZHA_DEFAULT_TOF_CONFIG_PATH}"
)

target_compile_options(tof_dynamic_obstacle_sim
    PRIVATE
        -idirafter /usr/include
)

target_link_libraries(tof_dynamic_obstacle_sim
    PRIVATE
        robot_replay::algo_sdk
        perceptor
        ${OpenCV_LIBS}
)

target_link_options(tof_dynamic_obstacle_sim
    PRIVATE
        --sysroot=/
        -no-pie
        -Wl,--no-as-needed
        -Wl,--disable-new-dtags
        "-Wl,-rpath-link,${SHARE_DIR_PATH}/tof_dynamic_obstacle_sim/runtime"
)

set_target_properties(tof_dynamic_obstacle_sim PROPERTIES
    BUILD_RPATH "$ORIGIN/runtime;${OpenCV_INSTALL_PATH}/lib;${NEZHA_RUNTIME_DIR}"
    INSTALL_RPATH "$ORIGIN/runtime;${OpenCV_INSTALL_PATH}/lib;${NEZHA_RUNTIME_DIR}"
)
