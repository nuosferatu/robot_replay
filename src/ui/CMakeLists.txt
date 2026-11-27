qt_add_library(robot_replay_ui STATIC)

set_source_files_properties(theme/Theme.qml
    PROPERTIES
        QT_QML_SINGLETON_TYPE TRUE
        QT_RESOURCE_ALIAS "Theme.qml"
)

set_source_files_properties(components/AppButton.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppButton.qml"
)
set_source_files_properties(components/AppToggle.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppToggle.qml"
)
set_source_files_properties(components/AppDropdown.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppDropdown.qml"
)
set_source_files_properties(components/AppPopupMenu.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppPopupMenu.qml"
)
set_source_files_properties(components/AppSpeedController.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppSpeedController.qml"
)
set_source_files_properties(components/AppTimelineSlider.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppTimelineSlider.qml"
)
set_source_files_properties(components/AppStatusStrip.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppStatusStrip.qml"
)
set_source_files_properties(components/AppPanel.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppPanel.qml"
)
set_source_files_properties(views/SettingsWindow.qml
    PROPERTIES QT_RESOURCE_ALIAS "SettingsWindow.qml"
)
set_source_files_properties(views/Main.qml
    PROPERTIES QT_RESOURCE_ALIAS "Main.qml"
)

qt_add_qml_module(robot_replay_ui
    URI RobotReplay
    VERSION 1.0
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/RobotReplay
    QML_FILES
        theme/Theme.qml
        components/AppButton.qml
        components/AppToggle.qml
        components/AppDropdown.qml
        components/AppPopupMenu.qml
        components/AppSpeedController.qml
        components/AppTimelineSlider.qml
        components/AppStatusStrip.qml
        components/AppPanel.qml
        views/SettingsWindow.qml
        views/Main.qml
)

target_link_libraries(robot_replay_ui
    PUBLIC
        Qt6::Qml
        Qt6::Quick
)
