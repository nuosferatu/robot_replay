import QtQuick

// 工业风贴边停靠面板（LAYERS、DEBUG & PROBE 等共用）：
// 直角、1px 硬分隔线、居中标题，并在标题栏右上角内置自建“叉”形关闭按钮。
// 组件内部不直接修改业务可见性，仅通过 closeRequested 信号向上通知意图。
Rectangle {
    id: root

    property string title: ""
    property bool closable: true
    property string closeTooltipText: TooltipBus.text("panel.close")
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

                // 使用统一单色 close 图标：默认清晰白/黑，悬浮与按下叠加灰阶遮罩
                AppIcon {
                    anchors.centerIn: parent
                    width: 10
                    height: 10
                    source: ":/ui_icons/close.png"
                    color: Theme.iconDefault
                    overlayColor: {
                        if (closeMouse.pressed) {
                            return Theme.iconPressedOverlay
                        }
                        if (closeMouse.containsMouse) {
                            return Theme.iconHoverOverlay
                        }
                        return "transparent"
                    }
                }

                MouseArea {
                    id: closeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor

                    onContainsMouseChanged: {
                        TooltipBus.handleHover(closeButton, containsMouse, root.closeTooltipText)
                    }
                    onPressed: TooltipBus.hideAll()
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
