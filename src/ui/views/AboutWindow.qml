import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 工业风模态“关于”小窗口（标准原生系统窗体）：
// - 挂载独立点击穿透 UiDebugOverlay 以与主窗口布局调试保持一致。
Window {
    id: aboutWindow
    objectName: "aboutWindow"

    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    signal closeRequested()

    readonly property int contentPadding: Theme.spacingLg
    // 严格锁定 3:2 宽高比（紧凑 390x260，按 canvasScale 同步缩放），与中/英文文本换行解耦
    readonly property int targetWidth: Theme.dp(390)
    readonly property int targetHeight: targetWidth * 2 / 3

    width: Math.round(targetWidth * Theme.canvasScale)
    height: Math.round(targetHeight * Theme.canvasScale)
    minimumWidth: Math.round(targetWidth * Theme.canvasScale)
    minimumHeight: Math.round(targetHeight * Theme.canvasScale)
    maximumWidth: Math.round(targetWidth * Theme.canvasScale)
    maximumHeight: Math.round(targetHeight * Theme.canvasScale)

    title: I18n.tr("about.title")
    color: Theme.bgSurface
    modality: Qt.ApplicationModal
    flags: Qt.Dialog

    onVisibleChanged: {
        if (!visible) {
            AppViewModel.scheduleRepaintAllWindows()
        }
    }

    onClosing: function(closeEvent) {
        void closeEvent
        if (aboutWindow.visible) {
            aboutWindow.closeRequested()
        }
    }

    Item {
        id: aboutWindowRoot
        width: aboutWindow.targetWidth
        height: aboutWindow.targetHeight
        scale: Theme.canvasScale
        transformOrigin: Item.TopLeft

        Column {
            id: contentColumn
            objectName: "aboutContent"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: aboutWindow.contentPadding
            anchors.rightMargin: aboutWindow.contentPadding
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingSm

            // 无边界透明底应用图标
            Image {
                id: appIcon
                objectName: "aboutAppIcon"
                anchors.horizontalCenter: parent.horizontalCenter
                width: Theme.dp(72)
                height: Theme.dp(72)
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
                font.pixelSize: Theme.uiFontPx(16)
                font.weight: Font.Bold
                color: Theme.textPrimary
            }

            Text {
                objectName: "aboutDescriptionText"
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                lineHeight: 1.4
                text: I18n.tr("about.description")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textSecondary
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
}
