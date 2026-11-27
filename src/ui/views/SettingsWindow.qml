import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 工业风模态偏好设置窗口：
// - 窗口宽高严格贴合当前设置项内容，无多余边界留白；
// - 每行设置项名称在左、可选项目在右；
// - 应用模态 + 标题居中 + 禁用最大化与最小化（仅关闭按钮可用）。
Window {
    id: settingsWindow

    readonly property int contentPadding: Theme.spacingMd
    readonly property int rowWidth: 280
    readonly property int optionButtonWidth: 84
    readonly property int targetWidth: rowWidth + contentPadding * 2
    readonly property int targetHeight: contentColumn.implicitHeight + contentPadding * 2

    width: targetWidth
    height: targetHeight
    minimumWidth: targetWidth
    minimumHeight: targetHeight
    maximumWidth: targetWidth
    maximumHeight: targetHeight

    title: "Preferences"
    color: Theme.bgSurface
    modality: Qt.ApplicationModal
    flags: Qt.Dialog | Qt.CustomizeWindowHint | Qt.WindowTitleHint | Qt.WindowCloseButtonHint
    visible: AppViewModel.settingsWindowOpen

    // 窗口显示时应用原生标题居中并禁用最大化/最小化按钮
    onVisibleChanged: {
        if (visible) {
            AppViewModel.configureWindow(settingsWindow, true)
        }
    }

    onClosing: function(closeEvent) {
        closeEvent.accepted = false
        AppViewModel.setSettingsWindowOpen(false)
    }

    Column {
        id: contentColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: settingsWindow.contentPadding
        spacing: Theme.spacingSm

        // 设置项 1：主题模式（左标签，右可选项）
        Item {
            width: parent.width
            height: Theme.controlHeight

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
                    implicitWidth: settingsWindow.optionButtonWidth
                    active: AppViewModel.themeMode === "dark"
                    onClicked: AppViewModel.setTheme("dark")
                }

                AppButton {
                    text: "Light"
                    implicitWidth: settingsWindow.optionButtonWidth
                    active: AppViewModel.themeMode === "light"
                    onClicked: AppViewModel.setTheme("light")
                }
            }
        }

        // 设置项 2：应用图标风格（左标签，右可选项）
        Item {
            width: parent.width
            height: Theme.controlHeight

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
                    implicitWidth: settingsWindow.optionButtonWidth
                    active: AppViewModel.iconStyle === "rounded"
                    onClicked: AppViewModel.setIconStyle("rounded")
                }

                AppButton {
                    text: "Borderless"
                    implicitWidth: settingsWindow.optionButtonWidth
                    active: AppViewModel.iconStyle === "borderless"
                    onClicked: AppViewModel.setIconStyle("borderless")
                }
            }
        }
    }
}
