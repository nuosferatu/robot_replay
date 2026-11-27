import QtQuick

// 工业风贴边停靠面板（LAYERS、DEBUG & PROBE 等共用）：
// 直角、1px 硬分隔线、居中标题，并在标题栏右上角内置自建“叉”形关闭按钮。
// 组件内部不直接修改业务可见性，仅通过 closeRequested 信号向上通知意图。
Rectangle {
    id: root

    property string title: ""
    property bool closable: true
    default property alias contentData: bodyContainer.data

    signal closeRequested()

    color: Theme.bgSurface
    radius: 0

    Column {
        anchors.fill: parent

        Rectangle {
            width: parent.width
            height: Theme.panelHeaderHeight
            visible: root.title.length > 0
            color: Theme.bgHeader

            // 严格水平居中的面板标题
            Text {
                anchors.centerIn: parent
                text: root.title
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                font.weight: Font.DemiBold
                font.letterSpacing: 0.4
                color: Theme.textSecondary
            }

            // 右上角自建“叉”形关闭按钮（纯基础矩形绘制，带悬浮与按下反馈）
            Rectangle {
                id: closeButton
                objectName: "panelCloseButton"
                visible: root.closable
                width: 18
                height: 18
                radius: Theme.radiusSm
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                color: {
                    if (closeMouse.pressed) {
                        return Theme.bgPressed
                    }
                    return closeMouse.containsMouse ? Theme.bgHover : "transparent"
                }

                // 两条交叉 45° 细线精确绘制居中“叉”号，避免字体基线偏移
                Item {
                    anchors.centerIn: parent
                    width: 8
                    height: 8

                    Rectangle {
                        anchors.centerIn: parent
                        width: 10
                        height: 1
                        rotation: 45
                        antialiasing: true
                        color: closeMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                    }

                    Rectangle {
                        anchors.centerIn: parent
                        width: 10
                        height: 1
                        rotation: -45
                        antialiasing: true
                        color: closeMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                    }
                }

                MouseArea {
                    id: closeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor

                    onClicked: root.closeRequested()
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderSubtle
            }
        }

        Item {
            id: bodyContainer
            width: parent.width
            height: parent.height - (root.title.length > 0 ? Theme.panelHeaderHeight : 0)
        }
    }
}
