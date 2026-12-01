# 纯 C++ 算法静态库（零 gRPC / 零 Protobuf / 零 Qt / 零回放框架依赖）
add_library(echo_algo STATIC
    algo_module.h
    echo_algo.h
    echo_algo.cc
)

target_include_directories(echo_algo
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_compile_features(echo_algo PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(echo_algo PRIVATE /W4)
else()
    target_compile_options(echo_algo PRIVATE -Wall -Wextra -Wpedantic)
endif()
