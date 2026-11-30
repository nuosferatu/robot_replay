import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 非模态 Tracks 时间轴轨道窗口（统一无边框直角外壳 + 1px 外框 + 自绘标题栏）：
// - 主体左右分栏：左侧按渲染器类型分组列出所有已开启渲染器的 Topic，右侧为对应的时间轴轨道；
// - 右侧每条轨道以小矩形标记数据在时间轴上出现的位置，进度实时跟随日志加载进度；
// - 当前播放位置以贯穿所有轨道的红色竖线标示，每个 Topic 在当前 TopicSlice 命中的小矩形以异色高亮；
// - 鼠标悬浮于左侧或右侧任意一行（含组名行）均联动高亮整行。
Window {
    id: tracksWindow
    objectName: "tracksWindow"

    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    property int leftPaneWidth: 260
    readonly property int minLeftPaneWidth: 160
    readonly property int minRightPaneWidth: 260
    readonly property int headerBarHeight: 28
    readonly property int groupRowHeight: 24
    readonly property int topicRowHeight: 26
    readonly property int timelineHorizontalPadding: 8

    // 仅在窗口可见时订阅模型，关闭状态零额外刷新开销
    readonly property var trackRows: tracksWindow.visible ? AppViewModel.tracksRowsModel : []
    readonly property int enabledTopicCount: {
        let count = 0
        for (let i = 0; i < trackRows.length; ++i) {
            if (!trackRows[i].isGroup) {
                ++count
            }
        }
        return count
    }

    // 与 TrackTimelineItem::paint 严格保持一致的行悬浮高亮色
    readonly property color rowHoverColor: Theme.isLight ? "#C5D0DF" : "#38414F"
    readonly property color playheadColor: Theme.isLight ? "#DC2626" : "#EF4444"

    property int leftHoveredRow: -1
    property int rightHoveredRow: -1
    readonly property int hoveredRowIndex: {
        const idx = rightHoveredRow >= 0 ? rightHoveredRow : leftHoveredRow
        return (idx >= 0 && idx < trackRows.length) ? idx : -1
    }

    width: 920
    height: 520
    minimumWidth: 600
    minimumHeight: 300

    title: "Tracks"
    color: Theme.bgSurface
    modality: Qt.NonModal
    flags: Qt.Window | Qt.FramelessWindowHint
    visible: AppViewModel.tracksWindowOpen

    function formatTs(tsMs) {
        if (!AppViewModel.hasPlaybackData) {
            return "--"
        }
        return Math.round(tsMs).toString() + " ms"
    }

    onVisibleChanged: {
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(tracksWindow.contentItem)
        tracksWindowFrame.closeContextMenu()
        leftHoveredRow = -1
        rightHoveredRow = -1
        if (visible) {
            AppViewModel.configureWindow(tracksWindow, false)
        } else {
            AppViewModel.restoreWindow(tracksWindow)
        }
    }

    onClosing: function(closeEvent) {
        void closeEvent
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(tracksWindow.contentItem)
        tracksWindowFrame.closeContextMenu()
        leftHoveredRow = -1
        rightHoveredRow = -1
        if (AppViewModel.tracksWindowOpen) {
            AppViewModel.setTracksWindowOpen(false)
        }
    }

    AppWindowFrame {
        id: tracksWindowFrame
        objectName: "tracksWindowFrame"
        anchors.fill: parent
        targetWindow: tracksWindow
        title: tracksWindow.title
        backgroundColor: Theme.bgSurface
        resizable: true
        showMinimize: true
        showMaximize: true
        showClose: true
        titleBarContextMenuItems: [
            { id: "minimize", label: "Minimize" },
            { id: "maximize", label: tracksWindowFrame.isMaximized ? "Restore" : "Maximize" },
            { id: "close", label: "Close" }
        ]
        onMinimizeRequested: AppViewModel.minimizeWindow(tracksWindow)
        onMaximizeRequested: AppViewModel.zoomWindow(tracksWindow)
        onCloseRequested: AppViewModel.setTracksWindowOpen(false)
        onContextMenuActionTriggered: function(actionId) {
            if (actionId === "minimize") {
                AppViewModel.minimizeWindow(tracksWindow)
            } else if (actionId === "maximize") {
                AppViewModel.zoomWindow(tracksWindow)
            } else if (actionId === "close") {
                AppViewModel.setTracksWindowOpen(false)
            }
        }

        Item {
            id: tracksRoot
            objectName: "tracksContent"
            anchors.fill: parent

            readonly property int effectiveLeftWidth: Math.max(
                tracksWindow.minLeftPaneWidth,
                Math.min(tracksWindow.leftPaneWidth, Math.max(tracksWindow.minLeftPaneWidth, width - tracksWindow.minRightPaneWidth))
            )

            // 顶部表头栏（左：Topics 计数；右：时间轴起止与当前播放时间戳）
            Rectangle {
                id: headerBar
                objectName: "tracksHeaderBar"
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: tracksWindow.headerBarHeight
                color: Theme.bgHeader

                // 左侧表头
                Item {
                    id: leftHeader
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    width: tracksRoot.effectiveLeftWidth

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Topics"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeSm
                        font.weight: Font.DemiBold
                        color: Theme.textPrimary
                    }

                    Text {
                        objectName: "tracksTopicCountLabel"
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        text: tracksWindow.enabledTopicCount + (tracksWindow.enabledTopicCount === 1 ? " topic" : " topics")
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textMuted
                    }
                }

                // 表头中线分隔
                Rectangle {
                    id: headerDivider
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: leftHeader.right
                    width: 1
                    color: Theme.borderSubtle
                }

                // 右侧时间轴表头（展示开始时间戳、当前时间戳、已加载最新时间戳及红线顶部锚点）
                Item {
                    id: rightHeader
                    objectName: "tracksTimelineHeader"
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: headerDivider.right
                    anchors.right: parent.right
                    clip: true

                    readonly property double totalSpanMs: Math.max(0, AppViewModel.loadedEndTsMs - AppViewModel.startTsMs)
                    readonly property double currentRatio: AppViewModel.hasPlaybackData
                                                               ? (totalSpanMs > 0
                                                                      ? Math.max(0, Math.min(1, (AppViewModel.currentTsMs - AppViewModel.startTsMs) / totalSpanMs))
                                                                      : 0)
                                                               : 0
                    readonly property real usableWidth: Math.max(1, width - tracksWindow.timelineHorizontalPadding * 2)

                    Text {
                        objectName: "tracksStartTsLabel"
                        anchors.left: parent.left
                        anchors.leftMargin: tracksWindow.timelineHorizontalPadding
                        anchors.verticalCenter: parent.verticalCenter
                        text: tracksWindow.formatTs(AppViewModel.startTsMs)
                        font.family: Theme.monoFontFamily
                        font.pixelSize: 10
                        color: Theme.textMuted
                    }

                    Text {
                        objectName: "tracksCurrentTsLabel"
                        anchors.centerIn: parent
                        visible: AppViewModel.hasPlaybackData
                        text: AppViewModel.loadingData && !AppViewModel.loadingFinished
                                  ? ("Current: " + tracksWindow.formatTs(AppViewModel.currentTsMs) +
                                     (AppViewModel.loadingPaused ? "  (Buffered)" : "  (Loading...)"))
                                  : ("Current: " + tracksWindow.formatTs(AppViewModel.currentTsMs))
                        font.family: Theme.monoFontFamily
                        font.pixelSize: 10
                        color: Theme.textSecondary
                    }

                    Text {
                        objectName: "tracksLoadedEndTsLabel"
                        anchors.right: parent.right
                        anchors.rightMargin: tracksWindow.timelineHorizontalPadding
                        anchors.verticalCenter: parent.verticalCenter
                        text: tracksWindow.formatTs(AppViewModel.loadedEndTsMs)
                        font.family: Theme.monoFontFamily
                        font.pixelSize: 10
                        color: Theme.textMuted
                    }

                    // 红色竖线在时间轴表头底部的微型对齐标记
                    Rectangle {
                        visible: AppViewModel.hasPlaybackData && tracksWindow.trackRows.length > 0
                        width: 6
                        height: 4
                        anchors.bottom: parent.bottom
                        x: Math.floor(tracksWindow.timelineHorizontalPadding + rightHeader.currentRatio * rightHeader.usableWidth) - 2
                        color: tracksWindow.playheadColor
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: Theme.borderSubtle
                }
            }

            // 主体区域：左侧分组 Topic 列表 + 右侧时间轴轨道画布（共享垂直滚动偏移与悬浮行索引）
            Item {
                id: bodyArea
                objectName: "tracksBodyArea"
                anchors.top: headerBar.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom

                // 左侧分组 Topic 列表
                Rectangle {
                    id: leftPane
                    objectName: "tracksLeftPane"
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    width: tracksRoot.effectiveLeftWidth
                    color: Theme.bgBase

                    Flickable {
                        id: leftListFlickable
                        objectName: "tracksLeftFlickable"
                        anchors.fill: parent
                        contentWidth: width
                        contentHeight: leftRowsColumn.implicitHeight
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds

                        Column {
                            id: leftRowsColumn
                            objectName: "tracksLeftRowsColumn"
                            width: leftListFlickable.width
                            spacing: 0

                            Repeater {
                                id: leftRowsRepeater
                                model: tracksWindow.trackRows

                                Item {
                                    id: rowRoot
                                    required property var modelData
                                    required property int index

                                    readonly property bool isGroup: Boolean(modelData.isGroup)
                                    readonly property bool isHovered: tracksWindow.hoveredRowIndex === index

                                    objectName: isGroup
                                                    ? ("tracksGroupRow_" + modelData.rendererKind)
                                                    : ("tracksTopicRow_" + modelData.rendererKind + "_" + index)
                                    width: leftRowsColumn.width
                                    height: isGroup ? tracksWindow.groupRowHeight : tracksWindow.topicRowHeight

                                    Rectangle {
                                        id: rowBg
                                        objectName: "tracksLeftRowBg"
                                        anchors.fill: parent
                                        color: rowRoot.isHovered
                                                   ? tracksWindow.rowHoverColor
                                                   : (rowRoot.isGroup ? Theme.bgHeader : Theme.bgSurface)
                                    }

                                    // 组名行文本 + 计数
                                    Text {
                                        visible: rowRoot.isGroup
                                        anchors.left: parent.left
                                        anchors.leftMargin: 10
                                        anchors.right: groupCountText.left
                                        anchors.rightMargin: 6
                                        anchors.verticalCenter: parent.verticalCenter
                                        elide: Text.ElideRight
                                        text: rowRoot.modelData.label || ""
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeXs
                                        font.weight: Font.DemiBold
                                        color: rowRoot.isHovered ? Theme.textPrimary : Theme.textSecondary
                                    }

                                    Text {
                                        id: groupCountText
                                        visible: rowRoot.isGroup
                                        anchors.right: parent.right
                                        anchors.rightMargin: 10
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: rowRoot.modelData.topicCount !== undefined
                                                  ? String(rowRoot.modelData.topicCount)
                                                  : ""
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: 10
                                        color: Theme.textMuted
                                    }

                                    // Topic 行文本（缩进归属在组名下方）
                                    Text {
                                        id: topicLabel
                                        visible: !rowRoot.isGroup
                                        anchors.left: parent.left
                                        anchors.leftMargin: 20
                                        anchors.right: parent.right
                                        anchors.rightMargin: 10
                                        anchors.verticalCenter: parent.verticalCenter
                                        elide: Text.ElideMiddle
                                        text: rowRoot.modelData.topic || ""
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: Theme.fontSizeXs
                                        color: Theme.textPrimary
                                    }

                                    Rectangle {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.bottom: parent.bottom
                                        height: 1
                                        color: Theme.borderSubtle
                                    }

                                    MouseArea {
                                        id: leftRowMouse
                                        anchors.fill: parent
                                        hoverEnabled: true

                                        onContainsMouseChanged: {
                                            if (containsMouse) {
                                                tracksWindow.leftHoveredRow = rowRoot.index
                                            } else if (tracksWindow.leftHoveredRow === rowRoot.index) {
                                                tracksWindow.leftHoveredRow = -1
                                            }
                                            if (!rowRoot.isGroup && topicLabel.truncated) {
                                                TooltipBus.handleHover(rowRoot, containsMouse, rowRoot.modelData.topic)
                                            } else if (!containsMouse) {
                                                TooltipBus.hideFor(rowRoot)
                                            }
                                        }
                                    }

                                    Component.onDestruction: {
                                        TooltipBus.hideFor(rowRoot)
                                    }
                                }
                            }
                        }
                    }
                }

                // 中间 1px 分隔线
                Rectangle {
                    id: bodyDivider
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: leftPane.right
                    width: 1
                    color: Theme.borderSubtle
                }

                // 右侧时间轴轨道画布区
                Item {
                    id: rightPane
                    objectName: "tracksRightPane"
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: bodyDivider.right
                    anchors.right: parent.right
                    clip: true

                    TrackTimelineView {
                        id: trackTimelineCanvas
                        objectName: "trackTimelineCanvas"
                        anchors.fill: parent
                        viewModel: AppViewModel
                        revision: tracksWindow.visible ? AppViewModel.sceneRevision : 0
                        scrollY: leftListFlickable.contentY
                        hoveredRowIndex: tracksWindow.hoveredRowIndex
                        isLightTheme: Theme.isLight
                        groupRowHeight: tracksWindow.groupRowHeight
                        topicRowHeight: tracksWindow.topicRowHeight
                        horizontalPadding: tracksWindow.timelineHorizontalPadding
                    }

                    MouseArea {
                        id: rightTracksMouse
                        objectName: "rightTracksMouse"
                        anchors.fill: parent
                        hoverEnabled: true

                        onEntered: {
                            tracksWindow.rightHoveredRow = trackTimelineCanvas.rowIndexAtY(mouseY)
                        }
                        onPositionChanged: function(mouse) {
                            tracksWindow.rightHoveredRow = trackTimelineCanvas.rowIndexAtY(mouse.y)
                        }
                        onExited: {
                            tracksWindow.rightHoveredRow = -1
                        }
                        onWheel: function(wheel) {
                            const maxY = Math.max(0, leftListFlickable.contentHeight - leftListFlickable.height)
                            if (maxY > 0) {
                                const delta = wheel.pixelDelta.y !== 0
                                                  ? wheel.pixelDelta.y
                                                  : (wheel.angleDelta.y / 120.0) * 36.0
                                leftListFlickable.contentY = Math.max(
                                    0,
                                    Math.min(maxY, leftListFlickable.contentY - delta)
                                )
                                tracksWindow.rightHoveredRow = trackTimelineCanvas.rowIndexAtY(wheel.y)
                                wheel.accepted = true
                            }
                        }
                    }

                    // 精简工业风右侧滚动条指示器（仅内容超出视口高度时显示）
                    Rectangle {
                        id: vScrollTrack
                        visible: leftListFlickable.contentHeight > leftListFlickable.height + 1
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.right: parent.right
                        anchors.margins: 2
                        width: 5
                        color: "transparent"

                        Rectangle {
                            width: parent.width
                            radius: 2
                            color: Theme.borderStrong
                            opacity: 0.75
                            height: Math.max(
                                24,
                                parent.height * (leftListFlickable.height / Math.max(1, leftListFlickable.contentHeight))
                            )
                            y: (parent.height - height) * (
                                leftListFlickable.contentY / Math.max(1, leftListFlickable.contentHeight - leftListFlickable.height)
                            )
                        }
                    }
                }

                // 左右分栏拖拽调宽热区（跨越表头与主体之间的 1px 分隔线）
                MouseArea {
                    id: splitterHandle
                    objectName: "tracksSplitterHandle"
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    x: leftPane.width - 2
                    width: 5
                    z: 20
                    cursorShape: Qt.SizeHorCursor
                    hoverEnabled: true

                    property real pressGlobalX: 0
                    property int startWidth: 260

                    onPressed: function(mouse) {
                        const pt = mapToItem(tracksRoot, mouse.x, 0)
                        pressGlobalX = pt.x
                        startWidth = tracksRoot.effectiveLeftWidth
                    }

                    onPositionChanged: function(mouse) {
                        if (!pressed) {
                            return
                        }
                        const pt = mapToItem(tracksRoot, mouse.x, 0)
                        const maxLeft = Math.max(
                            tracksWindow.minLeftPaneWidth,
                            tracksRoot.width - tracksWindow.minRightPaneWidth
                        )
                        tracksWindow.leftPaneWidth = Math.max(
                            tracksWindow.minLeftPaneWidth,
                            Math.min(maxLeft, Math.round(startWidth + (pt.x - pressGlobalX)))
                        )
                    }
                }

                // 无已开启 Topic 渲染器时的空状态提示
                Text {
                    objectName: "tracksEmptyHint"
                    visible: tracksWindow.trackRows.length === 0
                    anchors.centerIn: parent
                    text: "No enabled renderers with topics"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    color: Theme.textMuted
                }
            }
        }
    }

    // 独立窗口内点击穿透悬浮提示层
    AppTooltipLayer {
        anchors.fill: parent
    }

    // 独立窗口内点击穿透 UI 布局调试叠加层
    UiDebugOverlay {
        id: tracksUiDebugOverlay
        objectName: "tracksUiDebugOverlay"
        anchors.fill: parent
        active: tracksWindow.visible && tracksWindow.uiDebugActive
        showLabels: tracksWindow.uiDebugShowLabels
        targetRoot: tracksRoot
    }
}
