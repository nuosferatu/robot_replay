qt_add_library(robot_replay_ui STATIC)

set_source_files_properties(theme/Theme.qml
    PROPERTIES
        QT_QML_SINGLETON_TYPE TRUE
        QT_RESOURCE_ALIAS "Theme.qml"
)
set_source_files_properties(theme/TooltipBus.qml
    PROPERTIES
        QT_QML_SINGLETON_TYPE TRUE
        QT_RESOURCE_ALIAS "TooltipBus.qml"
)
set_source_files_properties(theme/I18n.qml
    PROPERTIES
        QT_QML_SINGLETON_TYPE TRUE
        QT_RESOURCE_ALIAS "I18n.qml"
)

set_source_files_properties(components/AppButton.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppButton.qml"
)
set_source_files_properties(components/AppTextField.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppTextField.qml"
)
set_source_files_properties(components/AppToggle.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppToggle.qml"
)
set_source_files_properties(components/AppRadioGroup.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppRadioGroup.qml"
)
set_source_files_properties(components/AppSliderInput.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppSliderInput.qml"
)
set_source_files_properties(components/AppDropdown.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppDropdown.qml"
)
set_source_files_properties(components/AppPopupMenu.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppPopupMenu.qml"
)
set_source_files_properties(components/AppMenuBar.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppMenuBar.qml"
)
set_source_files_properties(components/AppTitleBar.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppTitleBar.qml"
)
set_source_files_properties(components/AppWindowFrame.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppWindowFrame.qml"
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
set_source_files_properties(components/LogPanelView.qml
    PROPERTIES QT_RESOURCE_ALIAS "LogPanelView.qml"
)
set_source_files_properties(components/DetailsPanelView.qml
    PROPERTIES QT_RESOURCE_ALIAS "DetailsPanelView.qml"
)
set_source_files_properties(components/ImagesPanelView.qml
    PROPERTIES QT_RESOURCE_ALIAS "ImagesPanelView.qml"
)
set_source_files_properties(components/SelectionPanelView.qml
    PROPERTIES QT_RESOURCE_ALIAS "SelectionPanelView.qml"
)
set_source_files_properties(components/UiDebugOverlay.qml
    PROPERTIES QT_RESOURCE_ALIAS "UiDebugOverlay.qml"
)
set_source_files_properties(components/AppTooltipLayer.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppTooltipLayer.qml"
)
set_source_files_properties(components/AppTooltipArea.qml
    PROPERTIES QT_RESOURCE_ALIAS "AppTooltipArea.qml"
)
set_source_files_properties(views/SettingsWindow.qml
    PROPERTIES QT_RESOURCE_ALIAS "SettingsWindow.qml"
)
set_source_files_properties(views/AboutWindow.qml
    PROPERTIES QT_RESOURCE_ALIAS "AboutWindow.qml"
)
set_source_files_properties(views/ConfigurationWindow.qml
    PROPERTIES QT_RESOURCE_ALIAS "ConfigurationWindow.qml"
)
set_source_files_properties(views/TracksWindow.qml
    PROPERTIES QT_RESOURCE_ALIAS "TracksWindow.qml"
)
set_source_files_properties(views/UnsavedChangesWindow.qml
    PROPERTIES QT_RESOURCE_ALIAS "UnsavedChangesWindow.qml"
)
set_source_files_properties(views/DirectoryPickerWindow.qml
    PROPERTIES QT_RESOURCE_ALIAS "DirectoryPickerWindow.qml"
)
set_source_files_properties(views/Main.qml
    PROPERTIES QT_RESOURCE_ALIAS "Main.qml"
)

qt_add_qml_module(robot_replay_ui
    URI RobotReplay
    VERSION 1.0
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/RobotReplay
    SOURCES
        tinted_icon_item.h
        tinted_icon_item.cc
    QML_FILES
        theme/Theme.qml
        theme/TooltipBus.qml
        theme/I18n.qml
        components/AppButton.qml
        components/AppTextField.qml
        components/AppToggle.qml
        components/AppRadioGroup.qml
        components/AppSliderInput.qml
        components/AppDropdown.qml
        components/AppPopupMenu.qml
        components/AppMenuBar.qml
        components/AppTitleBar.qml
        components/AppWindowFrame.qml
        components/AppSpeedController.qml
        components/AppTimelineSlider.qml
        components/AppStatusStrip.qml
        components/AppPanel.qml
        components/LogPanelView.qml
        components/DetailsPanelView.qml
        components/ImagesPanelView.qml
        components/SelectionPanelView.qml
        components/UiDebugOverlay.qml
        components/AppTooltipLayer.qml
        components/AppTooltipArea.qml
        views/AboutWindow.qml
        views/SettingsWindow.qml
        views/ConfigurationWindow.qml
        views/TracksWindow.qml
        views/UnsavedChangesWindow.qml
        views/DirectoryPickerWindow.qml
        views/Main.qml
)

# 将界面单色图标打包进 UI 静态库资源，供主程序与 UI 自动化测试共享
qt_add_resources(robot_replay_ui "ui_icons"
    PREFIX "/ui_icons"
    BASE "${CMAKE_SOURCE_DIR}/assets/icons"
    FILES
        "${CMAKE_SOURCE_DIR}/assets/icons/add_card.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/backward.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/browse.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/card_collapsed.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/card_expanded.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/checked.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/close.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/configuration.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/copy.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/dropdown_off.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/dropdown_on.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/favorites.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/forward.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/go.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/inside.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/locate.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/max_speed.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/maximize.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/minimize.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/minus.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/next.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/outside.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/pause.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/play.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/plus.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/previous.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/remove.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/restore.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/robot-replay.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/stop.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/tracks.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/undo.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/up.png"
        "${CMAKE_SOURCE_DIR}/assets/icons/workdir.png"
)

# 将外部 UI Tooltip 文案配置文件打包进 UI 静态库资源（运行时允许用户配置目录同名文件覆盖）
qt_add_resources(robot_replay_ui "ui_config"
    PREFIX "/ui_config"
    BASE "${CMAKE_SOURCE_DIR}/assets/config"
    FILES
        "${CMAKE_SOURCE_DIR}/assets/config/tooltips.json"
        "${CMAKE_SOURCE_DIR}/assets/config/tooltips_zh_CN.json"
)

target_link_libraries(robot_replay_ui
    PUBLIC
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
)
