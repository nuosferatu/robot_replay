import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 工业风模态偏好设置窗口（统一无边框直角外壳 + 1px 外框 + 自绘标题栏）：
// - 固定尺寸，底部内置 3 行实时状态栏展示当前悬浮设置项的完整说明；
// - 每行设置项名称在左、可选项目在右；
// - 右上角与标题栏右键菜单均仅提供 Close。
Window {
    id: settingsWindow
    objectName: "settingsWindow"

    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    readonly property int contentPadding: Theme.spacingMd
    readonly property int rowWidth: 420
    readonly property int themeOptionWidth: 113
    readonly property int iconOptionWidth: 113
    readonly property int statusBarHeight: 60
    readonly property int targetWidth: rowWidth + contentPadding * 2 + 2
    readonly property int targetHeight: contentColumn.implicitHeight + contentPadding * 2 + statusBarHeight + Theme.titleBarHeight + 2

    width: targetWidth
    height: targetHeight
    minimumWidth: targetWidth
    minimumHeight: targetHeight
    maximumWidth: targetWidth
    maximumHeight: targetHeight

    title: "Preferences"
    color: Theme.bgSurface
    modality: Qt.ApplicationModal
    flags: Qt.Dialog | Qt.FramelessWindowHint
    visible: AppViewModel.settingsWindowOpen

    onVisibleChanged: {
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(settingsWindow.contentItem)
        settingsWindowFrame.closeContextMenu()
        if (visible) {
            AppViewModel.configureWindow(settingsWindow, true)
        }
    }

    onClosing: function(closeEvent) {
        void closeEvent
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(settingsWindow.contentItem)
        settingsWindowFrame.closeContextMenu()
        if (AppViewModel.settingsWindowOpen) {
            AppViewModel.setSettingsWindowOpen(false)
        }
    }

    AppWindowFrame {
        id: settingsWindowFrame
        objectName: "settingsWindowFrame"
        anchors.fill: parent
        targetWindow: settingsWindow
        title: settingsWindow.title
        backgroundColor: Theme.bgSurface
        resizable: false
        showClose: true
        titleBarContextMenuItems: [
            { id: "close", label: "Close" }
        ]
        onCloseRequested: AppViewModel.setSettingsWindowOpen(false)
        onContextMenuActionTriggered: function(actionId) {
            if (actionId === "close") {
                AppViewModel.setSettingsWindowOpen(false)
            }
        }

        Column {
            id: contentColumn
            objectName: "settingsContent"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: settingsWindow.contentPadding
            spacing: Theme.spacingSm

        // 设置项 1：主题模式（左标签，右可选项：Dark / Light）
        Item {
            objectName: "settingsRowTheme"
            width: parent.width
            height: Theme.controlHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.theme_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: "Theme"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                AppButton {
                    text: "Dark"
                    implicitWidth: settingsWindow.themeOptionWidth
                    active: AppViewModel.themeMode === "dark"
                    statusHint: TooltipBus.text("preferences.theme_dark")
                    onClicked: AppViewModel.setTheme("dark")
                }

                AppButton {
                    text: "Light"
                    implicitWidth: settingsWindow.themeOptionWidth
                    active: AppViewModel.themeMode === "light"
                    statusHint: TooltipBus.text("preferences.theme_light")
                    onClicked: AppViewModel.setTheme("light")
                }
            }
        }

        // 设置项 2：应用图标风格（左标签，右可选项）
        Item {
            objectName: "settingsRowAppIcon"
            width: parent.width
            height: Theme.controlHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.app_icon_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: "App Icon"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                AppButton {
                    text: "Rounded"
                    implicitWidth: settingsWindow.iconOptionWidth
                    active: AppViewModel.iconStyle === "rounded"
                    statusHint: TooltipBus.text("preferences.app_icon_rounded")
                    onClicked: AppViewModel.setIconStyle("rounded")
                }

                AppButton {
                    text: "Borderless"
                    implicitWidth: settingsWindow.iconOptionWidth
                    active: AppViewModel.iconStyle === "borderless"
                    statusHint: TooltipBus.text("preferences.app_icon_borderless")
                    onClicked: AppViewModel.setIconStyle("borderless")
                }
            }
        }

        // 设置项 3：工作区存在未保存变更时，切换工作区或关闭窗口是否弹窗提示（默认关闭）
        Item {
            objectName: "settingsRowUnsavedPrompt"
            width: parent.width
            height: Theme.controlHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.unsaved_prompt_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: "Unsaved Prompt"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                AppButton {
                    objectName: "prefUnsavedPromptOff"
                    text: "Off"
                    implicitWidth: settingsWindow.iconOptionWidth
                    active: !AppViewModel.confirmUnsavedWorkspace
                    statusHint: TooltipBus.text("preferences.unsaved_prompt_off")
                    onClicked: AppViewModel.setConfirmUnsavedWorkspace(false)
                }

                AppButton {
                    objectName: "prefUnsavedPromptOn"
                    text: "On"
                    implicitWidth: settingsWindow.iconOptionWidth
                    active: AppViewModel.confirmUnsavedWorkspace
                    statusHint: TooltipBus.text("preferences.unsaved_prompt_on")
                    onClicked: AppViewModel.setConfirmUnsavedWorkspace(true)
                }
            }
        }

        // 设置项 4：异步增量数据加载模式（Full Speed 全速加载 / Adaptive 自适应按需加载）
        Item {
            objectName: "settingsRowAsyncLoadMode"
            width: parent.width
            height: Theme.controlHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.async_load_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: "Async Loading"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                AppButton {
                    objectName: "prefAsyncLoadFullSpeed"
                    text: "Full Speed"
                    implicitWidth: settingsWindow.iconOptionWidth
                    active: AppViewModel.asyncLoadMode === "full_speed"
                    statusHint: TooltipBus.text("preferences.async_load_full_speed")
                    onClicked: AppViewModel.setAsyncLoadMode("full_speed")
                }

                AppButton {
                    objectName: "prefAsyncLoadAdaptive"
                    text: "Adaptive"
                    implicitWidth: settingsWindow.iconOptionWidth
                    active: AppViewModel.asyncLoadMode === "adaptive"
                    statusHint: TooltipBus.text("preferences.async_load_adaptive")
                    onClicked: AppViewModel.setAsyncLoadMode("adaptive")
                }
            }
        }
    }

    // 底部 4 行实时详细说明状态栏（0ms 响应鼠标悬浮）
    Rectangle {
        id: settingsStatusBar
        objectName: "settingsStatusBar"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: settingsWindow.statusBarHeight
        color: Theme.bgHeader

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.borderSubtle
        }

        readonly property string liveHint: TooltipBus.statusHintFor(settingsWindow.contentItem)

        Text {
            id: settingsStatusText
            objectName: "settingsStatusText"
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingMd
            anchors.rightMargin: Theme.spacingMd
            anchors.topMargin: Theme.spacingSm
            anchors.bottomMargin: Theme.spacingSm
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            lineHeight: 1.35
            text: settingsStatusBar.liveHint.length > 0
                      ? settingsStatusBar.liveHint
                      : TooltipBus.text("preferences.default_hint")
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
            color: settingsStatusBar.liveHint.length > 0
                       ? Theme.textPrimary
                       : Theme.textMuted
        }
    }
    }

    // 独立窗口内点击穿透悬浮提示层
    AppTooltipLayer {
        anchors.fill: parent
    }

    // 独立窗口内点击穿透 UI 布局调试叠加层
    UiDebugOverlay {
        id: settingsUiDebugOverlay
        objectName: "settingsUiDebugOverlay"
        anchors.fill: parent
        active: settingsWindow.visible && settingsWindow.uiDebugActive
        showLabels: settingsWindow.uiDebugShowLabels
        targetRoot: contentColumn
    }
}
