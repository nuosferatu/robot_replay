import QtQuick

// 独立自洽的工业风播放速度控制器组件：
// - 最小档位禁用减号、最大档位禁用加号；
// - 选中 Max 时同时禁用加减号，并记住切换前的档位；再次取消 Max 自动恢复原档位；
// - 对外仅反馈目标速度档位字符串，下方灰色小字直接绑定外部实际速度字符串。
Item {
    id: root

    property string targetSpeed: "1x"
    property string actualSpeedText: "0.0x"
    property string previousSpeedBeforeMax: "1x"

    readonly property var speedSteps: ["0.1x", "1x", "2x", "4x", "8x", "16x", "32x", "64x", "128x"]
    readonly property bool isMax: targetSpeed === "MAX"
    readonly property int stepIdx: currentStepIndex()
    readonly property bool canDecrease: !isMax && stepIdx > 0
    readonly property bool canIncrease: !isMax && stepIdx < speedSteps.length - 1

    signal speedChanged(string nextSpeed)

    implicitWidth: controlsRow.implicitWidth
    implicitHeight: mainColumn.implicitHeight

    function currentStepIndex() {
        const idx = speedSteps.indexOf(targetSpeed)
        return idx >= 0 ? idx : 1
    }

    function decreaseSpeed() {
        if (!canDecrease) {
            return
        }
        root.speedChanged(speedSteps[stepIdx - 1])
    }

    function increaseSpeed() {
        if (!canIncrease) {
            return
        }
        root.speedChanged(speedSteps[stepIdx + 1])
    }

    function toggleMaxMode() {
        if (isMax) {
            root.speedChanged(previousSpeedBeforeMax)
        } else {
            root.speedChanged("MAX")
        }
    }

    Column {
        id: mainColumn
        anchors.centerIn: parent
        spacing: 3

        Row {
            id: controlsRow
            spacing: Theme.spacingXs

            AppButton {
                objectName: "speedDecButton"
                text: "-"
                implicitWidth: 26
                horizontalPadding: 4
                enabledState: root.canDecrease
                onClicked: root.decreaseSpeed()
            }

            Rectangle {
                width: 56
                height: Theme.controlHeight
                radius: Theme.radiusSm
                color: Theme.bgBase
                border.width: 1
                border.color: Theme.borderSubtle

                Text {
                    anchors.centerIn: parent
                    text: root.targetSpeed
                    font.family: Theme.monoFontFamily
                    font.pixelSize: Theme.fontSizeXs
                    font.weight: Font.DemiBold
                    color: root.isMax ? Theme.accent : Theme.textPrimary
                }
            }

            AppButton {
                objectName: "speedIncButton"
                text: "+"
                implicitWidth: 26
                horizontalPadding: 4
                enabledState: root.canIncrease
                onClicked: root.increaseSpeed()
            }

            AppButton {
                objectName: "speedMaxButton"
                text: "Max"
                implicitWidth: 42
                horizontalPadding: 6
                active: root.isMax
                onClicked: root.toggleMaxMode()
            }
        }

        // 下方灰色小字显示绑定自外部播放控制器的实际运行速度
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "Actual: " + root.actualSpeedText
            font.family: Theme.monoFontFamily
            font.pixelSize: 10
            color: Theme.textMuted
        }
    }
}
