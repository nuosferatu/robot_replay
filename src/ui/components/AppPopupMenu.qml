import QtQuick

// 紧凑工业风通用下拉/弹出列表：支持单选、复选、多行换行显示以及条目右侧独立删除按钮（如历史路径列表）。
// - 选中项左侧统一显示实心蓝色小方块标记，文字严格对齐；
// - 单选模式下点击后发出 closeRequested 立即收起，复选模式下保持展开供连续勾选/取消；
// - 开启 deletable 后，每条可删项右侧渲染删除按钮（始终垂直居中），鼠标悬浮在删除按钮上时整行仍保持高亮。
Rectangle {
    id: root

    property var items: []
    property int menuWidth: 160
    property int maxMenuHeight: 360
    property bool multiSelect: false
    property bool deletable: false
    property bool multiline: false

    signal itemTriggered(string itemId)
    signal itemDeleteRequested(string itemId)
    signal closeRequested()

    readonly property alias menuColumnItem: menuColumn

    onVisibleChanged: {
        if (!visible) {
            TooltipBus.hideAll()
        }
    }

    width: menuWidth
    height: Math.min(maxMenuHeight, menuColumn.implicitHeight) + 4
    radius: Theme.radiusSm
    color: Theme.bgElevated
    border.width: 1
    border.color: Theme.borderStrong

    Flickable {
        id: menuFlick
        anchors.fill: parent
        anchors.margins: 2
        contentWidth: width
        contentHeight: menuColumn.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: menuColumn
            width: menuFlick.width
            spacing: 0

            Repeater {
                model: root.items

                Rectangle {
                    id: itemRow
                    required property var modelData
                    readonly property bool isSeparator: modelData.type === "separator"
                    objectName: isSeparator ? "popupMenuSeparator" : "popupMenuItemRow"
                    readonly property alias deleteButtonItem: deleteBtn
                    readonly property string itemLabel: modelData.label || ""
                    readonly property bool isEnabled: !isSeparator && modelData.enabled !== false
                    readonly property bool showDelete: !isSeparator && root.deletable && (modelData.deletable !== false)
                    // 删除按钮位于条目内部，鼠标悬浮在删除按钮上时仍视为悬浮在该条目范围内，保持整行高亮
                    readonly property bool isHovered: !isSeparator &&
                                                      (rowMouse.containsMouse ||
                                                       (itemRow.showDelete && deleteMouse.containsMouse))

                    width: menuColumn.width
                    height: isSeparator
                                ? 7
                                : (root.multiline
                                       ? Math.max(24, Math.ceil(itemText.implicitHeight) + 8)
                                       : 24)
                    color: (itemRow.isEnabled && itemRow.isHovered) ? Theme.bgHover : "transparent"

                    // 分隔线
                    Rectangle {
                        visible: itemRow.isSeparator
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        height: 1
                        color: Theme.borderSubtle
                    }

                    // 整行点击热区（置于右侧删除按钮之下，确保点击删除按钮时互不干扰；悬浮时完整展示条目原文）
                    MouseArea {
                        id: rowMouse
                        visible: !itemRow.isSeparator
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: itemRow.isEnabled ? Qt.PointingHandCursor : Qt.ArrowCursor

                        onContainsMouseChanged: {
                            const tip = modelData.tooltip || modelData.label || ""
                            TooltipBus.handleHover(itemRow, containsMouse, tip)
                        }
                        onPressed: TooltipBus.hideAll()
                        onClicked: {
                            if (!itemRow.isEnabled) {
                                return
                            }
                            // 先将外层菜单对象与参数缓存到局部变量，防止 itemTriggered 重建列表代理后丢失上下文
                            const menu = root
                            const itemId = modelData.id
                            const shouldClose = !menu.multiSelect
                            menu.itemTriggered(itemId)
                            if (shouldClose) {
                                menu.closeRequested()
                            }
                        }
                    }

                    // 左侧固定宽度选中标记槽位（多行时始终在条目中垂直居中）
                    Item {
                        id: checkSlot
                        visible: !itemRow.isSeparator
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingSm
                        anchors.verticalCenter: parent.verticalCenter
                        width: 12
                        height: 16

                        Rectangle {
                            anchors.centerIn: parent
                            visible: Boolean(modelData.checked)
                            width: 6
                            height: 6
                            radius: 1
                            color: Theme.accent
                        }
                    }

                    // 中间条目文本（多行模式允许长路径自动换行显示，普通下拉保持单行省略）
                    Text {
                        id: itemText
                        visible: !itemRow.isSeparator
                        anchors.left: checkSlot.right
                        anchors.leftMargin: Theme.spacingXs
                        anchors.right: itemRow.showDelete ? deleteBtn.left : parent.right
                        anchors.rightMargin: Theme.spacingSm
                        anchors.verticalCenter: parent.verticalCenter
                        wrapMode: root.multiline ? Text.WrapAnywhere : Text.NoWrap
                        elide: root.multiline ? Text.ElideNone : Text.ElideRight
                        lineHeight: root.multiline ? 1.25 : 1.0
                        text: modelData.label || ""
                        font.family: root.deletable ? Theme.monoFontFamily : Theme.fontFamily
                        font.pixelSize: root.deletable ? Theme.fontSizeXs : Theme.fontSizeSm
                        font.weight: Boolean(modelData.checked) ? Font.DemiBold : Font.Normal
                        color: itemRow.isEnabled ? Theme.textPrimary : Theme.textMuted
                    }

                    // 右侧历史条目删除按钮（多行显示时依然严格在条目中垂直居中）
                    Item {
                        id: deleteBtn
                        objectName: "popupDeleteButton"
                        visible: itemRow.showDelete
                        anchors.right: parent.right
                        anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        width: 18
                        height: 18

                        AppIcon {
                            anchors.centerIn: parent
                            width: 13
                            height: 13
                            source: ":/ui_icons/remove.png"
                            color: (deleteMouse.containsMouse || deleteMouse.pressed)
                                       ? Theme.statusError
                                       : Theme.iconDefault
                            overlayColor: deleteMouse.pressed
                                              ? Theme.iconPressedOverlay
                                              : "transparent"
                        }

                        MouseArea {
                            id: deleteMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor

                            onContainsMouseChanged: {
                                TooltipBus.handleHover(deleteBtn, containsMouse, TooltipBus.text("popup.delete_item"))
                            }
                            onPressed: TooltipBus.hideAll()
                            onClicked: {
                                const menu = root
                                const itemId = modelData.id
                                menu.itemDeleteRequested(itemId)
                            }
                        }
                    }
                }
            }
        }
    }
}
