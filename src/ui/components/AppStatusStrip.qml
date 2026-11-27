import QtQuick

// 紧凑工业风底部状态条：22px 高度，留白给后续专业遥测数据；无消息时不展示多余占位装饰。
Item {
    id: root

    property string message: ""
    property string level: "info"
    property string rightInfo: ""

    implicitHeight: Theme.statusBarHeight

    Rectangle {
        anchors.fill: parent
        color: Theme.bgHeader

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.borderSubtle
        }
    }

    Row {
        visible: root.message.length > 0
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacingSm
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.spacingSm

        Rectangle {
            width: 6
            height: 6
            radius: 1
            anchors.verticalCenter: parent.verticalCenter
            color: {
                if (root.level === "error") {
                    return Theme.statusError
                }
                if (root.level === "warn") {
                    return Theme.statusWarn
                }
                return Theme.statusInfo
            }
        }

        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: root.message
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
            color: Theme.textSecondary
        }
    }

    Text {
        visible: root.rightInfo.length > 0
        anchors.right: parent.right
        anchors.rightMargin: Theme.spacingSm
        anchors.verticalCenter: parent.verticalCenter
        text: root.rightInfo
        font.family: Theme.monoFontFamily
        font.pixelSize: Theme.fontSizeXs
        color: Theme.textSecondary
    }
}
