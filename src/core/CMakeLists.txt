add_library(robot_replay_core STATIC
    api/json_value.h
    api/json_value.cc
    api/command_registry.h
    api/command_registry.cc
    api/probe_registry.h
    api/probe_registry.cc
    api/trace_buffer.h
    api/trace_buffer.cc
    model/data_types.h
    model/snapshot.h
    parsers/file_parser.h
    parsers/builtin_parsers.h
    parsers/builtin_parsers.cc
    parsers/nezha_parsers.h
    parsers/nezha_parsers.cc
    parsers/text_log_stream_parser.h
    parsers/text_log_stream_parser.cc
    storage/timeline_store.h
    storage/timeline_store.cc
    storage/staging_queue.h
    storage/dual_buffer_loader.h
    storage/dual_buffer_loader.cc
    storage/config_store.h
    storage/config_store.cc
    storage/path_utf8.h
    playback/playback_controller.h
    playback/playback_controller.cc
    workspace/workspace_config_schema.h
    workspace/simulation_workspace.h
    workspace/default_workspace.h
    workspace/default_workspace.cc
    workspace/tof_dynamic_obstacle_workspace.h
    workspace/tof_dynamic_obstacle_workspace.cc
    workspace/workspace_registry.h
    workspace/workspace_registry.cc
    selection/selection_types.h
    selection/scene_picker.h
    selection/scene_picker.cc
    state/renderer_config.h
    state/app_state.h
    state/app_controller.h
    state/app_controller.cc
)

target_include_directories(robot_replay_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_compile_features(robot_replay_core PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(robot_replay_core PRIVATE /W4)
else()
    target_compile_options(robot_replay_core PRIVATE -Wall -Wextra -Wpedantic)
endif()
