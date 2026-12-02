set(PLATFORM_WINDOW_SOURCES
    platform_window.h
    app_icon_renderer.h
    app_icon_renderer.cc
)

set(APP_ICON_SOURCES)

if(APPLE)
    list(APPEND PLATFORM_WINDOW_SOURCES platform_window_macos.mm)
    set(MACOS_ICON_FILE "${CMAKE_SOURCE_DIR}/assets/icons/robot-replay.icns")
    set_source_files_properties(${MACOS_ICON_FILE}
        PROPERTIES MACOSX_PACKAGE_LOCATION "Resources"
    )
    list(APPEND APP_ICON_SOURCES ${MACOS_ICON_FILE})
elseif(WIN32)
    list(APPEND PLATFORM_WINDOW_SOURCES platform_window_win.cc)
    list(APPEND APP_ICON_SOURCES app_icon.rc)
else()
    list(APPEND PLATFORM_WINDOW_SOURCES platform_window_linux.cc)
endif()

qt_add_executable(robot_replay_app
    ${PLATFORM_WINDOW_SOURCES}
    ${APP_ICON_SOURCES}
    font_loader.h
    font_loader.cc
    log_list_model.h
    log_list_model.cc
    track_timeline_item.h
    track_timeline_item.cc
    app_view_model.h
    app_view_model.cc
    main.cc
)

set_target_properties(robot_replay_app
    PROPERTIES
        OUTPUT_NAME "RobotReplay"
)

if(APPLE)
    set_target_properties(robot_replay_app
        PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
    )
elseif(WIN32)
    set_target_properties(robot_replay_app
        PROPERTIES
            WIN32_EXECUTABLE TRUE
    )
endif()

qt_add_resources(robot_replay_app "app_icons"
    PREFIX "/icons"
    BASE "${CMAKE_SOURCE_DIR}/assets/icons"
    FILES
        "${CMAKE_SOURCE_DIR}/assets/icons/robot-replay.png"
)

target_include_directories(robot_replay_app
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_compile_definitions(robot_replay_app
    PRIVATE
        ROBOT_REPLAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

target_link_libraries(robot_replay_app
    PRIVATE
        robot_replay_core
        robot_replay_render
        robot_replay_ui
        robot_replay_uiplugin
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::OpenGL
)

if(ROBOT_REPLAY_GRPC_AVAILABLE)
    target_compile_definitions(robot_replay_app
        PRIVATE
            ROBOT_REPLAY_ENABLE_GRPC=1
    )
    target_link_libraries(robot_replay_app
        PRIVATE
            robot_replay_rpc
    )
    add_dependencies(robot_replay_app echo_algo_server)
endif()

if(APPLE)
    target_link_libraries(robot_replay_app PRIVATE "-framework AppKit")
    # 构建后将绑定字体目录同步进 macOS .app Bundle Resources/fonts（避免编译巨大 qrc C++ 数组）
    add_custom_command(TARGET robot_replay_app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/assets/fonts"
            "$<TARGET_BUNDLE_CONTENT_DIR:robot_replay_app>/Resources/fonts"
        COMMENT "Bundling fonts into RobotReplay.app/Contents/Resources/fonts"
    )
else()
    if(WIN32)
        target_link_libraries(robot_replay_app PRIVATE dwmapi user32 advapi32)
    elseif(UNIX)
        find_package(PkgConfig QUIET)
        if(PKG_CONFIG_FOUND)
            pkg_check_modules(GTK3 QUIET IMPORTED_TARGET gtk+-3.0 gdk-x11-3.0 x11)
        endif()
        if(TARGET PkgConfig::GTK3)
            target_compile_definitions(robot_replay_app PRIVATE ROBOT_REPLAY_HAS_GTK3=1)
            target_link_libraries(robot_replay_app PRIVATE PkgConfig::GTK3)
            message(STATUS "Robot Replay Linux GNOME HeaderBar enabled via GTK3")
        else()
            message(WARNING "GTK3/X11 packages (gtk+-3.0, gdk-x11-3.0, x11) not found; "
                            "Linux GNOME HeaderBar menu integration disabled.")
        endif()
    endif()
    add_custom_command(TARGET robot_replay_app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/assets/fonts"
            "$<TARGET_FILE_DIR:robot_replay_app>/assets/fonts"
        COMMENT "Copying bundled fonts alongside executable"
    )
endif()

target_compile_features(robot_replay_app PRIVATE cxx_std_20)

if(MSVC)
    target_compile_options(robot_replay_app PRIVATE /W4)
else()
    target_compile_options(robot_replay_app PRIVATE -Wall -Wextra -Wpedantic)
endif()
