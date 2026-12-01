import QtQuick

// 紧凑工业风格浮点滑条 + 文本编辑组合组件（适用于 0~1 等固定区间浮点参数）：
// - 左侧为类似时间轴风格的交互式轨道滑条，支持点击与连续拖拽；
// - 右侧为紧凑数值编辑框，支持手动键入任意合法数值并自动钳位到 [minValue, maxValue]。
Item {
    id: root

    property real value: 0.0
    property real minValue: 0.0
    property real maxValue: 1.0
    property real step: 0.01
    property int decimals: 2
    property int inputWidth: Theme.sliderInputWidth
    property bool enabledState: true
    property string tooltipText: ""
    property string statusHint: ""
    property string fieldObjectName: ""

    signal valueCommitted(real nextValue)

    implicitWidth: 140
    implicitHeight: Theme.controlHeight

    property bool dragging: false
    property real dragValue: 0.0
    property real lastCommittedValue: -1e9

    readonly property real effectiveValue: dragging ? dragValue : clampVal(value)
    readonly property real span: Math.max(1e-6, maxValue - minValue)
    readonly property real ratio: Math.max(0.0, Math.min(1.0, (effectiveValue - minValue) / span))

    function clampVal(v) {
        if (isNaN(v) || !isFinite(v)) {
            return minValue
        }
        return Math.max(minValue, Math.min(maxValue, v))
    }

    function snapVal(v) {
        const c = clampVal(v)
        if (step > 0) {
            const snapped = Math.round((c - minValue) / step) * step + minValue
            return clampVal(Number(snapped.toFixed(Math.max(decimals, 4))))
        }
        return c
    }

    function formatDisplay(v) {
        const c = clampVal(v)
        return Number(c.toFixed(decimals)).toString()
    }

    function updateFromX(localX, forceCommit) {
        if (!enabledState || sliderTrack.width <= 0) {
            return
        }
        const r = Math.max(0.0, Math.min(1.0, localX / sliderTrack.width))
        const nextVal = snapVal(minValue + r * span)
        dragValue = nextVal
        if (forceCommit || Math.abs(nextVal - lastCommittedValue) > 1e-5) {
            lastCommittedValue = nextVal
            root.valueCommitted(nextVal)
        }
    }

    // 左侧：类时间轴轨道滑条
    Item {
        id: sliderTrack
        anchors.left: parent.left
        anchors.right: valueField.left
        anchors.rightMargin: Theme.spacingXs
        anchors.verticalCenter: parent.verticalCenter
        height: parent.height

        // 底轨
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            height: 4
            radius: 1
            color: Theme.bgBase
            border.width: 1
            border.color: Theme.borderSubtle
        }

        // 高亮已填充进度条
        Rectangle {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(0, parent.width * root.ratio)
            height: 4
            radius: 1
            color: root.enabledState ? Theme.accent : Theme.borderSubtle
        }

        // 圆形滑块
        Rectangle {
            id: thumbDot
            width: 10
            height: 10
            radius: 5
            anchors.verticalCenter: parent.verticalCenter
            x: Math.max(0, Math.min(parent.width - width, parent.width * root.ratio - width * 0.5))
            color: !root.enabledState
                       ? Theme.bgSurface
                       : (root.dragging ? Theme.accentHover : Theme.textPrimary)
            border.width: 2
            border.color: root.enabledState ? Theme.accent : Theme.borderSubtle
        }

        MouseArea {
            id: sliderMouse
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            enabled: root.enabledState
            cursorShape: root.enabledState ? Qt.PointingHandCursor : Qt.ArrowCursor

            onContainsMouseChanged: {
                TooltipBus.handleHover(root, containsMouse && !root.dragging, root.tooltipText)
                TooltipBus.setStatusHint(root, containsMouse, root.statusHint)
            }
            onPressed: function(mouse) {
                TooltipBus.hideAll()
                mouse.accepted = true
                root.dragging = true
                root.lastCommittedValue = root.clampVal(root.value)
                root.dragValue = root.lastCommittedValue
                root.updateFromX(mouse.x, false)
            }
            onPositionChanged: function(mouse) {
                if (root.dragging) {
                    root.updateFromX(mouse.x, false)
                }
            }
            onReleased: function(mouse) {
                if (root.dragging) {
                    root.updateFromX(mouse.x, false)
                    root.dragging = false
                }
            }
            onCanceled: {
                root.dragging = false
            }
        }
    }

    // 右侧：紧凑文本编辑框
    AppTextField {
        id: valueField
        objectName: root.fieldObjectName
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: root.inputWidth
        readOnly: !root.enabledState
        fontSize: Theme.fontSizeXs
        horizontalAlignment: TextInput.AlignHCenter
        text: root.formatDisplay(root.effectiveValue)
        tooltipText: root.tooltipText
        statusHint: root.statusHint
        onEditingCommitted: function(rawText) {
            const num = parseFloat(rawText.trim())
            if (!isNaN(num) && isFinite(num)) {
                root.valueCommitted(root.clampVal(num))
            }
        }
    }
}
