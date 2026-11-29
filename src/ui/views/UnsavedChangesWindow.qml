import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 工作区未保存变更确认系统模态窗口（与 Preferences / Configuration 窗口保持统一原生窗口形态）：
// - 应用模态 + 可自由拖动 + 标题居中 + 仅保留系统关闭按钮（关闭即等价于取消）；
// - 窗口内仅提供 Discard 与 Save 两个明确动作按钮。
Window {
    id: unsavedWindow
    objectName: "unsavedChangesWindow"

    property string workspaceName: ""
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    signal discardRequested()
    signal saveRequested()
    signal cancelRequested()

    readonly property int contentPadding: Theme.spacingMd
    readonly property int rowWidth: 316
    readonly property int targetWidth: rowWidth + contentPadding * 2
    readonly property int targetHeight: contentColumn.implicitHeight + contentPadding * 2

    width: targetWidth
    height: targetHeight
    minimumWidth: targetWidth
    minimumHeight: targetHeight
    maximumWidth: targetWidth
    maximumHeight: targetHeight

    title: "Unsaved Changes"
    color: Theme.bgSurface
    modality: Qt.ApplicationModal
    flags: Qt.Dialog | Qt.CustomizeWindowHint | Qt.WindowTitleHint | Qt.WindowCloseButtonHint

    onVisibleChanged: {
        if (visible) {
            AppViewModel.configureWindow(unsavedWindow, true)
        } else {
            AppViewModel.scheduleRepaintAllWindows()
        }
    }

    // 点击系统窗口关闭按钮即等价于“取消”，保持当前工作区与未保存修改不变
    onClosing: function(closeEvent) {
        void closeEvent
        if (unsavedWindow.visible) {
            unsavedWindow.cancelRequested()
        }
    }

    Column {
        id: contentColumn
        objectName: "unsavedContent"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: unsavedWindow.contentPadding
        spacing: Theme.spacingMd

        Text {
            width: parent.width
            wrapMode: Text.Wrap
            text: "Workspace '" + unsavedWindow.workspaceName +
                  "' has unsaved layout or configuration changes."
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            color: Theme.textPrimary
        }

        Item {
            objectName: "unsavedActionsRow"
            width: parent.width
            height: Theme.controlHeight

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                AppButton {
                    objectName: "unsavedDiscardButton"
                    text: "Discard"
                    implicitWidth: 78
                    tooltipText: TooltipBus.text("dialog.unsaved_discard")
                    onClicked: unsavedWindow.discardRequested()
                }

                AppButton {
                    objectName: "unsavedSaveButton"
                    text: "Save"
                    primary: true
                    implicitWidth: 78
                    tooltipText: TooltipBus.text("dialog.unsaved_save")
                    onClicked: unsavedWindow.saveRequested()
                }
            }
        }
    }

    // 独立窗口内点击穿透悬浮提示层
    AppTooltipLayer {
        anchors.fill: parent
    }

    // 独立窗口内点击穿透 UI 布局调试叠加层
    UiDebugOverlay {
        id: unsavedUiDebugOverlay
        objectName: "unsavedUiDebugOverlay"
        anchors.fill: parent
        active: unsavedWindow.visible && unsavedWindow.uiDebugActive
        showLabels: unsavedWindow.uiDebugShowLabels
        targetRoot: contentColumn
    }
}
