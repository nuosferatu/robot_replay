import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 工业风模态“关于”小窗口（统一无边框直角外壳 + 1px 外框 + 自绘标题栏）：
// - 仅保留关闭按钮，右键标题栏仅提供 Close 选项；
// - 挂载独立点击穿透 UiDebugOverlay 以与主窗口布局调试保持一致。
Window {
    id: aboutWindow
    objectName: "aboutWindow"

    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    signal closeRequested()

    readonly property int contentPadding: Theme.spacingLg
    readonly property int contentWidth: 288
    readonly property int targetWidth: contentWidth + contentPadding * 2 + 2
    readonly property int targetHeight: contentColumn.implicitHeight + contentPadding * 2 + Theme.titleBarHeight + 2

    width: targetWidth
    height: targetHeight
    minimumWidth: targetWidth
    minimumHeight: targetHeight
    maximumWidth: targetWidth
    maximumHeight: targetHeight

    title: "About Robot Replay"
    color: Theme.bgSurface
    modality: Qt.ApplicationModal
    flags: Qt.Dialog | Qt.FramelessWindowHint

    onVisibleChanged: {
        aboutWindowFrame.closeContextMenu()
        if (visible) {
            AppViewModel.configureWindow(aboutWindow, true)
        } else {
            AppViewModel.scheduleRepaintAllWindows()
        }
    }

    onClosing: function(closeEvent) {
        void closeEvent
        aboutWindowFrame.closeContextMenu()
        if (aboutWindow.visible) {
            aboutWindow.closeRequested()
        }
    }

    AppWindowFrame {
        id: aboutWindowFrame
        objectName: "aboutWindowFrame"
        anchors.fill: parent
        targetWindow: aboutWindow
        title: aboutWindow.title
        backgroundColor: Theme.bgSurface
        resizable: false
        showClose: true
        titleBarContextMenuItems: [
            { id: "close", label: "Close" }
        ]
        onCloseRequested: aboutWindow.closeRequested()
        onContextMenuActionTriggered: function(actionId) {
            if (actionId === "close") {
                aboutWindow.closeRequested()
            }
        }

        Column {
            id: contentColumn
            objectName: "aboutContent"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: aboutWindow.contentPadding
            spacing: Theme.spacingSm

            // 无边界透明底应用图标
            Image {
                id: appIcon
                objectName: "aboutAppIcon"
                anchors.horizontalCenter: parent.horizontalCenter
                width: 72
                height: 72
                source: "qrc:/ui_icons/robot-replay.png"
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }

            Text {
                objectName: "aboutTitleText"
                anchors.horizontalCenter: parent.horizontalCenter
                text: "Robot Replay"
                font.family: Theme.fontFamily
                font.pixelSize: 16
                font.weight: Font.Bold
                color: Theme.textPrimary
            }

            Text {
                objectName: "aboutDescriptionText"
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                lineHeight: 1.4
                text: "A desktop replay simulation and log analysis tool for robotics development, providing synchronized 3D visualization, timeline inspection, and customizable workspaces."
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textSecondary
            }
        }
    }

    // 独立窗口内点击穿透悬浮提示层
    AppTooltipLayer {
        anchors.fill: parent
    }

    // 独立窗口内点击穿透 UI 布局调试叠加层
    UiDebugOverlay {
        id: aboutUiDebugOverlay
        objectName: "aboutUiDebugOverlay"
        anchors.fill: parent
        active: aboutWindow.visible && aboutWindow.uiDebugActive
        showLabels: aboutWindow.uiDebugShowLabels
        targetRoot: contentColumn
    }
}
