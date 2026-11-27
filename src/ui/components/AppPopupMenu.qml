import QtQuick

// 紧凑工业风通用下拉/弹出列表：支持单选、复选以及条目右侧独立删除按钮（如历史路径列表）。
// - 选中项左侧统一显示实心蓝色小方块标记，文字严格对齐；
// - 单选模式下点击后发出 closeRequested 立即收起，复选模式下保持展开供连续勾选/取消；
// - 开启 deletable 后，每条可删项右侧渲染带悬浮/按下反馈的删除按钮（×），点击不关闭列表。
Rectangle {
    id: root

    property var items: []
    property int menuWidth: 160
    property bool multiSelect: false
    property bool deletable: false

    signal itemTriggered(string itemId)
    signal itemDeleteRequested(string itemId)
    signal closeRequested()

    width: menuWidth
    height: menuColumn.implicitHeight + 4
    radius: Theme.radiusSm
    color: Theme.bgElevated
    border.width: 1
    border.color: Theme.borderStrong

    Column {
        id: menuColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 2
        spacing: 1

        Repeater {
            model: root.items

            Rectangle {
                id: itemRow
                required property var modelData
                readonly property bool isEnabled: modelData.enabled !== false
                readonly property bool showDelete: root.deletable && (modelData.deletable !== false)

                width: menuColumn.width
                height: 24
                color: (itemRow.isEnabled && rowMouse.containsMouse) ? Theme.bgHover : "transparent"

                // 整行点击热区（置于右侧删除按钮之下，确保点击删除按钮时互不干扰）
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: itemRow.isEnabled ? Qt.PointingHandCursor : Qt.ArrowCursor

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

                // 左侧固定宽度选中标记槽位（选中条目显示实心蓝色小方块）
                Item {
                    id: checkSlot
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.spacingSm
                    anchors.verticalCenter: parent.verticalCenter
                    width: 12
                    height: parent.height

                    Rectangle {
                        anchors.centerIn: parent
                        visible: Boolean(modelData.checked)
                        width: 6
                        height: 6
                        radius: 1
                        color: Theme.accent
                    }
                }

                // 中间条目文本（路径类可删列表使用中间省略，普通选项使用末尾省略）
                Text {
                    anchors.left: checkSlot.right
                    anchors.leftMargin: Theme.spacingXs
                    anchors.right: itemRow.showDelete ? deleteBtn.left : parent.right
                    anchors.rightMargin: Theme.spacingSm
                    anchors.verticalCenter: parent.verticalCenter
                    elide: root.deletable ? Text.ElideMiddle : Text.ElideRight
                    text: modelData.label
                    font.family: root.deletable ? Theme.monoFontFamily : Theme.fontFamily
                    font.pixelSize: root.deletable ? Theme.fontSizeXs : Theme.fontSizeSm
                    font.weight: Boolean(modelData.checked) ? Font.DemiBold : Font.Normal
                    color: itemRow.isEnabled ? Theme.textPrimary : Theme.textMuted
                }

                // 右侧历史条目删除按钮（×），带独立悬浮与按下态
                Rectangle {
                    id: deleteBtn
                    objectName: "popupDeleteButton"
                    visible: itemRow.showDelete
                    anchors.right: parent.right
                    anchors.rightMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    width: 18
                    height: 18
                    radius: Theme.radiusSm
                    color: {
                        if (deleteMouse.pressed) {
                            return Theme.bgPressed
                        }
                        if (deleteMouse.containsMouse) {
                            return Theme.bgSurface
                        }
                        return "transparent"
                    }

                    Text {
                        anchors.centerIn: parent
                        text: "×"
                        font.family: Theme.fontFamily
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        color: deleteMouse.containsMouse || deleteMouse.pressed
                                   ? Theme.statusError
                                   : Theme.textMuted
                    }

                    MouseArea {
                        id: deleteMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor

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
