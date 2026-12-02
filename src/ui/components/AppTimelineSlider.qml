import QtQuick

// 独立自洽的交互式快照时间轴组件：
// - 清晰区分已播放并生成快照的区间与尚未播放到的区间；
// - 支持点击已播区间跳转、按住圆点滑块连续拖拽回放、以及悬浮/拖拽实时时间 Tooltip；
// - 下方左右两端分别展示起始时间戳与当前已加载到的最新结束时间戳。
Item {
    id: root

    property bool hasData: false
    property double startTsMs: 0
    property double currentTsMs: 0
    property double maxPlayedTsMs: 0
    property double loadedEndTsMs: 0
    property string statusHint: ""

    signal seekRequested(double timestampMs)

    implicitHeight: Theme.timelineHeight

    readonly property double totalSpanMs: Math.max(1, loadedEndTsMs - startTsMs)
    readonly property double playedRatio: hasData
                                              ? Math.max(0, Math.min(1, (maxPlayedTsMs - startTsMs) / totalSpanMs))
                                              : 0
    readonly property double currentRatio: hasData
                                               ? Math.max(0, Math.min(1, (currentTsMs - startTsMs) / totalSpanMs))
                                               : 0

    property bool dragging: false
    property real hoverX: 0
    property double hoverTsMs: 0

    function formatTs(tsMs) {
        if (!hasData) {
            return "--"
        }
        return Math.round(tsMs).toString() + " ms"
    }

    function xToTimestamp(localX) {
        if (!hasData || trackArea.width <= 0) {
            return startTsMs
        }
        const ratio = Math.max(0, Math.min(1, localX / trackArea.width))
        return Math.round(startTsMs + ratio * totalSpanMs)
    }

    function seekFromX(localX) {
        if (!hasData) {
            return
        }
        const rawTs = xToTimestamp(localX)
        const clampedTs = Math.max(startTsMs, Math.min(maxPlayedTsMs, rawTs))
        hoverTsMs = clampedTs
        root.seekRequested(clampedTs)
    }

    // 轨道与交互热区
    Item {
        id: trackArea
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 20

        // 未播区间底轨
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

        // 已播放并存储到快照的高亮区间
        Rectangle {
            visible: root.hasData
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(0, parent.width * root.playedRatio)
            height: 4
            radius: 1
            color: Theme.accent
        }

        // 当前播放位置圆形滑块
        Rectangle {
            id: thumbDot
            visible: root.hasData
            width: 12
            height: 12
            radius: 6
            anchors.verticalCenter: parent.verticalCenter
            x: Math.max(0, Math.min(parent.width - width, parent.width * root.currentRatio - width * 0.5))
            color: root.dragging ? Theme.accentHover : Theme.textPrimary
            border.width: 2
            border.color: Theme.accent
        }

        // 悬浮与拖拽实时时间戳 Tooltip
        Rectangle {
            id: tooltipBox
            visible: root.hasData && (trackMouse.containsMouse || root.dragging)
            z: 50
            height: 20
            width: tooltipLabel.implicitWidth + 10
            radius: Theme.radiusSm
            color: Theme.bgElevated
            border.width: 1
            border.color: Theme.borderStrong
            y: -height - 4
            x: Math.max(0, Math.min(parent.width - width, root.hoverX - width * 0.5))

            Text {
                id: tooltipLabel
                anchors.centerIn: parent
                text: root.formatTs(root.hoverTsMs)
                font.family: Theme.monoFontFamily
                font.pixelSize: Theme.monoFontSizeTiny
                color: Theme.textPrimary
            }
        }

        MouseArea {
            id: trackMouse
            anchors.fill: parent
            hoverEnabled: true
            enabled: root.hasData
            cursorShape: root.hasData ? Qt.PointingHandCursor : Qt.ArrowCursor

            onContainsMouseChanged: {
                TooltipBus.setStatusHint(root, containsMouse, root.statusHint)
            }

            onEntered: {
                root.hoverX = Math.max(0, Math.min(trackArea.width, mouseX))
                root.hoverTsMs = root.xToTimestamp(root.hoverX)
            }

            onPositionChanged: function(mouse) {
                root.hoverX = Math.max(0, Math.min(trackArea.width, mouse.x))
                if (root.dragging) {
                    root.seekFromX(root.hoverX)
                } else {
                    root.hoverTsMs = root.xToTimestamp(root.hoverX)
                }
            }

            onPressed: function(mouse) {
                const candidate = root.xToTimestamp(mouse.x)
                // 点击或按住滑块在已播快照区间内时立即响应跳转并开启连续拖拽回放
                const nearThumb = Math.abs(mouse.x - (thumbDot.x + thumbDot.width * 0.5)) <= 12
                if (nearThumb || candidate <= root.maxPlayedTsMs) {
                    root.dragging = true
                    root.hoverX = Math.max(0, Math.min(trackArea.width, mouse.x))
                    root.seekFromX(root.hoverX)
                }
            }

            onReleased: {
                root.dragging = false
            }
        }
    }

    // 下方左右两端时间戳显示（左：开始时间；右：已加载最新结束时间）
    Item {
        anchors.top: trackArea.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: Math.max(16, Theme.monoFontSizeTiny + 6)

        Text {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            text: root.formatTs(root.startTsMs)
            font.family: Theme.monoFontFamily
            font.pixelSize: Theme.monoFontSizeTiny
            color: Theme.textMuted
        }

        Text {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: root.formatTs(root.loadedEndTsMs)
            font.family: Theme.monoFontFamily
            font.pixelSize: Theme.monoFontSizeTiny
            color: Theme.textMuted
        }
    }
}
