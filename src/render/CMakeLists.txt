add_library(robot_replay_render STATIC
    camera_math.h
    gl_viewport_item.h
    gl_viewport_item.cc
    stl_loader.h
    stl_loader.cc
)

target_include_directories(robot_replay_render
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_compile_definitions(robot_replay_render
    PRIVATE
        ROBOT_REPLAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

target_link_libraries(robot_replay_render
    PUBLIC
        robot_replay_core
        Qt6::Core
        Qt6::Gui
        Qt6::Quick
        Qt6::OpenGL
)

target_compile_features(robot_replay_render PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(robot_replay_render PRIVATE /W4)
else()
    target_compile_options(robot_replay_render PRIVATE -Wall -Wextra -Wpedantic)
endif()
