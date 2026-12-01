import QtQuick

// 紧凑工业风单行复选开关（替代原生 Checkbox）：
// 未选中时为细边框空心方框，选中时内部填充实心蓝色正方形。
Item {
    id: root

    property string label: ""
    property bool checked: false
    property string tooltipText: ""
    property string statusHint: ""

    signal toggled(bool nextChecked)

    implicitHeight: Theme.controlHeight
    implicitWidth: contentRow.implicitWidth + Theme.spacingSm * 2

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusSm
        color: mouseArea.containsMouse ? Theme.bgHover : "transparent"
    }

    Row {
        id: contentRow
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacingSm
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.spacingSm

        // 工业风方形外框：选中时内部显示实心蓝色正方形（无多余白色内点）
        Rectangle {
            width: Theme.checkboxSize
            height: Theme.checkboxSize
            radius: 1
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.bgBase
            border.width: 1
            border.color: root.checked ? Theme.borderAccent : Theme.borderStrong

            Rectangle {
                anchors.fill: parent
                anchors.margins: 2
                visible: root.checked
                color: Theme.accent
            }
        }

        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: root.label
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            color: root.checked ? Theme.textPrimary : Theme.textSecondary
        }
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor

        onContainsMouseChanged: {
            TooltipBus.handleHover(root, containsMouse, root.tooltipText)
            TooltipBus.setStatusHint(root, containsMouse, root.statusHint)
        }
        onPressed: TooltipBus.hideAll()
        onClicked: root.toggled(!root.checked)
    }

    onTooltipTextChanged: {
        if (mouseArea.containsMouse) {
            TooltipBus.handleHover(root, true, tooltipText)
        }
    }
    onStatusHintChanged: {
        if (mouseArea.containsMouse) {
            TooltipBus.setStatusHint(root, true, statusHint)
        }
    }
    onVisibleChanged: {
        if (!visible) {
            TooltipBus.hideFor(root)
            TooltipBus.clearStatusHintFor(root)
        }
    }
    Component.onDestruction: {
        TooltipBus.hideFor(root)
        TooltipBus.clearStatusHintFor(root)
    }
}
