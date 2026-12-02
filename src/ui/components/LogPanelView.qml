import QtQuick
import RobotReplay
import RobotReplay.App 1.0

// 统一单一 Logs Panel 日志视图面板（所有已勾选的 LogView 渲染器在同一窗口内通过下拉列表切换）：
// - 标题栏下方第一行放置 LogView 下拉选择器，列出当前勾选了 checkbox 的全部 LogView 渲染器名称；
// - 下拉列表为空时隐藏日志工具栏与列表，显示空态提示；
// - 仅当窗口打开且存在当前选中的 LogView 时才绑定其虚拟列表模型进行渲染，其余 LogView 与关闭态仅后台刷新数据、不渲染。
Item {
    id: root

    property bool panelVisible: false
    property bool showTopDivider: false
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true
    property int defaultDetachedWidth: 420
    property var popupController: null
    property bool reorderable: false
    property bool canMoveUp: false
    property bool canMoveDown: false

    property alias detached: panel.detached
    readonly property bool isDockedVisible: panel.isDockedVisible
    readonly property alias detachedWindowItem: panel.detachedWindowItem
    readonly property alias panelItem: panel
    readonly property alias selectorDropdownItem: logViewSelectorDrop
    readonly property alias toolbarItem: logToolbar
    readonly property alias tagFilterDropItem: logTagFilterDrop
    readonly property alias locateButtonItem: logLocateBtn
    readonly property alias listViewItem: logListView
    readonly property string windowTitle: panel.windowTitle

    signal closeRequested()
    signal detachRequested()
    signal docked()
    signal moveUpRequested()
    signal moveDownRequested()

    readonly property var enabledLogViews: {
        const src = AppViewModel.logViewsModel || []
        let out = []
        for (let i = 0; i < src.length; ++i) {
            const entry = src[i]
            if (entry && entry.enabled) {
                out.push(entry)
            }
        }
        return out
    }

    readonly property string rendererId: AppViewModel.activeLogViewId || ""
    readonly property var activeLogEntry: {
        const list = enabledLogViews
        if (!list || list.length === 0) {
            return null
        }
        for (let i = 0; i < list.length; ++i) {
            if (list[i].rendererId === rendererId) {
                return list[i]
            }
        }
        return list[0]
    }
    readonly property bool hasActiveLogView: activeLogEntry !== null
    readonly property string activeRendererId: activeLogEntry ? String(activeLogEntry.rendererId || "") : ""
    readonly property string rendererName: activeLogEntry ? String(activeLogEntry.name || "") : ""
    readonly property string tagFilter: activeLogEntry ? String(activeLogEntry.tagFilter || "All") : "All"
    readonly property var availableTags: activeLogEntry ? (activeLogEntry.availableTags || ["All", "Tagged"]) : ["All", "Tagged"]
    readonly property bool rainbowColors: activeLogEntry ? Boolean(activeLogEntry.rainbowColors) : true
    readonly property bool showTag: activeLogEntry ? Boolean(activeLogEntry.showTag) : true
    readonly property bool follow: activeLogEntry ? Boolean(activeLogEntry.follow) : true

    // 仅当 Logs Panel 打开且存在当前选中的 LogView 时才绑定 C++ 虚拟列表模型，避免未打开或未切换到的视图触发 UI 渲染
    readonly property var logModel: (root.panelVisible && root.hasActiveLogView && root.activeRendererId.length > 0)
                                        ? AppViewModel.logModelFor(root.activeRendererId)
                                        : null
    readonly property int activeLogFirstIndex: logModel ? logModel.activeFirstIndex : -1
    readonly property int activeLogLastIndex: logModel ? logModel.activeLastIndex : -1
    readonly property int prevActiveLogFirstIndex: logModel ? logModel.prevActiveFirstIndex : -1
    property bool isDestroyed: false

    Component.onDestruction: isDestroyed = true

    visible: isDockedVisible

    TextMetrics {
        id: logCharMetrics
        font.family: Theme.monoFontFamily
        font.pixelSize: Theme.monoFontSizeTiny
        text: " "
    }

    function floatToWindow() {
        panel.floatToWindow()
    }

    function dockToSidebar() {
        panel.dockToSidebar()
    }

    function resolveLogTagColor(tagText) {
        const upper = (tagText || "").toUpperCase()
        if (upper === "ERROR" || upper === "FATAL" || upper === "ERR") {
            return Theme.statusError
        }
        if (upper === "WARN" || upper === "WARNING") {
            return Theme.statusWarn
        }
        if (upper === "DISPATCH") {
            return Theme.accent
        }
        if (upper === "INFO") {
            return Theme.statusInfo
        }
        if (upper === "DEBUG" || upper === "TRACE") {
            return Theme.textSecondary
        }
        return Theme.accent
    }

    // 最小滚动重新定位当前高亮日志行（Keep-in-View）：
    // 在停靠态与带底部 3 行状态栏的独立窗口态下均按真实可视区高度精确贴紧顶边或底边，避免遮挡
    function repositionActiveLog() {
        if (!root.panelVisible || !root.hasActiveLogView || !root.logModel ||
            root.logModel.count === 0 || activeLogFirstIndex < 0 || activeLogLastIndex < 0 ||
            logListView.height <= 0) {
            return
        }

        const movingUp = (prevActiveLogFirstIndex >= 0 &&
                          activeLogFirstIndex < prevActiveLogFirstIndex)
        const secondaryIdx = movingUp ? activeLogLastIndex : activeLogFirstIndex
        const primaryIdx = movingUp ? activeLogFirstIndex : activeLogLastIndex

        logListView.cancelFlick()
        logListView.forceLayout()
        if (secondaryIdx !== primaryIdx) {
            logListView.positionViewAtIndex(secondaryIdx, ListView.Contain)
        }
        logListView.positionViewAtIndex(primaryIdx, ListView.Contain)

        // 变高多行代理在首次实例化或滚动触发 refill 后会更新真实高度与 originY/contentHeight，
        // 迭代收口直至目标行与视口边界精确对齐（0 像素偏差）
        for (let pass = 0; pass < 6; ++pass) {
            logListView.forceLayout()

            const item = logListView.itemAtIndex(primaryIdx)
            if (!item) {
                return
            }

            const viewTop = logListView.contentY
            const viewBottom = viewTop + logListView.height
            const itemTop = item.y
            const itemBottom = item.y + item.height
            const minY = logListView.originY
            const maxY = Math.max(minY, logListView.originY + logListView.contentHeight - logListView.height)

            let targetY = viewTop
            if (itemBottom > viewBottom) {
                targetY = Math.max(minY, Math.min(maxY, itemBottom - logListView.height))
            } else if (itemTop < viewTop) {
                targetY = Math.max(minY, Math.min(maxY, itemTop))
            } else {
                break
            }

            if (Math.abs(targetY - viewTop) < 0.5) {
                break
            }
            logListView.contentY = targetY
        }
        logListView.forceLayout()
    }

    function applyLogFollowScroll() {
        if (root.isDestroyed || !root.follow) {
            return
        }
        repositionActiveLog()
    }

    function locateActiveLog() {
        if (!root.panelVisible || !root.hasActiveLogView || !root.logModel ||
            root.logModel.count === 0 || logListView.height <= 0) {
            return
        }

        let firstIdx = activeLogFirstIndex
        let lastIdx = activeLogLastIndex
        if (firstIdx < 0) {
            let fallbackIdx = root.logModel.findLastIndexAtOrBefore(AppViewModel.currentTsMs)
            if (fallbackIdx < 0) {
                fallbackIdx = 0
            }
            firstIdx = fallbackIdx
            lastIdx = fallbackIdx
        } else if (lastIdx < firstIdx) {
            lastIdx = firstIdx
        }

        logListView.cancelFlick()
        logListView.forceLayout()
        if (lastIdx !== firstIdx) {
            logListView.positionViewAtIndex(lastIdx, ListView.Center)
            logListView.forceLayout()
        }
        logListView.positionViewAtIndex(firstIdx, ListView.Center)

        for (let pass = 0; pass < 6; ++pass) {
            logListView.forceLayout()

            const firstItem = logListView.itemAtIndex(firstIdx)
            const lastItem = (lastIdx === firstIdx) ? firstItem : logListView.itemAtIndex(lastIdx)
            if (!firstItem && !lastItem) {
                break
            }

            const viewH = logListView.height
            const minY = logListView.originY
            const maxY = Math.max(minY, logListView.originY + logListView.contentHeight - viewH)

            let desiredY = logListView.contentY
            if (firstItem && lastItem) {
                const rangeTop = firstItem.y
                const rangeBottom = lastItem.y + lastItem.height
                const rangeHeight = rangeBottom - rangeTop
                desiredY = (rangeHeight <= viewH)
                               ? (rangeTop + (rangeHeight - viewH) * 0.5)
                               : rangeTop
            } else if (firstItem) {
                desiredY = firstItem.y
            } else {
                desiredY = lastItem.y + lastItem.height - viewH
            }

            const targetY = Math.max(minY, Math.min(maxY, desiredY))
            if (Math.abs(targetY - logListView.contentY) < 0.5) {
                break
            }
            logListView.contentY = targetY
        }
        logListView.forceLayout()
    }

    Connections {
        target: root.logModel
        ignoreUnknownSignals: true
        function onSynced(modelWasReset, activeChanged) {
            if (!root.panelVisible || !root.hasActiveLogView || !root.follow) {
                return
            }
            if (activeChanged || modelWasReset) {
                root.applyLogFollowScroll()
                if (modelWasReset) {
                    Qt.callLater(root.applyLogFollowScroll)
                }
            }
        }
    }

    Component.onCompleted: {
        if (root.panelVisible && root.hasActiveLogView && root.follow) {
            Qt.callLater(root.applyLogFollowScroll)
        }
    }
    onPanelVisibleChanged: {
        if (panelVisible && hasActiveLogView && follow) {
            Qt.callLater(root.applyLogFollowScroll)
        }
    }
    onActiveRendererIdChanged: {
        if (panelVisible && hasActiveLogView && follow) {
            Qt.callLater(root.applyLogFollowScroll)
        }
    }
    onShowTagChanged: {
        if (root.follow) {
            Qt.callLater(root.applyLogFollowScroll)
        } else if (activeLogFirstIndex >= 0) {
            Qt.callLater(root.repositionActiveLog)
        }
    }
    onFollowChanged: {
        if (follow) {
            Qt.callLater(root.applyLogFollowScroll)
        }
    }

    Rectangle {
        visible: root.showTopDivider && root.isDockedVisible
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 1
        color: Theme.borderSubtle
    }

    AppPanel {
        id: panel
        objectName: "logPanel"
        panelVisible: root.panelVisible
        anchors.top: parent.top
        anchors.topMargin: (root.showTopDivider && root.isDockedVisible) ? 1 : 0
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        title: I18n.tr("panel.logs")
        windowTitle: I18n.tr("panel.logs")
        detachedDefaultWidth: root.defaultDetachedWidth
        detachedDefaultHeight: 520
        uiDebugActive: root.uiDebugActive
        uiDebugShowLabels: root.uiDebugShowLabels
        statusBarDefaultHint: I18n.tr("logs.default_hint")
        reorderable: root.reorderable
        canMoveUp: root.canMoveUp
        canMoveDown: root.canMoveDown
        onDetachRequested: {
            if (root.popupController) {
                root.popupController.closePopup()
            }
            root.detachRequested()
        }
        onDetachedChanged: {
            if (root.panelVisible && root.hasActiveLogView && root.follow) {
                Qt.callLater(root.applyLogFollowScroll)
            }
        }
        onDocked: root.docked()
        onCloseRequested: root.closeRequested()
        onMoveUpRequested: root.moveUpRequested()
        onMoveDownRequested: root.moveDownRequested()

        // 标题栏下方第一行：仅放置用于切换已勾选 LogView 渲染器的下拉列表
        Item {
            id: logViewSelectorBar
            objectName: "logViewSelectorBar"
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.topMargin: Theme.spacingXs
            anchors.leftMargin: Theme.spacingXs
            anchors.rightMargin: Theme.spacingXs
            height: Theme.controlHeight

            AppDropdown {
                id: logViewSelectorDrop
                objectName: "logViewSelectorDropdown"
                anchors.fill: parent
                enabledState: root.enabledLogViews.length > 0
                currentValue: root.hasActiveLogView ? root.activeRendererId : ""
                displayTextOverride: root.hasActiveLogView ? root.rendererName : I18n.tr("common.none")
                externalPopup: true
                expanded: root.popupController
                              ? root.popupController.isPopupActive("logs_view_selector")
                              : false
                onToggleRequested: {
                    if (!root.popupController || root.enabledLogViews.length === 0) {
                        return
                    }
                    let items = []
                    const list = root.enabledLogViews
                    for (let i = 0; i < list.length; ++i) {
                        const entry = list[i]
                        items.push({
                            id: entry.rendererId,
                            label: entry.name,
                            checked: entry.rendererId === root.activeRendererId
                        })
                    }
                    root.popupController.openPopup(
                        "logs_view_selector",
                        logViewSelectorDrop,
                        items,
                        function(val) {
                            AppViewModel.setActiveLogViewId(val)
                        },
                        false,
                        Math.max(120, logViewSelectorDrop.width)
                    )
                }
            }
        }

        Rectangle {
            id: logSelectorDivider
            anchors.top: logViewSelectorBar.bottom
            anchors.topMargin: Theme.spacingXs
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.borderSubtle
        }

        // 就近工具栏（自适应折行，仅在存在选中 LogView 时显示）
        Flow {
            id: logToolbar
            objectName: "logToolbar"
            visible: root.hasActiveLogView
            anchors.top: logSelectorDivider.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.topMargin: Theme.spacingXs
            anchors.leftMargin: Theme.spacingXs
            anchors.rightMargin: Theme.spacingXs
            spacing: 4

            AppDropdown {
                id: logTagFilterDrop
                objectName: "logTagFilterDropdown"
                implicitWidth: 74
                currentValue: root.tagFilter
                displayTextOverride: I18n.logTagFilterLabel(root.tagFilter)
                tooltipText: TooltipBus.text("logs.tag_filter_dropdown")
                statusHint: TooltipBus.text("logs.tag_filter_dropdown")
                externalPopup: true
                expanded: root.popupController
                              ? root.popupController.isPopupActive("logs_tag_" + root.activeRendererId)
                              : false
                onToggleRequested: {
                    if (!root.popupController || root.activeRendererId.length === 0) {
                        return
                    }
                    const rid = root.activeRendererId
                    let tagItems = []
                    const srcTags = root.availableTags || []
                    for (let i = 0; i < srcTags.length; ++i) {
                        const t = srcTags[i]
                        tagItems.push({
                            id: t,
                            label: I18n.logTagFilterLabel(t),
                            checked: t === root.tagFilter
                        })
                    }
                    root.popupController.openPopup(
                        "logs_tag_" + rid,
                        logTagFilterDrop,
                        tagItems,
                        function(val) {
                            AppViewModel.setRendererTagFilter(rid, val)
                        },
                        false,
                        Math.max(96, logTagFilterDrop.width)
                    )
                }
            }

            AppButton {
                id: logLocateBtn
                objectName: "logLocateButton"
                iconSource: ":/ui_icons/locate.png"
                iconSize: 15
                borderless: true
                implicitWidth: Theme.controlHeight
                enabledState: !root.follow
                tooltipText: TooltipBus.text("logs.locate_button")
                statusHint: TooltipBus.text("status.log_locate_button")
                onClicked: root.locateActiveLog()
            }

            AppToggle {
                id: logFollowToggle
                objectName: "logFollowToggle"
                label: I18n.tr("logs.follow")
                checked: root.follow
                tooltipText: TooltipBus.text("logs.follow_toggle")
                statusHint: TooltipBus.text("status.log_follow_toggle")
                onToggled: function(nextVal) {
                    if (root.activeRendererId.length > 0) {
                        AppViewModel.setRendererFollow(root.activeRendererId, nextVal)
                    }
                }
            }

            AppToggle {
                id: logShowTagToggle
                objectName: "logShowTagToggle"
                label: I18n.tr("logs.show_tag")
                checked: root.showTag
                tooltipText: TooltipBus.text("logs.show_tag_toggle")
                statusHint: TooltipBus.text("logs.show_tag_toggle")
                onToggled: function(nextVal) {
                    if (root.activeRendererId.length > 0) {
                        AppViewModel.setRendererShowTag(root.activeRendererId, nextVal)
                    }
                }
            }

            AppToggle {
                id: logRainbowColorsToggle
                objectName: "logRainbowColorsToggle"
                label: I18n.tr("logs.rainbow")
                checked: root.rainbowColors
                tooltipText: TooltipBus.text("logs.rainbow_toggle")
                statusHint: TooltipBus.text("logs.rainbow_toggle")
                onToggled: function(nextVal) {
                    if (root.activeRendererId.length > 0) {
                        AppViewModel.setRendererRainbowColors(root.activeRendererId, nextVal)
                    }
                }
            }
        }

        Rectangle {
            id: logToolbarDivider
            visible: root.hasActiveLogView
            anchors.top: logToolbar.bottom
            anchors.topMargin: Theme.spacingXs
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.borderSubtle
        }

        ListView {
            id: logListView
            objectName: "logListView"
            visible: root.hasActiveLogView
            anchors.top: logToolbarDivider.bottom
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: Theme.spacingXs
            anchors.rightMargin: Theme.spacingXs + 6
            clip: true
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            interactive: !root.follow
            model: (root.panelVisible && root.hasActiveLogView) ? root.logModel : null

            onHeightChanged: {
                if (root.panelVisible && root.hasActiveLogView && root.follow) {
                    Qt.callLater(root.applyLogFollowScroll)
                }
            }

            delegate: Rectangle {
                id: logRowRect
                objectName: "logRowItem"
                required property double tsMs
                required property string tag
                required property string content
                required property bool isCurrent

                readonly property bool useRainbowColors: root.rainbowColors && tag.length > 0
                readonly property bool showTagPill: root.showTag && tag.length > 0
                readonly property color neutralTextColor: isCurrent ? Theme.textPrimary : Theme.textSecondary
                readonly property color effectiveAccentColor: useRainbowColors
                                                                  ? root.resolveLogTagColor(tag)
                                                                  : neutralTextColor
                readonly property bool isHovered: logRowMouse.containsMouse
                readonly property int indentSpaces: showTagPill
                                                        ? Math.max(1, Math.ceil((logTagPill.width + 6) / Math.max(1, logCharMetrics.advanceWidth)))
                                                        : 0
                readonly property string displayLogText: showTagPill
                                                             ? (" ".repeat(indentSpaces) + content)
                                                             : content

                width: logListView.width
                height: Math.max(
                    showTagPill ? (logTagPill.height + 4) : 0,
                    logRowText.implicitHeight + 4
                )
                radius: Theme.radiusSm
                color: {
                    if (isCurrent) {
                        return isHovered ? Theme.accentSoftHover : Theme.accentSoft
                    }
                    return isHovered ? Theme.bgHover : "transparent"
                }

                MouseArea {
                    id: logRowMouse
                    objectName: "logRowMouseArea"
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onContainsMouseChanged: {
                        TooltipBus.handleHover(
                            logRowRect,
                            containsMouse,
                            logRowRect.content,
                            {
                                interactive: true,
                                monospace: true,
                                maxWidth: 520,
                                maxHeight: 280
                            }
                        )
                        TooltipBus.setStatusHint(logRowRect, containsMouse, TooltipBus.text("status.log_row"))
                    }
                    onClicked: {
                        AppViewModel.copyToClipboard(logRowRect.content)
                        TooltipBus.showNotice(logRowRect, I18n.tr("common.copied"), ":/ui_icons/copy.png", 1200)
                    }
                }

                Component.onDestruction: {
                    TooltipBus.hideFor(logRowRect)
                    TooltipBus.clearStatusHintFor(logRowRect)
                }

                Rectangle {
                    id: logTagPill
                    objectName: "logTagPill"
                    z: 2
                    visible: logRowRect.showTagPill
                    anchors.left: parent.left
                    anchors.leftMargin: 5
                    anchors.top: parent.top
                    anchors.topMargin: 2
                    width: Math.min(logTagPillText.implicitWidth + 10,
                                    Math.max(40, logRowRect.width - 16))
                    height: Math.max(14, logTagPillText.implicitHeight + 2)
                    radius: height * 0.5
                    color: Qt.rgba(
                        logRowRect.effectiveAccentColor.r,
                        logRowRect.effectiveAccentColor.g,
                        logRowRect.effectiveAccentColor.b,
                        logRowRect.useRainbowColors
                            ? (Theme.isLight ? 0.16 : 0.22)
                            : (Theme.isLight ? 0.10 : 0.14)
                    )
                    border.width: 1
                    border.color: Qt.rgba(
                        logRowRect.effectiveAccentColor.r,
                        logRowRect.effectiveAccentColor.g,
                        logRowRect.effectiveAccentColor.b,
                        logRowRect.useRainbowColors
                            ? (Theme.isLight ? 0.55 : 0.65)
                            : 0.35
                    )

                    Text {
                        id: logTagPillText
                        objectName: "logTagPillText"
                        anchors.centerIn: parent
                        width: Math.min(implicitWidth, parent.width - 10)
                        elide: Text.ElideRight
                        text: logRowRect.tag
                        font.family: Theme.monoFontFamily
                        font.pixelSize: Theme.monoFontSizeMicro
                        font.weight: Font.DemiBold
                        color: logRowRect.effectiveAccentColor
                    }
                }

                Text {
                    id: logRowText
                    objectName: "logRowText"
                    readonly property string plainLogText: logRowRect.content
                    anchors.left: parent.left
                    anchors.leftMargin: 5
                    anchors.right: parent.right
                    anchors.rightMargin: 3
                    anchors.top: parent.top
                    anchors.topMargin: 2
                    wrapMode: Text.WrapAnywhere
                    maximumLineCount: 10
                    elide: Text.ElideRight
                    font.family: Theme.monoFontFamily
                    font.pixelSize: Theme.monoFontSizeTiny
                    color: logRowRect.useRainbowColors
                               ? logRowRect.effectiveAccentColor
                               : logRowRect.neutralTextColor
                    textFormat: Text.PlainText
                    text: logRowRect.displayLogText
                }
            }
        }

        // 下拉列表为空时的空态提示
        Text {
            id: logEmptyStateText
            objectName: "logEmptyStateText"
            visible: !root.hasActiveLogView
            anchors.top: logSelectorDivider.bottom
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: Theme.spacingLg
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.WordWrap
            lineHeight: 1.4
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
            color: Theme.textMuted
            text: I18n.tr("logs.empty_no_renderer")
        }

        MouseArea {
            id: logFollowScrollLock
            objectName: "logFollowScrollLock"
            anchors.fill: logListView
            enabled: root.hasActiveLogView && root.follow
            acceptedButtons: Qt.NoButton
            onWheel: function(wheel) {
                wheel.accepted = true
            }
        }

        Rectangle {
            visible: root.hasActiveLogView && logListView.contentHeight > logListView.height
            anchors.top: logListView.top
            anchors.bottom: logListView.bottom
            anchors.right: parent.right
            anchors.rightMargin: 2
            width: 3
            radius: 1
            color: Theme.bgBase

            Rectangle {
                width: parent.width
                radius: 1
                color: Theme.borderStrong
                y: Math.max(0, Math.min(parent.height - height,
                    logListView.visibleArea.yPosition * parent.height))
                height: Math.max(16, logListView.visibleArea.heightRatio * parent.height)
            }
        }
    }
}
