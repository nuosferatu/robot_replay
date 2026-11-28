import QtQuick

// 紧凑工业风三段式底部状态栏（22px 高度）：
// - 左侧弹性区：实时操作提示（0ms 响应鼠标悬浮，提示快捷键/左键/右键/拖拽等操作方式）；
// - 中间紧凑区：精简操作状态（带语义状态指示点，仅展示关键播放/工作区状态）；
// - 最右侧常驻区：日志加载状态、加载耗时与去重内存占用。
Item {
    id: root

    property string hintText: ""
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

    // 左侧：实时操作提示区（占满中区左侧全部剩余宽度，超长自动右侧省略）
    Text {
        id: hintLabel
        objectName: "statusHintText"
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacingSm
        anchors.right: middleSection.left
        anchors.rightMargin: Theme.spacingSm
        anchors.verticalCenter: parent.verticalCenter
        elide: Text.ElideRight
        text: root.hintText
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
        color: Theme.textSecondary
    }

    // 中间：紧凑操作状态区（固定较短宽度，左右以 1px 细竖线清晰界定职责边界）
    Item {
        id: middleSection
        objectName: "statusMiddleSection"
        anchors.right: rightSection.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 168

        Rectangle {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 4
            anchors.bottomMargin: 4
            width: 1
            color: Theme.borderSubtle
        }

        Rectangle {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 4
            anchors.bottomMargin: 4
            width: 1
            color: Theme.borderSubtle
        }

        Item {
            visible: root.message.length > 0
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingSm
            anchors.rightMargin: Theme.spacingSm

            Rectangle {
                id: statusDot
                width: 6
                height: 6
                radius: 1
                anchors.left: parent.left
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
                id: statusMsgLabel
                objectName: "statusMessageText"
                anchors.left: statusDot.right
                anchors.leftMargin: Theme.spacingXs
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideRight
                text: root.message
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                color: Theme.textSecondary
            }
        }
    }

    // 最右侧：常驻日志加载状态与内存占用信息区
    Item {
        id: rightSection
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: root.rightInfo.length > 0 ? (rightInfoLabel.implicitWidth + Theme.spacingSm * 2) : 0

        Text {
            id: rightInfoLabel
            objectName: "statusRightInfo"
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
}
