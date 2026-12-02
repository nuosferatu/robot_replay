import QtQuick

// 独立自洽的工业风播放速度控制器组件：
// - 最小档位禁用减号、最大档位禁用加号；
// - 选中 Max 时同时禁用加减号，并记住切换前的档位；再次取消 Max 自动恢复原档位；
// - 对外仅反馈目标速度档位字符串，下方灰色小字直接绑定外部实际速度字符串。
Item {
    id: root

    property string targetSpeed: "1x"
    property string actualSpeedText: "0.0x"
    property string actualSimSpeedText: "0.0x"
    property string previousSpeedBeforeMax: "1x"

    readonly property var speedSteps: ["0.1x", "1x", "2x", "4x", "8x", "16x", "32x", "64x", "128x"]
    readonly property bool isMax: targetSpeed === "MAX"
    readonly property int stepIdx: currentStepIndex()
    readonly property bool canDecrease: !isMax && stepIdx > 0
    readonly property bool canIncrease: !isMax && stepIdx < speedSteps.length - 1

    signal speedChanged(string nextSpeed)

    readonly property alias decButtonItem: decBtn
    readonly property alias speedFieldItem: speedValueField
    readonly property alias incButtonItem: incBtn
    readonly property alias maxButtonItem: maxBtn
    readonly property alias actualTextItem: speedMetricsColumn

    implicitWidth: rootColumn.implicitWidth
    implicitHeight: rootColumn.implicitHeight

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

    // 将主控按钮行与下方两行实际速度提示包裹在同一容器中，保证整个速度控制器在播放控制区内垂直居中，
    // 且下方的 Playback / Simulation 实际速度文本始终与上方的速度档位框（speedValueField）水平居中对齐
    Item {
        id: rootColumn
        anchors.centerIn: parent
        implicitWidth: Math.max(controlsRow.x + controlsRow.implicitWidth,
                                speedMetricsWrapper.x + speedMetricsWrapper.implicitWidth)
        implicitHeight: controlsRow.implicitHeight + 2 + speedMetricsWrapper.implicitHeight
        width: implicitWidth
        height: implicitHeight

        Row {
            id: controlsRow
            y: 0
            x: Math.max(0, Math.round(speedMetricsWrapper.width / 2 - (speedValueField.x + speedValueField.width / 2)))
            spacing: Theme.spacingXs

            AppButton {
                id: decBtn
                objectName: "speedDecButton"
                anchors.verticalCenter: parent.verticalCenter
                iconSource: ":/ui_icons/minus.png"
                iconSize: Theme.iconSizeLg + 4
                borderless: true
                showBorderlessBackground: false
                enabledState: root.canDecrease
                tooltipText: TooltipBus.text("playback.speed_decrease")
                onClicked: root.decreaseSpeed()
            }

            AppTextField {
                id: speedValueField
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.isComfortable ? 48 : 42
                readOnly: true
                showFrame: false
                monospace: false
                fontSize: Theme.fontSizeLg + 1
                fontWeight: Font.DemiBold
                horizontalAlignment: TextInput.AlignHCenter
                textColor: root.isMax ? Theme.accent : Theme.textPrimary
                text: root.targetSpeed
                tooltipText: TooltipBus.text("playback.speed_value")
            }

            AppButton {
                id: incBtn
                objectName: "speedIncButton"
                anchors.verticalCenter: parent.verticalCenter
                iconSource: ":/ui_icons/plus.png"
                iconSize: Theme.iconSizeLg + 4
                borderless: true
                showBorderlessBackground: false
                enabledState: root.canIncrease
                tooltipText: TooltipBus.text("playback.speed_increase")
                onClicked: root.increaseSpeed()
            }

            AppButton {
                id: maxBtn
                objectName: "speedMaxButton"
                anchors.verticalCenter: parent.verticalCenter
                iconSource: ":/ui_icons/max_speed.png"
                iconSize: Theme.iconSizeLg + 4
                borderless: true
                showBorderlessBackground: false
                active: root.isMax
                activeForegroundColor: "#FFD15B"
                tooltipText: TooltipBus.text("playback.speed_max")
                statusHint: TooltipBus.text("status.speed_max")
                onClicked: root.toggleMaxMode()
            }
        }

        // 下方两行灰色小字分别展示实际回放速度（Playback）与实际模拟下发速度（Simulation）
        Item {
            id: speedMetricsWrapper
            y: controlsRow.implicitHeight + 2
            x: Math.round(controlsRow.x + speedValueField.x + (speedValueField.width - width) / 2)
            implicitWidth: speedMetricsColumn.implicitWidth
            implicitHeight: speedMetricsColumn.implicitHeight
            width: implicitWidth
            height: implicitHeight

            Column {
                id: speedMetricsColumn
                anchors.centerIn: parent
                spacing: 1

                Text {
                    id: actualSpeedLabel
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: I18n.tr("speed.playback_prefix") + root.actualSpeedText
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.uiFontPx(Theme.isComfortable ? 13 : 12)
                    color: Theme.textMuted
                }

                Text {
                    id: simSpeedLabel
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: I18n.tr("speed.simulation_prefix") + root.actualSimSpeedText
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.uiFontPx(Theme.isComfortable ? 13 : 12)
                    color: Theme.textMuted
                }
            }

            AppTooltipArea {
                tooltipText: TooltipBus.text("playback.speed_metrics")
            }
        }
    }
}
