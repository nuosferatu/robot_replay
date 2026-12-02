import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 非模态 Tracks 时间轴轨道窗口（标准原生系统窗体）：
// - 左侧为支持按渲染器/数据类型/不分组切换的可折叠 Topic 列表（Topics 区域滚轮上下滚动）；
// - 中间上方为最小单位 10ms 的比例尺标尺（当前播放红线贯通标尺与轨道，悬浮显示时间 Tooltip 与浅红竖线）；
// - 中间主体为局部缩放时间轴轨道（轨道区域滚轮精细横向平移时间轴，悬浮小矩形撑满轨道高度，点击右侧预览详情）；
// - 底部为约三轨高度的全局小地图（滚轮缩放视口、拖拽高亮矩形平移）；右侧整体为数据预览窗口。
Window {
    id: tracksWindow
    objectName: "tracksWindow"

    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    property int leftPaneWidth: Theme.tracksLeftPaneWidth
    property int previewPaneWidth: 300
    readonly property int minLeftPaneWidth: Theme.tracksMinLeftPaneWidth
    readonly property int minTimelinePaneWidth: 240
    readonly property int minPreviewPaneWidth: 210
    readonly property int maxPreviewPaneWidth: 560
    readonly property int headerBarHeight: Theme.trackHeaderHeight
    readonly property int rulerBarHeight: Theme.trackRulerHeight
    readonly property int groupRowHeight: Theme.rowHeight
    readonly property int topicRowHeight: Theme.trackTopicRowHeight
    readonly property int minimapBarHeight: topicRowHeight * 3
    readonly property int statusBarHeight: Theme.settingsStatusBarHeight
    readonly property int timelineHorizontalPadding: 8

    // 仅在窗口可见时订阅模型，关闭状态零额外刷新开销
    readonly property var trackRows: tracksWindow.visible ? AppViewModel.tracksRowsModel : []

    // 组折叠状态表（groupKey -> true 表示折叠）
    property var collapsedGroups: ({})
    readonly property var collapsedGroupsList: {
        let arr = []
        for (let key in collapsedGroups) {
            if (collapsedGroups[key]) {
                arr.push(key)
            }
        }
        return arr
    }

    // 过滤折叠组后的可见行模型（左侧列表与 C++ TrackTimelineView 严格保持一致的行序号）
    readonly property var visibleTrackRows: {
        let out = []
        for (let i = 0; i < trackRows.length; ++i) {
            const row = trackRows[i]
            const gkey = row.groupKey || ""
            if (row.isGroup || gkey.length === 0 || !Boolean(collapsedGroups[gkey])) {
                out.push(row)
            }
        }
        return out
    }

    readonly property int enabledTopicCount: {
        let count = 0
        for (let i = 0; i < trackRows.length; ++i) {
            if (!trackRows[i].isGroup) {
                ++count
            }
        }
        return count
    }

    // Group By 下拉弹出菜单状态
    property bool groupByPopupOpen: false
    property real groupByPopupX: 0
    property real groupByPopupY: 0
    property int groupByPopupWidth: 100

    function groupByDisplayLabel() {
        const mode = AppViewModel.tracksGroupBy
        if (mode === "data_type") {
            return I18n.tr("tracks.group_data_type")
        }
        if (mode === "none") {
            return I18n.tr("tracks.group_none")
        }
        return I18n.tr("tracks.group_renderer")
    }

    function openGroupByPopup() {
        if (groupByPopupOpen) {
            groupByPopupOpen = false
            return
        }
        TooltipBus.hideAll()
        const pt = groupByDropdown.mapToItem(tracksWindowRoot, 0, groupByDropdown.height + 1)
        groupByPopupWidth = Math.max(100, Math.round(groupByDropdown.width))
        groupByPopupX = Math.max(4, Math.min(tracksWindowRoot.width - groupByPopupWidth - 4, pt.x))
        groupByPopupY = pt.y
        groupByPopupOpen = true
    }

    function closeGroupByPopup() {
        groupByPopupOpen = false
    }

    // 小地图与轨道区共享的归一化局部显示范围 [viewStartRatio, viewEndRatio]
    property real viewStartRatio: 0.0
    property real viewEndRatio: 1.0
    readonly property bool isZoomed: viewStartRatio > 1e-5 || viewEndRatio < 1.0 - 1e-5

    readonly property double totalStartTsMs: AppViewModel.hasPlaybackData ? AppViewModel.startTsMs : 0
    readonly property double totalEndTsMs: AppViewModel.hasPlaybackData
                                               ? Math.max(AppViewModel.startTsMs, AppViewModel.loadedEndTsMs)
                                               : 0
    readonly property double totalSpanMs: Math.max(0, totalEndTsMs - totalStartTsMs)

    readonly property double viewStartTsMs: {
        if (!AppViewModel.hasPlaybackData) {
            return 0
        }
        if (totalSpanMs <= 0) {
            return totalStartTsMs
        }
        const s = Math.max(0.0, Math.min(1.0, viewStartRatio))
        return Math.round(totalStartTsMs + s * totalSpanMs)
    }
    readonly property double viewEndTsMs: {
        if (!AppViewModel.hasPlaybackData) {
            return 0
        }
        if (totalSpanMs <= 0) {
            return totalEndTsMs
        }
        const e = Math.max(viewStartRatio, Math.min(1.0, viewEndRatio))
        let endVal = Math.round(totalStartTsMs + e * totalSpanMs)
        if (endVal <= viewStartTsMs && totalEndTsMs > totalStartTsMs) {
            endVal = Math.min(totalEndTsMs, viewStartTsMs + 1)
        }
        return endVal
    }
    readonly property double viewSpanMs: Math.max(0, viewEndTsMs - viewStartTsMs)
    readonly property real zoomFactor: {
        const spanRatio = Math.max(1e-6, viewEndRatio - viewStartRatio)
        return 1.0 / spanRatio
    }

    // 标尺悬浮状态（用于实时时间 Tooltip 与浅红色参考竖线）
    property bool rulerHoverActive: false
    property real rulerHoverX: 0
    property double rulerHoverTsMs: 0

    // 数据小矩形悬浮/拖拽实时时间戳 Tooltip 状态（零延迟立即显示在小矩形正上方）
    property bool tickTooltipActive: false
    property real tickTooltipX: 0
    property real tickTooltipRowTopY: 0
    property double tickTooltipTsMs: 0

    // 点击选中的数据块与右侧预览详情
    property bool hasSelectedTick: false
    property string selectedTickTopic: ""
    property string selectedTickDataType: ""
    property string selectedTickRendererKind: ""
    property double selectedTickTsMs: 0
    property var selectedItemDetail: ({})

    // 与 TrackTimelineItem::paint 严格保持一致的行悬浮高亮色
    readonly property color rowHoverColor: Theme.isLight ? "#C5D0DF" : "#38414F"
    readonly property color playheadColor: Theme.isLight ? "#DC2626" : "#EF4444"
    readonly property color rulerHoverLineColor: Theme.isLight
                                                     ? Qt.rgba(0.86, 0.15, 0.15, 0.28)
                                                     : Qt.rgba(0.94, 0.27, 0.27, 0.34)

    property int leftHoveredRow: -1
    property int rightHoveredRow: -1
    readonly property int hoveredRowIndex: {
        const idx = rightHoveredRow >= 0 ? rightHoveredRow : leftHoveredRow
        return (idx >= 0 && idx < visibleTrackRows.length) ? idx : -1
    }

    width: 1200
    height: 660
    minimumWidth: Math.min(Math.round(800 * Theme.canvasScale), 1400)
    minimumHeight: Math.min(Math.round(420 * Theme.canvasScale), 820)

    title: I18n.tr("tracks.title")
    color: Theme.bgSurface
    modality: Qt.NonModal
    flags: Qt.Window
    visible: AppViewModel.tracksWindowOpen

    function formatTs(tsMs) {
        if (!AppViewModel.hasPlaybackData) {
            return "--"
        }
        return Math.round(tsMs).toString() + " ms"
    }

    function formatSpan(spanMs) {
        if (!AppViewModel.hasPlaybackData) {
            return "--"
        }
        const rounded = Math.max(0, Math.round(spanMs))
        if (rounded >= 1000) {
            const sec = rounded / 1000.0
            const text = (rounded % 1000 === 0)
                             ? String(Math.round(sec))
                             : Number(sec.toFixed(2)).toString()
            return text + " s"
        }
        return rounded.toString() + " ms"
    }

    function formatCellStep(cellMs) {
        if (!AppViewModel.hasPlaybackData || cellMs <= 0) {
            return ""
        }
        const rounded = Math.max(10, Math.round(cellMs))
        if (rounded >= 60000 && rounded % 60000 === 0) {
            return Math.round(rounded / 60000) + I18n.tr("tracks.unit_min_cell")
        }
        if (rounded >= 1000) {
            const sec = rounded / 1000.0
            const text = (rounded % 1000 === 0)
                             ? String(Math.round(sec))
                             : Number(sec.toFixed(2)).toString()
            return text + I18n.tr("tracks.unit_s_cell")
        }
        return rounded.toString() + I18n.tr("tracks.unit_ms_cell")
    }

    function isGroupCollapsed(groupKey) {
        return Boolean(groupKey && groupKey.length > 0 && collapsedGroups[groupKey])
    }

    function toggleGroupCollapsed(groupKey) {
        if (!groupKey || groupKey.length === 0) {
            return
        }
        let next = {}
        for (let key in collapsedGroups) {
            next[key] = collapsedGroups[key]
        }
        next[groupKey] = !Boolean(collapsedGroups[groupKey])
        collapsedGroups = next
        leftHoveredRow = -1
        rightHoveredRow = -1
        tickTooltipActive = false
        if (trackTimelineCanvas) {
            trackTimelineCanvas.clearHover()
        }
    }

    function resetViewportRange() {
        viewStartRatio = 0.0
        viewEndRatio = 1.0
    }

    function minViewSpanRatio() {
        if (!AppViewModel.hasPlaybackData || totalSpanMs <= 0) {
            return 1.0
        }
        // 标尺最小单位为 10ms，最大放大后保持约 50ms 可见跨度，避免过度放大到 1ms 级刻度
        return Math.min(1.0, Math.max(50.0 / totalSpanMs, 1e-5))
    }

    function zoomViewportAt(anchorRatio, scaleFactor) {
        const curSpan = Math.max(1e-6, viewEndRatio - viewStartRatio)
        const minSpan = minViewSpanRatio()
        const nextSpan = Math.max(minSpan, Math.min(1.0, curSpan * scaleFactor))
        if (Math.abs(nextSpan - curSpan) < 1e-9) {
            return
        }
        const clampedAnchor = Math.max(0.0, Math.min(1.0, anchorRatio))
        // 若锚点在当前视口内则围绕鼠标位置缩放，否则围绕当前视口中心缩放避免视口突跳
        const effectiveAnchor = (clampedAnchor >= viewStartRatio && clampedAnchor <= viewEndRatio)
                                    ? clampedAnchor
                                    : (viewStartRatio + viewEndRatio) * 0.5
        const rel = curSpan > 0 ? ((effectiveAnchor - viewStartRatio) / curSpan) : 0.5
        let nextStart = effectiveAnchor - rel * nextSpan
        nextStart = Math.max(0.0, Math.min(1.0 - nextSpan, nextStart))
        viewStartRatio = nextStart
        viewEndRatio = nextStart + nextSpan
    }

    function panViewportToStart(targetStartRatio) {
        const span = Math.max(minViewSpanRatio(), Math.min(1.0, viewEndRatio - viewStartRatio))
        const clampedStart = Math.max(0.0, Math.min(1.0 - span, targetStartRatio))
        viewStartRatio = clampedStart
        viewEndRatio = clampedStart + span
    }

    function canSeekToTimestamp(tsMs) {
        if (!AppViewModel.hasPlaybackData) {
            return false
        }
        return tsMs >= AppViewModel.startTsMs && tsMs <= AppViewModel.maxPlayedTsMs
    }

    function seekToTimestampIfPlayed(tsMs) {
        if (!canSeekToTimestamp(tsMs)) {
            return false
        }
        AppViewModel.seekTo(Math.round(tsMs))
        return true
    }

    function updateTickTooltip(hit) {
        if (hit && hit.hit) {
            tickTooltipActive = true
            tickTooltipX = hit.tickX !== undefined ? hit.tickX : 0
            tickTooltipRowTopY = hit.rowTopY !== undefined ? hit.rowTopY : 0
            tickTooltipTsMs = hit.timestampMs !== undefined ? hit.timestampMs : 0
        } else {
            tickTooltipActive = false
        }
    }

    function selectTrackTick(hit) {
        if (!hit || !hit.hit) {
            return
        }
        const nextTopic = hit.topic || ""
        const nextDataType = hit.dataType || ""
        const nextRendererKind = hit.rendererKind || ""
        const nextTsMs = hit.timestampMs || 0
        if (hasSelectedTick &&
            selectedTickTopic === nextTopic &&
            selectedTickDataType === nextDataType &&
            Math.round(selectedTickTsMs) === Math.round(nextTsMs)) {
            return
        }
        selectedTickTopic = nextTopic
        selectedTickDataType = nextDataType
        selectedTickRendererKind = nextRendererKind
        selectedTickTsMs = nextTsMs
        const detail = AppViewModel.queryTrackItemDetail(
            selectedTickDataType,
            selectedTickTopic,
            selectedTickTsMs
        )
        selectedItemDetail = detail
        hasSelectedTick = Boolean(detail && detail.valid)
    }

    function clearSelectedTick() {
        hasSelectedTick = false
        selectedTickTopic = ""
        selectedTickDataType = ""
        selectedTickRendererKind = ""
        selectedTickTsMs = 0
        selectedItemDetail = ({})
    }

    Connections {
        target: AppViewModel
        function onStateChanged() {
            if (!AppViewModel.hasPlaybackData) {
                tracksWindow.resetViewportRange()
                tracksWindow.clearSelectedTick()
                tracksWindow.rulerHoverActive = false
                tracksWindow.tickTooltipActive = false
            }
        }
    }

    onVisibleChanged: {
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(tracksWindow.contentItem)
        closeGroupByPopup()
        leftHoveredRow = -1
        rightHoveredRow = -1
        rulerHoverActive = false
        tickTooltipActive = false
        if (trackTimelineCanvas) {
            trackTimelineCanvas.clearHover()
        }
    }

    onClosing: function(closeEvent) {
        void closeEvent
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(tracksWindow.contentItem)
        closeGroupByPopup()
        leftHoveredRow = -1
        rightHoveredRow = -1
        rulerHoverActive = false
        tickTooltipActive = false
        if (trackTimelineCanvas) {
            trackTimelineCanvas.clearHover()
        }
        if (AppViewModel.tracksWindowOpen) {
            AppViewModel.setTracksWindowOpen(false)
        }
    }

    Item {
        id: tracksWindowRoot
        width: parent.width / Theme.canvasScale
        height: parent.height / Theme.canvasScale
        scale: Theme.canvasScale
        transformOrigin: Item.TopLeft

        Item {
            id: tracksRoot
            objectName: "tracksContent"
            anchors.fill: parent

            readonly property int effectivePreviewWidth: Math.max(
                tracksWindow.minPreviewPaneWidth,
                Math.min(
                    tracksWindow.previewPaneWidth,
                    Math.min(
                        tracksWindow.maxPreviewPaneWidth,
                        Math.max(
                            tracksWindow.minPreviewPaneWidth,
                            width - tracksWindow.minLeftPaneWidth - tracksWindow.minTimelinePaneWidth - 2
                        )
                    )
                )
            )
            readonly property int mainSectionWidth: Math.max(1, width - effectivePreviewWidth - 1)
            readonly property int effectiveLeftWidth: Math.max(
                tracksWindow.minLeftPaneWidth,
                Math.min(
                    tracksWindow.leftPaneWidth,
                    Math.max(tracksWindow.minLeftPaneWidth, mainSectionWidth - tracksWindow.minTimelinePaneWidth - 1)
                )
            )

            // ==================== 左侧 + 中间轨道与小地图主区域 ====================
            Rectangle {
                id: tracksMainSection
                objectName: "tracksMainSection"
                anchors.top: parent.top
                anchors.bottom: tracksStatusBar.top
                anchors.left: parent.left
                width: tracksRoot.mainSectionWidth
                color: Theme.bgBase

                // 左侧 Topics 列表底板（无外边框轮廓，直接使用窗口底色 Theme.bgBase）
                Rectangle {
                    id: tracksTopicsCard
                    objectName: "tracksTopicsCard"
                    x: Theme.spacingXs
                    y: Theme.spacingXs
                    width: Math.max(120, tracksRoot.effectiveLeftWidth - Theme.spacingXs)
                    height: Math.max(0, minimapBar.y - Theme.spacingXs)
                    radius: 0
                    color: Theme.bgBase
                    z: 0
                }

                // 右侧轨道时间轴容器定位基准（各分组由 TrackTimelineView 独立绘制为圆角矩形卡片）
                Item {
                    id: tracksTimelineCard
                    objectName: "tracksTimelineCard"
                    anchors.left: tracksTopicsCard.right
                    anchors.leftMargin: Theme.spacingXs
                    anchors.right: parent.right
                    anchors.top: bodyArea.top
                    anchors.bottom: minimapBar.top
                    z: 0
                }

                // 顶部表头栏（左：Topics (N) + Group by 下拉切换；右：当前显示时间起止与当前播放时间戳）
                Item {
                    id: headerBar
                    objectName: "tracksHeaderBar"
                    anchors.top: parent.top
                    anchors.topMargin: Theme.spacingXs + 1
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: tracksWindow.headerBarHeight
                    z: 2

                    Item {
                        id: leftHeader
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        x: tracksTopicsCard.x + 1
                        width: Math.max(0, tracksTopicsCard.width - 2)

                        Text {
                            id: topicsTitleText
                            objectName: "tracksTopicCountLabel"
                            anchors.left: parent.left
                            anchors.leftMargin: 10
                            anchors.right: groupByControlRow.left
                            anchors.rightMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            elide: Text.ElideRight
                            text: I18n.trFmt("tracks.topics_count", [tracksWindow.enabledTopicCount])
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
                            font.weight: Font.DemiBold
                            color: Theme.textPrimary
                        }

                        Row {
                            id: groupByControlRow
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 5

                            Text {
                                objectName: "tracksGroupByLabel"
                                text: I18n.tr("tracks.group_by")
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeXs
                                color: Theme.textSecondary
                                anchors.verticalCenter: parent.verticalCenter
                            }

                            AppDropdown {
                                id: groupByDropdown
                                objectName: "tracksGroupByDropdown"
                                width: Theme.tracksGroupDropdownWidth
                                height: Theme.tracksGroupDropdownHeight
                                anchors.verticalCenter: parent.verticalCenter
                                externalPopup: true
                                expanded: tracksWindow.groupByPopupOpen
                                currentValue: tracksWindow.groupByDisplayLabel()
                                statusHint: TooltipBus.text("status.tracks_group_by")
                                onToggleRequested: tracksWindow.openGroupByPopup()
                            }
                        }
                    }

                    Item {
                        id: rightHeader
                        objectName: "tracksTimelineHeader"
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        x: tracksTimelineCard.x + 1
                        width: Math.max(0, tracksTimelineCard.width - 2)
                        clip: true

                        Text {
                            objectName: "tracksCurrentTsLabel"
                            anchors.centerIn: parent
                            visible: AppViewModel.hasPlaybackData
                            text: AppViewModel.loadingData && !AppViewModel.loadingFinished
                                      ? (I18n.tr("tracks.current_prefix") + tracksWindow.formatTs(AppViewModel.currentTsMs) +
                                         (AppViewModel.loadingPaused ? I18n.tr("tracks.buffered_suffix") : I18n.tr("tracks.loading_suffix")))
                                      : (I18n.tr("tracks.current_prefix") + tracksWindow.formatTs(AppViewModel.currentTsMs))
                            font.family: Theme.monoFontFamily
                            font.pixelSize: Theme.monoFontSizeTiny
                            color: Theme.textSecondary
                        }
                    }
                }

                // 轨道区域上方时间比例尺标尺栏
                Item {
                    id: rulerBar
                    objectName: "tracksRulerBar"
                    anchors.top: headerBar.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: tracksWindow.rulerBarHeight
                    z: 2

                    Item {
                        id: rulerLeftSpacer
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        x: tracksTopicsCard.x + 1
                        width: Math.max(0, tracksTopicsCard.width - 2)

                        Text {
                            objectName: "tracksViewSpanLabel"
                            anchors.left: parent.left
                            anchors.leftMargin: 10
                            anchors.right: parent.right
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            horizontalAlignment: Text.AlignRight
                            elide: Text.ElideRight
                            text: AppViewModel.hasPlaybackData
                                      ? (tracksWindow.formatSpan(tracksWindow.viewSpanMs) +
                                         (tracksRuler.cellStepMs > 0
                                              ? (" (" + tracksWindow.formatCellStep(tracksRuler.cellStepMs) + ")")
                                              : ""))
                                      : "--"
                            font.family: Theme.monoFontFamily
                            font.pixelSize: Theme.monoFontSizeTiny
                            color: Theme.textSecondary
                        }
                    }

                    Item {
                        id: rulerRightArea
                        objectName: "tracksRulerArea"
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        x: tracksTimelineCard.x + 1
                        width: Math.max(0, tracksTimelineCard.width - 2)
                        clip: true

                        TrackRulerView {
                            id: tracksRuler
                            objectName: "tracksRuler"
                            anchors.fill: parent
                            viewModel: AppViewModel
                            revision: tracksWindow.visible ? AppViewModel.sceneRevision : 0
                            isLightTheme: Theme.isLight
                            horizontalPadding: tracksWindow.timelineHorizontalPadding
                            viewStartRatio: tracksWindow.viewStartRatio
                            viewEndRatio: tracksWindow.viewEndRatio
                            hoverActive: tracksWindow.rulerHoverActive
                            hoverX: tracksWindow.rulerHoverX
                            monoFontFamily: Theme.monoFontFamily
                            monoFontPixelSize: Theme.monoFontSizeTiny
                        }

                        MouseArea {
                            id: rulerMouse
                            objectName: "tracksRulerMouse"
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.RightButton
                            cursorShape: (AppViewModel.hasPlaybackData &&
                                          tracksWindow.rulerHoverActive &&
                                          tracksWindow.canSeekToTimestamp(tracksWindow.rulerHoverTsMs))
                                             ? Qt.PointingHandCursor
                                             : Qt.ArrowCursor

                            property real rightPressX: 0
                            property real rightPressY: 0
                            property bool rightClickCandidate: false

                            function updateRulerStatusHint() {
                                if (!containsMouse) {
                                    TooltipBus.clearStatusHintFor(rulerMouse)
                                    return
                                }
                                if (AppViewModel.hasPlaybackData &&
                                    tracksWindow.rulerHoverActive &&
                                    !tracksWindow.canSeekToTimestamp(tracksWindow.rulerHoverTsMs)) {
                                    TooltipBus.setStatusHint(
                                        rulerMouse,
                                        true,
                                        TooltipBus.text("status.tracks_ruler_unplayed")
                                    )
                                } else {
                                    TooltipBus.setStatusHint(
                                        rulerMouse,
                                        true,
                                        TooltipBus.text("status.tracks_ruler")
                                    )
                                }
                            }

                            function updateRulerHover(mx) {
                                if (!AppViewModel.hasPlaybackData) {
                                    tracksWindow.rulerHoverActive = false
                                    updateRulerStatusHint()
                                    return
                                }
                                const pad = tracksWindow.timelineHorizontalPadding
                                const usableW = Math.max(1.0, width - pad * 2)
                                const clampedX = Math.max(pad, Math.min(pad + usableW, mx))
                                const ratio = (clampedX - pad) / usableW
                                tracksWindow.rulerHoverX = clampedX
                                tracksWindow.rulerHoverTsMs = Math.round(
                                    tracksWindow.viewStartTsMs + ratio * tracksWindow.viewSpanMs
                                )
                                tracksWindow.rulerHoverActive = true
                                updateRulerStatusHint()
                            }

                            onEntered: updateRulerHover(mouseX)
                            onPressed: function(mouse) {
                                if (mouse.button === Qt.RightButton) {
                                    rightPressX = mouse.x
                                    rightPressY = mouse.y
                                    rightClickCandidate = true
                                }
                            }
                            onPositionChanged: function(mouse) {
                                if (rightClickCandidate && (mouse.buttons & Qt.RightButton)) {
                                    const dx = mouse.x - rightPressX
                                    const dy = mouse.y - rightPressY
                                    if (dx * dx + dy * dy > 16) {
                                        rightClickCandidate = false
                                    }
                                }
                                updateRulerHover(mouse.x)
                            }
                            onCanceled: {
                                rightClickCandidate = false
                            }
                            onExited: {
                                rightClickCandidate = false
                                tracksWindow.rulerHoverActive = false
                                TooltipBus.clearStatusHintFor(rulerMouse)
                            }
                            onClicked: function(mouse) {
                                if (mouse.button !== Qt.RightButton) {
                                    return
                                }
                                const dx = mouse.x - rightPressX
                                const dy = mouse.y - rightPressY
                                const isCleanClick = rightClickCandidate && (dx * dx + dy * dy <= 16)
                                rightClickCandidate = false
                                if (!isCleanClick) {
                                    return
                                }
                                updateRulerHover(mouse.x)
                                // 右键单击标尺时仅在已播放（拥有快照）的时间区间内执行跳转
                                tracksWindow.seekToTimestampIfPlayed(tracksWindow.rulerHoverTsMs)
                            }
                        }
                    }
                }

                // 底部小地图区域（独立于上方轨道表单的圆角矩形卡片区域）
                Rectangle {
                    id: minimapBar
                    objectName: "tracksMinimapBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: tracksWindow.minimapBarHeight + Theme.spacingXs
                    color: Theme.bgBase

                    // 左侧小地图标题（上）与缩放倍率/重置按钮（下），独立于右侧小地图圆角卡片之外
                    Item {
                        id: minimapLeftInfo
                        anchors.top: parent.top
                        anchors.topMargin: Theme.spacingXs
                        anchors.bottom: parent.bottom
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingXs
                        width: Theme.isComfortable ? 116 : 96

                        Column {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: 10
                            anchors.rightMargin: 6
                            spacing: 4

                            Text {
                                width: parent.width
                                horizontalAlignment: Text.AlignRight
                                text: I18n.tr("tracks.minimap")
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeXs
                                font.weight: Font.DemiBold
                                color: Theme.textPrimary
                            }

                            Item {
                                width: parent.width
                                height: 22

                                Row {
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 4

                                    Text {
                                        objectName: "tracksZoomLabel"
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: tracksWindow.zoomFactor.toFixed(1) + "x"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: Theme.monoFontSizeTiny
                                        color: tracksWindow.isZoomed ? Theme.accent : Theme.textMuted
                                    }

                                    AppButton {
                                        id: resetZoomBtn
                                        objectName: "tracksResetZoomButton"
                                        anchors.verticalCenter: parent.verticalCenter
                                        iconSource: ":/ui_icons/undo.png"
                                        iconSize: 13
                                        width: 22
                                        height: 22
                                        minWidth: 22
                                        horizontalPadding: 0
                                        borderless: true
                                        enabledState: tracksWindow.isZoomed
                                        tooltipText: I18n.tr("common.reset")
                                        statusHint: TooltipBus.text("status.tracks_reset_zoom")
                                        onClicked: tracksWindow.resetViewportRange()
                                    }
                                }
                            }
                        }
                    }

                    // 右侧小地图本体圆角矩形卡片
                    Rectangle {
                        id: minimapCard
                        objectName: "tracksMinimapCard"
                        anchors.top: parent.top
                        anchors.topMargin: Theme.spacingXs
                        anchors.bottom: parent.bottom
                        anchors.left: minimapLeftInfo.right
                        anchors.leftMargin: Theme.spacingXs
                        anchors.right: parent.right
                        radius: Theme.dp(6)
                        color: Theme.bgSurface
                        border.width: 1
                        border.color: Theme.borderSubtle
                        clip: true

                        Item {
                            anchors.fill: parent
                            anchors.margins: 1

                    // 全时间轴小地图画布与缩放/拖拽交互层
                    Item {
                        id: minimapRightArea
                        objectName: "tracksMinimapRightArea"
                        anchors.fill: parent
                        clip: true

                        TrackMinimapView {
                            id: trackMinimapCanvas
                            objectName: "trackMinimapCanvas"
                            anchors.fill: parent
                            viewModel: AppViewModel
                            revision: tracksWindow.visible ? AppViewModel.sceneRevision : 0
                            isLightTheme: Theme.isLight
                            horizontalPadding: 4
                            viewStartRatio: tracksWindow.viewStartRatio
                            viewEndRatio: tracksWindow.viewEndRatio
                            hoveredViewport: minimapMouse.viewportHovered
                            draggingViewport: minimapMouse.draggingViewport
                        }

                        MouseArea {
                            id: minimapMouse
                            objectName: "tracksMinimapMouse"
                            anchors.fill: parent
                            hoverEnabled: true

                            property bool viewportHovered: false
                            property bool draggingViewport: false
                            property real dragStartMouseX: 0
                            property real dragStartViewStart: 0

                            function viewportBoundsPx() {
                                const pad = trackMinimapCanvas.horizontalPadding
                                const usableW = Math.max(1.0, width - pad * 2)
                                let x0 = pad + tracksWindow.viewStartRatio * usableW
                                let x1 = pad + tracksWindow.viewEndRatio * usableW
                                if (x1 - x0 < 8.0) {
                                    const cx = (x0 + x1) * 0.5
                                    x0 = Math.max(pad, Math.min(pad + usableW - 8.0, cx - 4.0))
                                    x1 = x0 + 8.0
                                }
                                return { x0: x0, x1: x1, pad: pad, usableW: usableW }
                            }

                            function hitViewport(mx) {
                                const b = viewportBoundsPx()
                                return mx >= (b.x0 - 2) && mx <= (b.x1 + 2)
                            }

                            cursorShape: draggingViewport
                                             ? Qt.ClosedHandCursor
                                             : (viewportHovered ? Qt.OpenHandCursor : Qt.ArrowCursor)

                            onEntered: {
                                viewportHovered = hitViewport(mouseX)
                                TooltipBus.setStatusHint(minimapMouse, true, TooltipBus.text("status.tracks_minimap"))
                            }
                            onExited: {
                                viewportHovered = false
                                TooltipBus.clearStatusHintFor(minimapMouse)
                            }
                            onPressed: function(mouse) {
                                const b = viewportBoundsPx()
                                if (!hitViewport(mouse.x)) {
                                    // 点击高亮矩形外部时，平滑将视口中心定位到点击位置并直接支持继续拖拽
                                    const clickRatio = Math.max(0.0, Math.min(1.0, (mouse.x - b.pad) / b.usableW))
                                    const span = tracksWindow.viewEndRatio - tracksWindow.viewStartRatio
                                    tracksWindow.panViewportToStart(clickRatio - span * 0.5)
                                }
                                draggingViewport = true
                                viewportHovered = true
                                dragStartMouseX = mouse.x
                                dragStartViewStart = tracksWindow.viewStartRatio
                            }
                            onPositionChanged: function(mouse) {
                                if (draggingViewport && pressed) {
                                    const b = viewportBoundsPx()
                                    const dxRatio = (mouse.x - dragStartMouseX) / b.usableW
                                    tracksWindow.panViewportToStart(dragStartViewStart + dxRatio)
                                } else {
                                    viewportHovered = hitViewport(mouse.x)
                                }
                            }
                            onReleased: {
                                draggingViewport = false
                                viewportHovered = containsMouse && hitViewport(mouseX)
                            }
                            onCanceled: {
                                draggingViewport = false
                                viewportHovered = false
                            }
                            onDoubleClicked: {
                                tracksWindow.resetViewportRange()
                            }
                            onWheel: function(wheel) {
                                const rawDelta = wheel.angleDelta.y !== 0
                                                     ? wheel.angleDelta.y
                                                     : wheel.pixelDelta.y
                                if (rawDelta === 0) {
                                    return
                                }
                                const b = viewportBoundsPx()
                                const anchorRatio = Math.max(0.0, Math.min(1.0, (wheel.x - b.pad) / b.usableW))
                                // 兼容普通鼠标滚轮（120/格）与高精触控板平滑滚动：向上放大、向下缩小
                                const steps = Math.max(-2.0, Math.min(2.0, rawDelta / 120.0))
                                const scaleFactor = Math.pow(0.8, steps)
                                tracksWindow.zoomViewportAt(anchorRatio, scaleFactor)
                                viewportHovered = hitViewport(wheel.x)
                                wheel.accepted = true
                            }
                        }
                    }
                        }
                    }
                }

                // 主体区域：左侧可折叠分组 Topic 列表 + 右侧时间轴轨道画布（共享垂直滚动偏移与悬浮行索引）
                Item {
                    id: bodyArea
                    objectName: "tracksBodyArea"
                    anchors.top: rulerBar.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: minimapBar.top
                    anchors.bottomMargin: 1
                    z: 2

                    // 左侧分组 Topic 列表（在此区域滚动鼠标滚轮控制上下翻动轨道列表）
                    Item {
                        id: leftPane
                        objectName: "tracksLeftPane"
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        x: tracksTopicsCard.x + 1
                        width: Math.max(0, tracksTopicsCard.width - 2)

                        HoverHandler {
                            id: leftPaneHoverHandler
                        }

                        Flickable {
                            id: leftListFlickable
                            objectName: "tracksLeftFlickable"
                            anchors.fill: parent
                            contentWidth: width
                            contentHeight: leftRowsColumn.implicitHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            interactive: false

                            Column {
                                id: leftRowsColumn
                                objectName: "tracksLeftRowsColumn"
                                width: leftListFlickable.width
                                spacing: 0

                                Repeater {
                                    id: leftRowsRepeater
                                    model: tracksWindow.visibleTrackRows

                                    Item {
                                        id: rowRoot
                                        required property var modelData
                                        required property int index

                                        readonly property bool isGroup: Boolean(modelData.isGroup)
                                        readonly property string groupKey: modelData.groupKey || ""
                                        readonly property bool isCollapsed: isGroup && tracksWindow.isGroupCollapsed(groupKey)
                                        readonly property bool isHovered: tracksWindow.hoveredRowIndex === index

                                        objectName: isGroup
                                                        ? ("tracksGroupRow_" + groupKey)
                                                        : ("tracksTopicRow_" + modelData.rendererKind + "_" + index)
                                        width: leftRowsColumn.width
                                        height: isGroup ? tracksWindow.groupRowHeight : tracksWindow.topicRowHeight

                                        // 分组模式下的 1px 竖向层级引导线（参考参数配置窗口风格）
                                        Rectangle {
                                            visible: !rowRoot.isGroup && rowRoot.groupKey.length > 0
                                            x: 11
                                            anchors.top: parent.top
                                            anchors.bottom: parent.bottom
                                            width: 1
                                            color: Theme.borderSubtle
                                        }

                                        Rectangle {
                                            id: rowBg
                                            objectName: "tracksLeftRowBg"
                                            anchors.fill: parent
                                            anchors.leftMargin: rowRoot.isGroup ? 6 : (rowRoot.groupKey.length > 0 ? 18 : 6)
                                            anchors.rightMargin: 6
                                            anchors.topMargin: rowRoot.isGroup ? 2 : 1
                                            anchors.bottomMargin: rowRoot.isGroup ? 2 : 1
                                            radius: Theme.radiusSm
                                            color: rowRoot.isHovered
                                                       ? (rowRoot.isGroup ? Theme.bgHover : tracksWindow.rowHoverColor)
                                                       : (rowRoot.isGroup ? Theme.bgBase : "transparent")
                                            border.width: rowRoot.isGroup ? 1 : 0
                                            border.color: Theme.borderSubtle
                                        }

                                        // 组名行折叠/展开箭头图标（右侧，与参数配置窗口一致）
                                        AppIcon {
                                            id: groupChevron
                                            visible: rowRoot.isGroup
                                            anchors.right: parent.right
                                            anchors.rightMargin: 12
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 10
                                            height: 10
                                            source: rowRoot.isCollapsed
                                                        ? ":/ui_icons/card_collapsed.png"
                                                        : ":/ui_icons/card_expanded.png"
                                            color: Theme.iconDefault
                                        }

                                        // 组名行文本：紧跟括号标示组内 Topic 数量
                                        Text {
                                            id: groupLabelText
                                            visible: rowRoot.isGroup
                                            anchors.left: parent.left
                                            anchors.leftMargin: 14
                                            anchors.right: groupChevron.left
                                            anchors.rightMargin: 6
                                            anchors.verticalCenter: parent.verticalCenter
                                            elide: Text.ElideRight
                                            text: (rowRoot.modelData.label || "") +
                                                  (rowRoot.modelData.topicCount !== undefined
                                                       ? (" (" + rowRoot.modelData.topicCount + ")")
                                                       : "")
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeXs
                                            font.weight: Font.DemiBold
                                            color: rowRoot.isHovered ? Theme.textPrimary : Theme.textSecondary
                                        }

                                        // Topic 行文本（分组模式下缩进归属在层级引导线右侧；不分组模式靠左对齐）
                                        Text {
                                            id: topicLabel
                                            visible: !rowRoot.isGroup
                                            anchors.left: parent.left
                                            anchors.leftMargin: rowRoot.groupKey.length > 0 ? 24 : 12
                                            anchors.right: parent.right
                                            anchors.rightMargin: vScrollTrack.visible ? 16 : 12
                                            anchors.verticalCenter: parent.verticalCenter
                                            elide: Text.ElideMiddle
                                            text: rowRoot.modelData.topic || ""
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: Theme.monoFontSizeXs
                                            color: Theme.textPrimary
                                        }

                                        MouseArea {
                                            id: leftRowMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: rowRoot.isGroup ? Qt.PointingHandCursor : Qt.ArrowCursor

                                            onClicked: {
                                                if (rowRoot.isGroup) {
                                                    tracksWindow.toggleGroupCollapsed(rowRoot.groupKey)
                                                }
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
                                                    wheel.accepted = true
                                                }
                                            }

                                            onContainsMouseChanged: {
                                                if (containsMouse) {
                                                    tracksWindow.leftHoveredRow = rowRoot.index
                                                } else if (tracksWindow.leftHoveredRow === rowRoot.index) {
                                                    tracksWindow.leftHoveredRow = -1
                                                }
                                                TooltipBus.setStatusHint(
                                                    leftRowMouse,
                                                    containsMouse,
                                                    TooltipBus.text("status.tracks_topics_list")
                                                )
                                                if (!rowRoot.isGroup && topicLabel.truncated) {
                                                    TooltipBus.handleHover(rowRoot, containsMouse, rowRoot.modelData.topic, { monospace: true })
                                                } else if (!containsMouse) {
                                                    TooltipBus.hideFor(rowRoot)
                                                }
                                            }
                                        }

                                        Component.onDestruction: {
                                            TooltipBus.hideFor(rowRoot)
                                            TooltipBus.clearStatusHintFor(leftRowMouse)
                                        }
                                    }
                                }
                            }
                        }

                        // 空白底部区域补齐滚轮上下滚动支持
                        MouseArea {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            z: -1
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
                                    wheel.accepted = true
                                }
                            }
                        }

                        // 可交互工业风垂直滚动条（仅当鼠标悬浮在左侧 Topics 区域或正在拖拽时显示）
                        Item {
                            id: vScrollTrack
                            objectName: "tracksVScrollBar"
                            visible: (leftListFlickable.contentHeight > leftListFlickable.height + 1) &&
                                     (leftPaneHoverHandler.hovered || vScrollMouse.pressed)
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.right: parent.right
                            anchors.topMargin: 2
                            anchors.bottomMargin: 2
                            anchors.rightMargin: 2
                            width: 10
                            z: 20

                            readonly property real maxContentY: Math.max(
                                1,
                                leftListFlickable.contentHeight - leftListFlickable.height
                            )
                            readonly property real thumbHeight: Math.max(
                                24,
                                height * (leftListFlickable.height / Math.max(1, leftListFlickable.contentHeight))
                            )
                            readonly property real travelRange: Math.max(1, height - thumbHeight)
                            readonly property real thumbY: travelRange * Math.max(
                                0,
                                Math.min(1, leftListFlickable.contentY / maxContentY)
                            )

                            Rectangle {
                                anchors.fill: parent
                                radius: 3
                                color: vScrollMouse.containsMouse || vScrollMouse.pressed
                                           ? (Theme.isLight ? Qt.rgba(0, 0, 0, 0.08) : Qt.rgba(1, 1, 1, 0.06))
                                           : "transparent"
                            }

                            Rectangle {
                                id: vScrollThumb
                                objectName: "tracksVScrollThumb"
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: (vScrollMouse.containsMouse || vScrollMouse.pressed) ? 7 : 5
                                radius: 3
                                y: vScrollTrack.thumbY
                                height: vScrollTrack.thumbHeight
                                color: vScrollMouse.pressed
                                           ? Theme.accent
                                           : (vScrollMouse.containsMouse ? Theme.textSecondary : Theme.borderStrong)
                                opacity: (vScrollMouse.containsMouse || vScrollMouse.pressed) ? 0.95 : 0.78
                            }

                            MouseArea {
                                id: vScrollMouse
                                objectName: "tracksVScrollMouse"
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor

                                property real dragStartY: 0
                                property real dragStartContentY: 0

                                onContainsMouseChanged: TooltipBus.setStatusHint(
                                    vScrollMouse,
                                    containsMouse,
                                    TooltipBus.text("status.tracks_scrollbar")
                                )

                                onPressed: function(mouse) {
                                    if (mouse.y < vScrollTrack.thumbY ||
                                        mouse.y > vScrollTrack.thumbY + vScrollTrack.thumbHeight) {
                                        const targetThumbY = Math.max(
                                            0,
                                            Math.min(vScrollTrack.travelRange, mouse.y - vScrollTrack.thumbHeight * 0.5)
                                        )
                                        leftListFlickable.contentY =
                                            (targetThumbY / vScrollTrack.travelRange) * vScrollTrack.maxContentY
                                    }
                                    dragStartY = mouse.y
                                    dragStartContentY = leftListFlickable.contentY
                                }

                                onPositionChanged: function(mouse) {
                                    if (!pressed) {
                                        return
                                    }
                                    const dy = mouse.y - dragStartY
                                    const nextY = dragStartContentY +
                                                  (dy / vScrollTrack.travelRange) * vScrollTrack.maxContentY
                                    leftListFlickable.contentY = Math.max(0, Math.min(vScrollTrack.maxContentY, nextY))
                                }

                                onWheel: function(wheel) {
                                    const delta = wheel.pixelDelta.y !== 0
                                                      ? wheel.pixelDelta.y
                                                      : (wheel.angleDelta.y / 120.0) * 36.0
                                    leftListFlickable.contentY = Math.max(
                                        0,
                                        Math.min(vScrollTrack.maxContentY, leftListFlickable.contentY - delta)
                                    )
                                    wheel.accepted = true
                                }
                            }
                        }
                    }

                    // 右侧时间轴轨道画布区（在此区域滚动鼠标滚轮实现精细横向平移时间轴）
                    Item {
                        id: rightPane
                        objectName: "tracksRightPane"
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        x: tracksTimelineCard.x + 1
                        width: Math.max(0, tracksTimelineCard.width - 2)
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
                            viewStartRatio: tracksWindow.viewStartRatio
                            viewEndRatio: tracksWindow.viewEndRatio
                            collapsedGroups: tracksWindow.collapsedGroupsList
                            hasSelectedTick: tracksWindow.hasSelectedTick
                            selectedTickTopic: tracksWindow.selectedTickTopic
                            selectedTickDataType: tracksWindow.selectedTickDataType
                            selectedTickTsMs: tracksWindow.selectedTickTsMs
                        }

                        MouseArea {
                            id: rightTracksMouse
                            objectName: "rightTracksMouse"
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton

                            property bool pointerInteractive: false
                            property bool scrubbingTrack: false
                            property int scrubRowIndex: -1
                            property real rightPressX: 0
                            property real rightPressY: 0
                            property bool rightClickCandidate: false

                            cursorShape: scrubbingTrack
                                             ? Qt.SizeHorCursor
                                             : (pointerInteractive ? Qt.PointingHandCursor : Qt.ArrowCursor)

                            function updateTrackStatusHint(hit) {
                                if (!containsMouse && !scrubbingTrack) {
                                    TooltipBus.clearStatusHintFor(rightTracksMouse)
                                    return
                                }
                                if (hit && hit.hit) {
                                    const hintKey = tracksWindow.canSeekToTimestamp(hit.timestampMs)
                                                        ? "status.tracks_canvas_tick_played"
                                                        : "status.tracks_canvas_tick_unplayed"
                                    TooltipBus.setStatusHint(rightTracksMouse, true, TooltipBus.text(hintKey))
                                } else {
                                    TooltipBus.setStatusHint(
                                        rightTracksMouse,
                                        true,
                                        TooltipBus.text("status.tracks_canvas")
                                    )
                                }
                            }

                            function syncHover(mx, my) {
                                const hit = trackTimelineCanvas.updateHoverAt(mx, my)
                                tracksWindow.rightHoveredRow = (hit && hit.rowIndex !== undefined)
                                                                   ? hit.rowIndex
                                                                   : trackTimelineCanvas.rowIndexAtY(my)
                                pointerInteractive = Boolean(hit && (hit.hit || hit.isGroup))
                                tracksWindow.updateTickTooltip(hit)
                                updateTrackStatusHint(hit)
                            }

                            onEntered: {
                                if (!scrubbingTrack) {
                                    syncHover(mouseX, mouseY)
                                }
                            }
                            onPressed: function(mouse) {
                                if (mouse.button === Qt.RightButton) {
                                    // 右键仅支持单击跳转，绝不触发任何拖拽或滑动交互
                                    rightPressX = mouse.x
                                    rightPressY = mouse.y
                                    rightClickCandidate = true
                                    return
                                }
                                if (mouse.button !== Qt.LeftButton) {
                                    return
                                }
                                const hit = trackTimelineCanvas.hitTestTick(mouse.x, mouse.y)
                                if (hit && hit.hit) {
                                    // 按住小矩形后锁定当前轨道，左右拖拽实时在右侧预览窗口刷新该轨道对应数据
                                    scrubbingTrack = true
                                    scrubRowIndex = hit.rowIndex
                                    tracksWindow.rightHoveredRow = scrubRowIndex
                                    const scrubbed = trackTimelineCanvas.scrubRowAtX(scrubRowIndex, mouse.x)
                                    const activeHit = (scrubbed && scrubbed.hit) ? scrubbed : hit
                                    tracksWindow.selectTrackTick(activeHit)
                                    tracksWindow.updateTickTooltip(activeHit)
                                    updateTrackStatusHint(activeHit)
                                    pointerInteractive = true
                                }
                            }
                            onPositionChanged: function(mouse) {
                                if (rightClickCandidate && (mouse.buttons & Qt.RightButton)) {
                                    const dx = mouse.x - rightPressX
                                    const dy = mouse.y - rightPressY
                                    if (dx * dx + dy * dy > 16) {
                                        rightClickCandidate = false
                                    }
                                    return
                                }
                                if (scrubbingTrack && (mouse.buttons & Qt.LeftButton)) {
                                    // 拖拽锁定期间严格忽略纵向位移，即使鼠标越过当前轨道也不切换到其他轨道
                                    tracksWindow.rightHoveredRow = scrubRowIndex
                                    const scrubbed = trackTimelineCanvas.scrubRowAtX(scrubRowIndex, mouse.x)
                                    if (scrubbed && scrubbed.hit) {
                                        tracksWindow.selectTrackTick(scrubbed)
                                        tracksWindow.updateTickTooltip(scrubbed)
                                        updateTrackStatusHint(scrubbed)
                                    }
                                    return
                                }
                                syncHover(mouse.x, mouse.y)
                            }
                            onReleased: function(mouse) {
                                if (mouse.button === Qt.LeftButton && scrubbingTrack) {
                                    scrubbingTrack = false
                                    scrubRowIndex = -1
                                    if (containsMouse) {
                                        syncHover(mouse.x, mouse.y)
                                    } else {
                                        tracksWindow.rightHoveredRow = -1
                                        pointerInteractive = false
                                        tracksWindow.tickTooltipActive = false
                                        trackTimelineCanvas.clearHover()
                                        TooltipBus.clearStatusHintFor(rightTracksMouse)
                                    }
                                }
                            }
                            onCanceled: {
                                scrubbingTrack = false
                                scrubRowIndex = -1
                                rightClickCandidate = false
                                tracksWindow.rightHoveredRow = -1
                                pointerInteractive = false
                                tracksWindow.tickTooltipActive = false
                                trackTimelineCanvas.clearHover()
                                TooltipBus.clearStatusHintFor(rightTracksMouse)
                            }
                            onExited: {
                                if (!scrubbingTrack) {
                                    tracksWindow.rightHoveredRow = -1
                                    pointerInteractive = false
                                    tracksWindow.tickTooltipActive = false
                                    trackTimelineCanvas.clearHover()
                                    TooltipBus.clearStatusHintFor(rightTracksMouse)
                                }
                            }
                            onClicked: function(mouse) {
                                if (mouse.button === Qt.RightButton) {
                                    const dx = mouse.x - rightPressX
                                    const dy = mouse.y - rightPressY
                                    const isCleanClick = rightClickCandidate && (dx * dx + dy * dy <= 16)
                                    rightClickCandidate = false
                                    if (!isCleanClick) {
                                        return
                                    }
                                    // 右键单击已播放（拥有快照）的小矩形时直接跳转至该时间戳
                                    const hit = trackTimelineCanvas.hitTestTick(mouse.x, mouse.y)
                                    if (hit && hit.hit) {
                                        tracksWindow.seekToTimestampIfPlayed(hit.timestampMs)
                                    }
                                    return
                                }
                                const hit = trackTimelineCanvas.hitTestTick(mouse.x, mouse.y)
                                if (hit && hit.isGroup) {
                                    tracksWindow.toggleGroupCollapsed(hit.groupKey)
                                    return
                                }
                                if (hit && hit.hit) {
                                    tracksWindow.selectTrackTick(hit)
                                    tracksWindow.updateTickTooltip(hit)
                                    updateTrackStatusHint(hit)
                                }
                            }
                            onWheel: function(wheel) {
                                // 在轨道区域滚动鼠标滚轮：以较小步调横向精细平移当前显示的时间轴范围
                                const curSpan = Math.max(0.0, tracksWindow.viewEndRatio - tracksWindow.viewStartRatio)
                                if (!AppViewModel.hasPlaybackData || curSpan >= 1.0 - 1e-6) {
                                    wheel.accepted = true
                                    return
                                }
                                let rawDelta = 0
                                if (wheel.angleDelta.x !== 0) {
                                    rawDelta = wheel.angleDelta.x
                                } else if (wheel.angleDelta.y !== 0) {
                                    rawDelta = wheel.angleDelta.y
                                } else if (wheel.pixelDelta.x !== 0) {
                                    rawDelta = wheel.pixelDelta.x
                                } else {
                                    rawDelta = wheel.pixelDelta.y
                                }
                                if (rawDelta === 0) {
                                    return
                                }
                                const steps = Math.max(-2.0, Math.min(2.0, rawDelta / 120.0))
                                // 每次标准滚轮格仅移动当前视口宽度的 6%，便于精细定位局部时间范围
                                const deltaRatio = -steps * curSpan * 0.06
                                tracksWindow.panViewportToStart(tracksWindow.viewStartRatio + deltaRatio)
                                if (!scrubbingTrack) {
                                    syncHover(wheel.x, wheel.y)
                                }
                                wheel.accepted = true
                            }
                        }

                        // 标尺悬浮时向下贯穿所有轨道的浅红色参考竖线
                        Rectangle {
                            id: rulerHoverLine
                            objectName: "tracksRulerHoverLine"
                            visible: tracksWindow.rulerHoverActive && AppViewModel.hasPlaybackData
                            enabled: false
                            z: 15
                            x: Math.floor(tracksWindow.rulerHoverX)
                            y: 0
                            width: 1
                            height: parent.height
                            color: tracksWindow.rulerHoverLineColor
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

                // 左侧 Topic 列卡片与右侧轨道卡片之间的拖拽调宽热区（常态隐藏，悬停/拖拽时在缝隙中央高亮）
                MouseArea {
                    id: splitterHandle
                    objectName: "tracksSplitterHandle"
                    anchors.top: tracksTopicsCard.top
                    anchors.bottom: tracksTopicsCard.bottom
                    x: tracksTopicsCard.x + tracksTopicsCard.width + Math.floor(Theme.spacingXs * 0.5) - Math.floor(width * 0.5)
                    width: Math.max(8, Theme.spacingXs + 4)
                    z: 25
                    acceptedButtons: Qt.LeftButton
                    cursorShape: Qt.SplitHCursor
                    hoverEnabled: true
                    preventStealing: true

                    Rectangle {
                        objectName: "tracksSplitterHighlight"
                        visible: splitterHandle.containsMouse || splitterHandle.pressed
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 3
                        radius: 1
                        color: Theme.borderAccent
                    }

                    property real pressGlobalX: 0
                    property int startWidth: 270

                    onContainsMouseChanged: TooltipBus.setStatusHint(
                        splitterHandle,
                        containsMouse,
                        TooltipBus.text("status.tracks_splitter")
                    )

                    onPressed: function(mouse) {
                        TooltipBus.hideAll()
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
                            tracksRoot.mainSectionWidth - tracksWindow.minTimelinePaneWidth - 1
                        )
                        tracksWindow.leftPaneWidth = Math.max(
                            tracksWindow.minLeftPaneWidth,
                            Math.min(maxLeft, Math.round(startWidth + (pt.x - pressGlobalX)))
                        )
                    }
                }
            }

            // 轨道主区域与右侧数据预览窗口之间的可拖拽调宽分隔线（常态隐藏，悬停/拖拽时显示在两者缝隙上）
            Item {
                id: previewSplitterDivider
                objectName: "tracksPreviewSplitter"
                anchors.top: parent.top
                anchors.bottom: tracksStatusBar.top
                anchors.left: tracksMainSection.right
                anchors.leftMargin: Math.ceil(Theme.spacingXs * 0.5)
                width: 0
                z: 25

                Rectangle {
                    objectName: "tracksPreviewSplitterHighlight"
                    visible: previewSplitterMouse.containsMouse || previewSplitterMouse.pressed
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 3
                    radius: 1
                    color: Theme.borderAccent
                }

                MouseArea {
                    id: previewSplitterMouse
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: Math.max(8, Theme.spacingXs + 4)
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SplitHCursor

                    property real pressGlobalX: 0
                    property int startWidth: 300

                    onContainsMouseChanged: TooltipBus.setStatusHint(
                        previewSplitterMouse,
                        containsMouse,
                        TooltipBus.text("status.tracks_splitter")
                    )

                    onPressed: function(mouse) {
                        TooltipBus.hideAll()
                        pressGlobalX = mapToItem(tracksRoot, mouse.x, 0).x
                        startWidth = tracksRoot.effectivePreviewWidth
                    }

                    onPositionChanged: function(mouse) {
                        if (!pressed) {
                            return
                        }
                        const curX = mapToItem(tracksRoot, mouse.x, 0).x
                        const maxAllowed = Math.min(
                            tracksWindow.maxPreviewPaneWidth,
                            Math.max(
                                tracksWindow.minPreviewPaneWidth,
                                tracksRoot.width - tracksWindow.minLeftPaneWidth - tracksWindow.minTimelinePaneWidth - 2
                            )
                        )
                        tracksWindow.previewPaneWidth = Math.max(
                            tracksWindow.minPreviewPaneWidth,
                            Math.min(maxAllowed, Math.round(startWidth - (curX - pressGlobalX)))
                        )
                    }
                }
            }

            // ==================== 右侧整体数据预览窗口（圆角矩形卡片） ====================
            Rectangle {
                id: previewPane
                objectName: "tracksPreviewPane"
                anchors.top: parent.top
                anchors.bottom: tracksStatusBar.top
                anchors.left: tracksMainSection.right
                anchors.right: parent.right
                color: Theme.bgBase
                clip: true

                Rectangle {
                    id: previewCard
                    objectName: "tracksPreviewCard"
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spacingXs
                    anchors.rightMargin: Theme.spacingXs
                    anchors.topMargin: Theme.spacingXs
                    anchors.bottomMargin: 0
                    radius: Theme.dp(6)
                    color: Theme.bgSurface
                    border.width: 1
                    border.color: Theme.borderSubtle
                    clip: true

                    Item {
                        anchors.fill: parent
                        anchors.margins: 1

                // 预览面板顶栏（透明底色以完整保留卡片顶部圆角）
                Item {
                    id: previewHeader
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: tracksWindow.headerBarHeight

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        text: I18n.tr("tracks.data_preview")
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeSm
                        font.weight: Font.DemiBold
                        color: Theme.textPrimary
                    }

                    AppButton {
                        id: copyPreviewJsonBtn
                        objectName: "tracksCopyPreviewButton"
                        visible: tracksWindow.hasSelectedTick
                        anchors.right: parent.right
                        anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        iconSource: ":/ui_icons/copy.png"
                        iconSize: 13
                        width: 22
                        height: 22
                        minWidth: 22
                        horizontalPadding: 0
                        borderless: true
                        tooltipText: I18n.tr("tracks.copy_json")
                        statusHint: TooltipBus.text("status.tracks_preview_copy")
                        onClicked: {
                            const text = tracksWindow.selectedItemDetail.jsonText || ""
                            if (text.length > 0) {
                                AppViewModel.copyToClipboard(text)
                                TooltipBus.showNotice(copyPreviewJsonBtn, I18n.tr("common.copied"), ":/ui_icons/checked.png")
                            }
                        }
                    }
                }

                // 未选中数据块时的空状态提示
                Text {
                    id: previewEmptyHint
                    objectName: "tracksPreviewEmptyHint"
                    visible: !tracksWindow.hasSelectedTick
                    anchors.centerIn: parent
                    width: Math.max(120, parent.width - 32)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: I18n.tr("tracks.preview_empty")
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                    color: Theme.textMuted
                }

                // 已选中数据块时的可滚动详情内容
                Flickable {
                    id: previewFlickable
                    objectName: "tracksPreviewContent"
                    visible: tracksWindow.hasSelectedTick
                    anchors.top: previewHeader.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    contentWidth: width
                    contentHeight: previewColumn.implicitHeight + 16
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    Column {
                        id: previewColumn
                        width: previewFlickable.width - 16
                        x: 8
                        y: 8
                        spacing: 8

                        // 基础元信息（直接展示在预览区域，不使用卡片样式）
                        Item {
                            width: parent.width
                            height: metaCol.implicitHeight + 4

                            Column {
                                id: metaCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.leftMargin: 2
                                anchors.rightMargin: 2
                                anchors.topMargin: 2
                                spacing: 4

                                Text {
                                    objectName: "tracksPreviewTopicText"
                                    width: parent.width
                                    text: tracksWindow.selectedItemDetail.topic || ""
                                    font.family: Theme.monoFontFamily
                                    font.pixelSize: Theme.monoFontSizeXs
                                    font.weight: Font.DemiBold
                                    color: Theme.textPrimary
                                    wrapMode: Text.WrapAnywhere
                                }

                                Flow {
                                    width: parent.width
                                    spacing: 6

                                    Rectangle {
                                        height: 18
                                        width: typeBadgeText.implicitWidth + 10
                                        radius: 2
                                        color: Theme.accentSoft
                                        border.width: 1
                                        border.color: Theme.borderAccent

                                        Text {
                                            id: typeBadgeText
                                            objectName: "tracksPreviewTypeText"
                                            anchors.centerIn: parent
                                            text: tracksWindow.selectedItemDetail.dataType || ""
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: Theme.monoFontSizeTiny
                                            color: Theme.textPrimary
                                        }
                                    }

                                    Rectangle {
                                        height: 18
                                        width: tsBadgeText.implicitWidth + 10
                                        radius: 2
                                        color: Theme.bgHeader
                                        border.width: 1
                                        border.color: Theme.borderSubtle

                                        Text {
                                            id: tsBadgeText
                                            objectName: "tracksPreviewTsText"
                                            anchors.centerIn: parent
                                            text: tracksWindow.selectedItemDetail.timestampMs !== undefined
                                                      ? (Math.round(tracksWindow.selectedItemDetail.timestampMs) + " ms")
                                                      : "--"
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: Theme.monoFontSizeTiny
                                            color: Theme.textSecondary
                                        }
                                    }

                                    Rectangle {
                                        height: 18
                                        width: countBadgeText.implicitWidth + 10
                                        radius: 2
                                        color: Theme.bgHeader
                                        border.width: 1
                                        border.color: Theme.borderSubtle

                                        Text {
                                            id: countBadgeText
                                            anchors.centerIn: parent
                                            text: (tracksWindow.selectedItemDetail.recordCount || 0) + I18n.tr("tracks.rec_suffix") +
                                                  (tracksWindow.selectedItemDetail.memoryText || "0 B")
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: Theme.monoFontSizeTiny
                                            color: Theme.textMuted
                                        }
                                    }
                                }
                            }
                        }

                        // 逐条记录详情列表
                        Repeater {
                            model: tracksWindow.selectedItemDetail.records || []

                            Rectangle {
                                id: recCard
                                required property var modelData
                                property bool expanded: true
                                width: previewColumn.width
                                height: recCol.implicitHeight + 14
                                radius: Theme.radiusSm
                                color: Theme.bgBase
                                border.width: 1
                                border.color: Theme.borderSubtle

                                Column {
                                    id: recCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 7
                                    spacing: recCard.expanded ? 6 : 0

                                    Item {
                                        width: parent.width
                                        height: Math.max(20, recTitleText.implicitHeight + 2)

                                        Row {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            spacing: 5

                                            AppIcon {
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: 10
                                                height: 10
                                                source: recCard.expanded
                                                            ? ":/ui_icons/card_expanded.png"
                                                            : ":/ui_icons/card_collapsed.png"
                                                color: recHeaderMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                                            }

                                            Text {
                                                id: recTitleText
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: I18n.tr("tracks.record_prefix") + recCard.modelData.index
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                font.weight: Font.DemiBold
                                                color: recHeaderMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                                            }

                                            Text {
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: I18n.tr("tracks.arrival_prefix") + Math.round(recCard.modelData.arrivalTsMs || 0) + " ms  (" +
                                                      (recCard.modelData.memoryText || "0 B") + ")"
                                                font.family: Theme.monoFontFamily
                                                font.pixelSize: Theme.monoFontSizeTiny
                                                color: Theme.textMuted
                                            }
                                        }

                                        MouseArea {
                                            id: recHeaderMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: recCard.expanded = !recCard.expanded
                                        }
                                    }

                                    Column {
                                        id: recBodyCol
                                        visible: recCard.expanded
                                        width: parent.width
                                        spacing: 6

                                    // 文本日志正文块
                                    Rectangle {
                                        visible: (modelData.textContent || "").length > 0
                                        width: parent.width
                                        height: logTextContent.implicitHeight + 10
                                        radius: 2
                                        color: Theme.bgSurface
                                        border.width: 1
                                        border.color: Theme.borderSubtle

                                        Text {
                                            id: logTextContent
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.margins: 5
                                            text: modelData.textContent || ""
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: Theme.monoFontSizeTiny
                                            color: Theme.textPrimary
                                            wrapMode: Text.WrapAnywhere
                                        }
                                    }

                                    // 结构化键值字段列表
                                    Column {
                                        visible: (modelData.fields || []).length > 0
                                        width: parent.width
                                        spacing: 3

                                        Repeater {
                                            model: modelData.fields || []

                                            Row {
                                                required property var modelData
                                                width: recCol.width
                                                spacing: 6

                                                Text {
                                                    width: Math.min(108, Math.floor(parent.width * 0.42))
                                                    text: modelData.key || ""
                                                    font.family: Theme.monoFontFamily
                                                    font.pixelSize: Theme.monoFontSizeTiny
                                                    color: Theme.textMuted
                                                    elide: Text.ElideRight
                                                }

                                                Text {
                                                    width: Math.max(40, parent.width - Math.min(108, Math.floor(parent.width * 0.42)) - 6)
                                                    text: modelData.value || ""
                                                    font.family: Theme.monoFontFamily
                                                    font.pixelSize: Theme.monoFontSizeTiny
                                                    color: Theme.textPrimary
                                                    wrapMode: Text.WrapAnywhere
                                                }
                                            }
                                        }
                                    }

                                    // 图像路径与缩略图预览（针对 Images 数据类型）
                                    Column {
                                        visible: (modelData.imageItems || []).length > 0
                                        width: parent.width
                                        spacing: 6

                                        Repeater {
                                            model: modelData.imageItems || []

                                            Column {
                                                required property var modelData
                                                width: recCol.width
                                                spacing: 3

                                                Text {
                                                    width: parent.width
                                                    text: (modelData.key || "") + ": " + (modelData.path || "")
                                                    font.family: Theme.monoFontFamily
                                                    font.pixelSize: Theme.monoFontSizeTiny
                                                    color: Theme.textSecondary
                                                    wrapMode: Text.WrapAnywhere
                                                }

                                                Rectangle {
                                                    width: parent.width
                                                    height: 120
                                                    radius: 2
                                                    color: Theme.bgBase
                                                    border.width: 1
                                                    border.color: Theme.borderSubtle
                                                    clip: true

                                                    Image {
                                                        anchors.fill: parent
                                                        anchors.margins: 2
                                                        source: modelData.imageUrl || ""
                                                        fillMode: Image.PreserveAspectFit
                                                        asynchronous: true
                                                        cache: false
                                                    }
                                                }
                                            }
                                        }
                                    }

                                    // 点云 / 激光 / 路径 / 图元采样明细
                                    Rectangle {
                                        visible: (modelData.sampleLines || []).length > 0
                                        width: parent.width
                                        height: sampleCol.implicitHeight + 10
                                        radius: 2
                                        color: Theme.bgBase
                                        border.width: 1
                                        border.color: Theme.borderSubtle

                                        Column {
                                            id: sampleCol
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.margins: 5
                                            spacing: 2

                                            Text {
                                                text: I18n.tr("tracks.samples")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeTiny
                                                font.weight: Font.DemiBold
                                                color: Theme.textMuted
                                            }

                                            Repeater {
                                                model: modelData.sampleLines || []

                                                Text {
                                                    required property string modelData
                                                    width: sampleCol.width
                                                    text: modelData
                                                    font.family: Theme.monoFontFamily
                                                    font.pixelSize: Theme.monoFontSizeTiny
                                                    color: Theme.textSecondary
                                                    wrapMode: Text.WrapAnywhere
                                                }
                                            }
                                        }
                                    }
                                    }
                                }
                            }
                        }

                        // 完整结构化 JSON 摘要区（可折叠卡片，默认折叠）
                        Rectangle {
                            id: rawJsonCard
                            objectName: "tracksPreviewRawJsonCard"
                            property bool expanded: false
                            visible: (tracksWindow.selectedItemDetail.jsonText || "").length > 0
                            width: parent.width
                            height: jsonCol.implicitHeight + 14
                            radius: Theme.radiusSm
                            color: Theme.bgBase
                            border.width: 1
                            border.color: Theme.borderSubtle

                            Column {
                                id: jsonCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 7
                                spacing: rawJsonCard.expanded ? 6 : 0

                                Item {
                                    id: rawJsonHeader
                                    objectName: "tracksPreviewRawJsonHeader"
                                    width: parent.width
                                    height: Math.max(20, rawJsonTitleText.implicitHeight + 2)

                                    Row {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: 5

                                        AppIcon {
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 10
                                            height: 10
                                            source: rawJsonCard.expanded
                                                        ? ":/ui_icons/card_expanded.png"
                                                        : ":/ui_icons/card_collapsed.png"
                                            color: rawJsonHeaderMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                                        }

                                        Text {
                                            id: rawJsonTitleText
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: I18n.tr("tracks.raw_summary")
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeXs
                                            font.weight: Font.DemiBold
                                            color: rawJsonHeaderMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                                        }
                                    }

                                    MouseArea {
                                        id: rawJsonHeaderMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: rawJsonCard.expanded = !rawJsonCard.expanded
                                    }
                                }

                                Rectangle {
                                    visible: rawJsonCard.expanded
                                    width: parent.width
                                    height: rawJsonText.implicitHeight + 10
                                    radius: 2
                                    color: Theme.bgSurface
                                    border.width: 1
                                    border.color: Theme.borderSubtle

                                    TextEdit {
                                        id: rawJsonText
                                        objectName: "tracksPreviewJsonText"
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 5
                                        readOnly: true
                                        selectByMouse: true
                                        wrapMode: TextEdit.WrapAnywhere
                                        text: tracksWindow.selectedItemDetail.jsonText || ""
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: Theme.monoFontSizeTiny
                                        color: Theme.textSecondary
                                    }
                                }
                            }
                        }
                    }
                }
                    }
                }
            }

            // 标尺悬浮实时时间 Tooltip（随鼠标横向实时跟随，零延迟显示该位置时间）
            Rectangle {
                id: rulerTooltip
                objectName: "tracksRulerTooltip"
                visible: tracksWindow.rulerHoverActive && AppViewModel.hasPlaybackData
                enabled: false
                z: 40
                radius: 4
                color: Theme.bgElevated
                border.width: 1
                border.color: Theme.borderStrong
                width: rulerTooltipText.implicitWidth + 12
                height: rulerTooltipText.implicitHeight + 6

                readonly property real rawX: tracksRoot.effectiveLeftWidth + 1 + tracksWindow.rulerHoverX - width * 0.5
                x: Math.max(
                    tracksRoot.effectiveLeftWidth + 4,
                    Math.min(tracksRoot.mainSectionWidth - width - 4, rawX)
                )
                // 从标尺正上方弹出显示当前悬浮时间戳
                y: Math.max(2, tracksWindow.headerBarHeight - height - 2)

                Text {
                    id: rulerTooltipText
                    anchors.centerIn: parent
                    text: tracksWindow.formatTs(tracksWindow.rulerHoverTsMs)
                    font.family: Theme.monoFontFamily
                    font.pixelSize: Theme.monoFontSizeTiny
                    color: Theme.textPrimary
                }
            }

            // 轨道小矩形悬浮/拖拽实时时间戳 Tooltip（零延迟立即显示在小矩形正上方）
            Rectangle {
                id: tickTooltip
                objectName: "tracksTickTooltip"
                visible: tracksWindow.tickTooltipActive && !tracksWindow.rulerHoverActive && AppViewModel.hasPlaybackData
                enabled: false
                z: 42
                radius: 4
                color: Theme.bgElevated
                border.width: 1
                border.color: Theme.borderStrong
                width: tickTooltipText.implicitWidth + 12
                height: tickTooltipText.implicitHeight + 6

                readonly property real rawX: tracksRoot.effectiveLeftWidth + 1 + tracksWindow.tickTooltipX - width * 0.5
                readonly property real rawY: tracksWindow.headerBarHeight + tracksWindow.rulerBarHeight +
                                             tracksWindow.tickTooltipRowTopY - height - 2
                x: Math.max(
                    tracksRoot.effectiveLeftWidth + 4,
                    Math.min(tracksRoot.mainSectionWidth - width - 4, rawX)
                )
                y: Math.max(
                    2,
                    Math.min(
                        tracksRoot.height - tracksWindow.minimapBarHeight - tracksWindow.statusBarHeight - height - 2,
                        rawY
                    )
                )

                Text {
                    id: tickTooltipText
                    anchors.centerIn: parent
                    text: tracksWindow.formatTs(tracksWindow.tickTooltipTsMs)
                    font.family: Theme.monoFontFamily
                    font.pixelSize: Theme.monoFontSizeTiny
                    color: Theme.textPrimary
                }
            }

            // ==================== 底部 3 行操作提示状态栏 ====================
            Rectangle {
                id: tracksStatusBar
                objectName: "tracksStatusBar"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: tracksWindow.statusBarHeight
                color: Theme.bgBase

                readonly property string liveHint: TooltipBus.statusHintFor(tracksWindow.contentItem)

                Text {
                    id: tracksStatusHintText
                    objectName: "tracksStatusHintText"
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spacingMd
                    anchors.rightMargin: Theme.spacingMd
                    anchors.topMargin: Theme.spacingSm
                    anchors.bottomMargin: Theme.spacingSm
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    lineHeight: 1.35
                    text: tracksStatusBar.liveHint.length > 0
                              ? tracksStatusBar.liveHint
                              : TooltipBus.text("status.tracks_default_hint")
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                    color: tracksStatusBar.liveHint.length > 0 ? Theme.textPrimary : Theme.textMuted
                }
            }
        }

    // 顶层 Group By 下拉弹出菜单覆盖层（防止被窄顶栏裁剪，点击空白处收起）
    Item {
        id: tracksPopupOverlay
        anchors.fill: parent
        visible: tracksWindow.groupByPopupOpen
        z: 200

        MouseArea {
            anchors.fill: parent
            onClicked: tracksWindow.closeGroupByPopup()
            onWheel: function(wheel) {
                wheel.accepted = true
            }
        }

        AppPopupMenu {
            id: tracksGroupByMenu
            objectName: "tracksGroupByPopupMenu"
            z: 2
            visible: tracksWindow.groupByPopupOpen
            x: tracksWindow.groupByPopupX
            y: tracksWindow.groupByPopupY
            menuWidth: tracksWindow.groupByPopupWidth
            maxMenuHeight: 180
            items: [
                {
                    id: "renderer",
                    label: I18n.tr("tracks.group_renderer"),
                    checkable: true,
                    checked: AppViewModel.tracksGroupBy === "renderer"
                },
                {
                    id: "data_type",
                    label: I18n.tr("tracks.group_data_type"),
                    checkable: true,
                    checked: AppViewModel.tracksGroupBy === "data_type"
                },
                {
                    id: "none",
                    label: I18n.tr("tracks.group_none"),
                    checkable: true,
                    checked: AppViewModel.tracksGroupBy === "none"
                }
            ]
            onItemTriggered: function(itemId) {
                AppViewModel.setTracksGroupBy(itemId)
                tracksWindow.collapsedGroups = ({})
                tracksWindow.leftHoveredRow = -1
                tracksWindow.rightHoveredRow = -1
                tracksWindow.closeGroupByPopup()
            }
            onCloseRequested: tracksWindow.closeGroupByPopup()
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
        extraRoots: tracksWindow.groupByPopupOpen ? [tracksGroupByMenu] : []
    }
    }
}
