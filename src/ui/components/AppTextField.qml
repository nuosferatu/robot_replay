import QtQuick

// 紧凑工业风格自建文本编辑/显示框：
// - 支持通过 showFrame 控制是否显示外框与底色（如速度档位纯文本展示可设 showFrame: false）；
// - 支持 readOnly 只读模式、等宽字体、对齐方式与编辑完成回调。
Item {
    id: root

    property string text: ""
    property bool readOnly: false
    property bool showFrame: true
    property bool monospace: false
    property int fontSize: monospace ? Theme.monoFontSizeSm : Theme.fontSizeSm
    property int fontWeight: Font.Normal
    property int horizontalAlignment: TextInput.AlignLeft
    property color textColor: Theme.textPrimary
    property string tooltipText: ""
    property string statusHint: ""

    signal editingCommitted(string value)

    implicitWidth: Theme.fieldMinWidth
    implicitHeight: Theme.controlHeight

    Rectangle {
        visible: root.showFrame
        anchors.fill: parent
        radius: Theme.radiusSm
        color: Theme.bgBase
        border.width: 1
        border.color: (!root.readOnly && input.activeFocus)
                          ? Theme.borderAccent
                          : Theme.borderSubtle
    }

    TextInput {
        id: input
        anchors.fill: parent
        anchors.leftMargin: root.showFrame ? Theme.fieldPadH : 2
        anchors.rightMargin: root.showFrame ? Theme.fieldPadH : 2
        verticalAlignment: TextInput.AlignVCenter
        horizontalAlignment: root.horizontalAlignment
        readOnly: root.readOnly
        activeFocusOnTab: !root.readOnly
        selectByMouse: !root.readOnly
        clip: true
        text: root.text
        font.family: root.monospace ? Theme.monoFontFamily : Theme.fontFamily
        font.pixelSize: root.fontSize
        font.weight: root.fontWeight
        color: root.textColor

        onActiveFocusChanged: {
            if (!activeFocus) {
                cursorPosition = 0
            }
        }

        Component.onCompleted: {
            if (!activeFocus) {
                cursorPosition = 0
            }
        }

        onEditingFinished: {
            if (!root.readOnly) {
                root.editingCommitted(text)
                if (input.text !== root.text) {
                    input.text = root.text
                }
                cursorPosition = 0
            }
        }
    }

    Connections {
        target: root
        function onTextChanged() {
            if (!input.activeFocus && input.text !== root.text) {
                input.text = root.text
            }
            if (!input.activeFocus) {
                input.cursorPosition = 0
            }
        }
    }

    AppTooltipArea {
        tooltipText: root.tooltipText
        statusHint: root.statusHint
    }
}
