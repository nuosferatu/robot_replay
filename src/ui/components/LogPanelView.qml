import QtQuick
import RobotReplay
import RobotReplay.App 1.0

// 可多实例化的统一日志视图面板（支持任意多个 LogView 渲染器独立停靠等分或弹出为独立窗口）：
// - 每个实例绑定独立 C++ 虚拟列表模型（LogListModel），尾插增量追加不打断滚动位置，支持最小滚动高亮跟踪、过滤标签与独立窗口状态栏；
// - 独立窗口标题遵循 "Logs - <LogView名称>"，内部第一行最右侧固定对齐 inside 回归停靠按钮。
Item {
    id: root

    property string rendererId: ""
    property string rendererName: "Logs"
    property bool panelEnabled: false
    property string tagFilter: "All"
    property var availableTags: ["All", "Tagged"]
    property bool rainbowColors: true
    property bool showTag: true
    property bool follow: true
    property bool isPrimaryLogPanel: false
    property bool showTopDivider: false
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true
    property int defaultDetachedWidth: 420
    property var popupController: null

    property alias detached: panel.detached
    property alias statusBarVisible: panel.statusBarVisible
    readonly property bool isDockedVisible: panel.isDockedVisible
    readonly property alias detachedWindowItem: panel.detachedWindowItem
    readonly property alias panelItem: panel
    readonly property alias toolbarItem: logToolbar
    readonly property alias tagFilterDropItem: logTagFilterDrop
    readonly property alias locateButtonItem: logLocateBtn
    readonly property alias listViewItem: logListView
    readonly property string windowTitle: panel.windowTitle

    signal docked()

    // 独立 C++ 虚拟日志列表模型（直接按行号零拷贝读取 TimelineStore，切换焦点/弹出/缩放均不丢失滚动位置）
    readonly property var logModel: root.rendererId.length > 0 ? AppViewModel.logModelFor(root.rendererId) : null
    readonly property int activeLogFirstIndex: logModel ? logModel.activeFirstIndex : -1
    readonly property int activeLogLastIndex: logModel ? logModel.activeLastIndex : -1
    readonly property int prevActiveLogFirstIndex: logModel ? logModel.prevActiveFirstIndex : -1
    property bool isDestroyed: false

    Component.onDestruction: isDestroyed = true

    visible: isDockedVisible

    TextMetrics {
        id: logCharMetrics
        font.family: Theme.monoFontFamily
        font.pixelSize: 10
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
        if (!root.panelEnabled || !root.logModel ||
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
        if (!root.panelEnabled || !root.logModel || root.logModel.count === 0 ||
            logListView.height <= 0) {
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

        // positionViewAtIndex 在首次实例化变高多行代理时会基于估算平均行高计算 contentY，
        // 后续 forceLayout 展开真实行高后会导致 contentY 滞后数像素；
        // 按实测 item.y / item.height 与 originY / contentHeight 迭代收口至精确对齐。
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
            if (!root.panelEnabled || !root.follow) {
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
        if (root.panelEnabled && root.follow) {
            Qt.callLater(root.applyLogFollowScroll)
        }
    }
    onPanelEnabledChanged: {
        if (panelEnabled && follow) {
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
        objectName: root.isPrimaryLogPanel ? "logPanel" : ("logPanel_" + root.rendererId)
        panelVisible: root.panelEnabled
        anchors.top: parent.top
        anchors.topMargin: (root.showTopDivider && root.isDockedVisible) ? 1 : 0
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        title: I18n.tr("panel.logs_prefix") + root.rendererName
        windowTitle: I18n.tr("panel.logs_prefix") + root.rendererName
        detachedDefaultWidth: root.defaultDetachedWidth
        detachedDefaultHeight: 520
        uiDebugActive: root.uiDebugActive
        uiDebugShowLabels: root.uiDebugShowLabels
        onHeaderContextMenuRequested: function(anchorItem, localX, localY) {
            if (!root.popupController) {
                return
            }
            root.popupController.openContextMenu(
                "panel_header_log_" + root.rendererId,
                anchorItem,
                localX,
                localY,
                [
                    { id: "float", label: I18n.tr("common.float_window") },
                    { type: "separator" },
                    { id: "close", label: I18n.tr("common.close") }
                ],
                function(actionId) {
                    if (actionId === "float") {
                        panel.floatToWindow()
                    } else if (actionId === "close") {
                        panel.closeRequested()
                    }
                },
                140
            )
        }
        onDetachRequested: {
            if (root.popupController) {
                root.popupController.closePopup()
            }
        }
        onDetachedChanged: {
            if (root.follow) {
                Qt.callLater(root.applyLogFollowScroll)
            }
        }
        onDocked: root.docked()
        onStatusBarVisibleChanged: {
            if (root.follow) {
                Qt.callLater(root.applyLogFollowScroll)
            }
        }
        onCloseRequested: AppViewModel.setRendererEnabled(root.rendererId, false)

        // 首行就近工具栏（自适应折行）
        Flow {
            id: logToolbar
            objectName: "logToolbar"
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.topMargin: Theme.spacingXs
            anchors.leftMargin: Theme.spacingXs
            anchors.rightMargin: Theme.spacingXs
            spacing: 3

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
                              ? root.popupController.isPopupActive("logs_tag_" + root.rendererId)
                              : false
                onToggleRequested: {
                    if (!root.popupController || root.rendererId.length === 0) {
                        return
                    }
                    const rid = root.rendererId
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
                implicitWidth: 66
                label: I18n.tr("logs.follow")
                checked: root.follow
                tooltipText: TooltipBus.text("logs.follow_toggle")
                statusHint: TooltipBus.text("status.log_follow_toggle")
                onToggled: function(nextVal) {
                    AppViewModel.setRendererFollow(root.rendererId, nextVal)
                }
            }

            AppToggle {
                id: logShowTagToggle
                objectName: "logShowTagToggle"
                implicitWidth: 82
                label: I18n.tr("logs.show_tag")
                checked: root.showTag
                tooltipText: TooltipBus.text("logs.show_tag_toggle")
                statusHint: TooltipBus.text("logs.show_tag_toggle")
                onToggled: function(nextVal) {
                    AppViewModel.setRendererShowTag(root.rendererId, nextVal)
                }
            }

            AppToggle {
                id: logRainbowColorsToggle
                objectName: "logRainbowColorsToggle"
                implicitWidth: 78
                label: I18n.tr("logs.rainbow")
                checked: root.rainbowColors
                tooltipText: TooltipBus.text("logs.rainbow_toggle")
                statusHint: TooltipBus.text("logs.rainbow_toggle")
                onToggled: function(nextVal) {
                    AppViewModel.setRendererRainbowColors(root.rendererId, nextVal)
                }
            }
        }

        Rectangle {
            id: logToolbarDivider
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
            model: root.logModel

            onHeightChanged: {
                if (root.follow) {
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
                        font.pixelSize: 9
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
                    font.pixelSize: 10
                    color: logRowRect.useRainbowColors
                               ? logRowRect.effectiveAccentColor
                               : logRowRect.neutralTextColor
                    textFormat: Text.PlainText
                    text: logRowRect.displayLogText
                }
            }
        }

        MouseArea {
            id: logFollowScrollLock
            objectName: "logFollowScrollLock"
            anchors.fill: logListView
            enabled: root.follow
            acceptedButtons: Qt.NoButton
            onWheel: function(wheel) {
                wheel.accepted = true
            }
        }

        Rectangle {
            visible: logListView.contentHeight > logListView.height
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
