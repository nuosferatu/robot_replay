import QtQuick

// 紧凑工业风格自建按钮：硬朗 1px 边框、2px 微角、无多余过渡动画。
Item {
    id: root

    property string text: ""
    property bool active: false
    property bool primary: false
    property bool enabledState: true
    property int horizontalPadding: Theme.spacingMd

    signal clicked()

    implicitHeight: Theme.controlHeight
    implicitWidth: Math.max(54, label.implicitWidth + horizontalPadding * 2)

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusSm

        color: {
            if (!root.enabledState) {
                return Theme.bgSurface
            }
            if (mouseArea.pressed) {
                return root.primary ? Theme.accent : Theme.bgPressed
            }
            if (root.primary) {
                return mouseArea.containsMouse ? Theme.accentHover : Theme.accent
            }
            if (root.active) {
                return mouseArea.containsMouse ? Theme.accentSoftHover : Theme.accentSoft
            }
            return mouseArea.containsMouse ? Theme.bgHover : Theme.bgElevated
        }

        border.width: 1
        border.color: {
            if (root.primary || root.active) {
                return Theme.borderAccent
            }
            return mouseArea.containsMouse ? Theme.borderStrong : Theme.borderSubtle
        }
    }

    Text {
        id: label
        anchors.centerIn: parent
        text: root.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
        font.weight: (root.primary || root.active) ? Font.Medium : Font.Normal
        color: {
            if (!root.enabledState) {
                return Theme.textMuted
            }
            return root.primary ? Theme.textOnAccent : Theme.textPrimary
        }
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        hoverEnabled: true
        enabled: root.enabledState
        cursorShape: root.enabledState ? Qt.PointingHandCursor : Qt.ArrowCursor

        onClicked: root.clicked()
    }
}
