add_executable(core_api_test
    core_api_test.cc
)

target_link_libraries(core_api_test
    PRIVATE
        robot_replay_core
)

target_compile_features(core_api_test PRIVATE cxx_std_20)

if(MSVC)
    target_compile_options(core_api_test PRIVATE /W4)
else()
    target_compile_options(core_api_test PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME core_api_test COMMAND core_api_test)

add_executable(m1_engine_test
    m1_engine_test.cc
)

target_link_libraries(m1_engine_test
    PRIVATE
        robot_replay_core
)

target_compile_features(m1_engine_test PRIVATE cxx_std_20)

if(MSVC)
    target_compile_options(m1_engine_test PRIVATE /W4)
else()
    target_compile_options(m1_engine_test PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME m1_engine_test COMMAND m1_engine_test)

add_executable(selection_test
    selection_test.cc
)

target_link_libraries(selection_test
    PRIVATE
        robot_replay_core
)

target_compile_features(selection_test PRIVATE cxx_std_20)

if(MSVC)
    target_compile_options(selection_test PRIVATE /W4)
else()
    target_compile_options(selection_test PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME selection_test COMMAND selection_test)

add_executable(nezha_tof_workspace_test
    nezha_tof_workspace_test.cc
)

target_link_libraries(nezha_tof_workspace_test
    PRIVATE
        robot_replay_core
)

target_compile_definitions(nezha_tof_workspace_test
    PRIVATE
        ROBOT_REPLAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

target_compile_features(nezha_tof_workspace_test PRIVATE cxx_std_20)

if(MSVC)
    target_compile_options(nezha_tof_workspace_test PRIVATE /W4)
else()
    target_compile_options(nezha_tof_workspace_test PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME nezha_tof_workspace_test COMMAND nezha_tof_workspace_test)

add_executable(ui_menu_test
    ui_menu_test.cc
    ../src/app/log_list_model.h
    ../src/app/log_list_model.cc
    ../src/app/track_timeline_item.h
    ../src/app/track_timeline_item.cc
    ../src/app/app_view_model.h
    ../src/app/app_view_model.cc
    ../src/app/platform_window_stub.cc
)

target_include_directories(ui_menu_test
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
)

target_link_libraries(ui_menu_test
    PRIVATE
        robot_replay_render
        robot_replay_uiplugin
        Qt6::Test
)

target_compile_features(ui_menu_test PRIVATE cxx_std_20)

add_test(NAME ui_menu_test COMMAND ui_menu_test)
