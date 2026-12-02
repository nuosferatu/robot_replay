import QtQuick

// 工业风独立窗口顶层 Tooltip 与瞬时反馈气泡渲染层：
// - 每个 Window 各挂载一份，仅渲染归属本窗口的提示气泡；
// - 普通气泡与瞬时反馈气泡（如带勾选图标的 "Copied"）严格点击穿透；
// - 交互式长文本气泡（如超长日志完整内容）面积更大且内置可滚动 Flickable，移入气泡后可自由滚轮阅读。
Item {
    id: overlayRoot
    objectName: "appTooltipLayer"

    // 仅在交互式可滚动气泡可见时允许气泡本体接收滚轮/悬浮事件，其余空白区域、普通气泡与瞬时反馈完全穿透
    enabled: shouldShow && TooltipBus.activeInteractive
    z: 990

    readonly property bool shouldShow: TooltipBus.tooltipVisible &&
                                       TooltipBus.activeTarget !== null &&
                                       TooltipBus.activeTarget !== undefined &&
                                       TooltipBus.activeRoot === TooltipBus.resolveRootContainer(overlayRoot) &&
                                       TooltipBus.activeText.length > 0

    property real anchorX: 0
    property real anchorY: 0
    property real anchorW: 0
    property real anchorH: 0

    function syncPosition() {
        if (!shouldShow || !TooltipBus.activeTarget) {
            return
        }
        const pt = TooltipBus.activeTarget.mapToItem(overlayRoot, 0, 0)
        anchorX = pt.x
        anchorY = pt.y
        anchorW = TooltipBus.activeTarget.width || 0
        anchorH = TooltipBus.activeTarget.height || 0
        if (tipScrollView) {
            tipScrollView.contentY = 0
        }
    }

    onShouldShowChanged: {
        if (shouldShow) {
            syncPosition()
        }
    }

    Connections {
        target: TooltipBus
        function onActiveTargetChanged() {
            overlayRoot.syncPosition()
        }
        function onActiveTextChanged() {
            overlayRoot.syncPosition()
        }
        function onActiveNoticeChanged() {
            overlayRoot.syncPosition()
        }
    }

    Rectangle {
        id: tipBox
        objectName: "appTooltipBox"
        visible: overlayRoot.shouldShow
        readonly property bool isInteractive: TooltipBus.activeInteractive
        readonly property bool isNotice: TooltipBus.activeNotice
        readonly property bool hasIcon: TooltipBus.activeIconSource.length > 0
        readonly property int iconBlockWidth: hasIcon ? 16 : 0
        readonly property int maxTipWidth: Math.min(
            TooltipBus.activeMaxWidth,
            Math.max(140, overlayRoot.width - 16)
        )
        readonly property int maxTipHeight: Math.min(
            TooltipBus.activeMaxHeight,
            Math.max(40, overlayRoot.height - 24)
        )
        readonly property int pad: isNotice ? 6 : 7
        readonly property int scrollbarReserve: isInteractive ? 8 : 0
        readonly property bool isSingleLine: !isInteractive &&
                                             TooltipBus.activeText.indexOf("\n") < 0 &&
                                             Math.ceil(tipMeasure.implicitWidth) <= (maxTipWidth - pad * 2)
        // Qt Quick 多行文本在 lineHeight > 1.0 时会在末行底部附加额外行距，扣除末行尾距以保证四边视觉留白严格等宽
        readonly property int multilineTrailingLead: isSingleLine ? 0 : Math.round(tipMeasure.implicitHeight * 0.25)

        width: isNotice
                   ? Math.min(maxTipWidth, Math.ceil(noticeRow.implicitWidth) + pad * 2)
                   : Math.min(maxTipWidth, Math.ceil(tipMeasure.implicitWidth) + pad * 2 + scrollbarReserve)
        height: isNotice
                    ? Math.ceil(noticeRow.implicitHeight) + pad * 2
                    : Math.min(
                          maxTipHeight,
                          Math.max(16, Math.ceil(tipLabel.implicitHeight) - multilineTrailingLead) + pad * 2
                      )
        radius: 6
        color: Theme.bgElevated
        border.width: 1
        border.color: isNotice ? Theme.borderAccent : Theme.borderStrong

        // 布局策略：
        // - 瞬时反馈气泡（如 "Copied"）：优先贴在目标正上方居中，若上方空间不足则贴在正下方居中；
        // - 交互式长日志气泡：优先贴紧目标左侧，便于完整展示且不遮挡后续日志行；
        // - 普通气泡：优先目标正下方，空间不足时自动翻至正上方。
        readonly property real gapPx: isNotice ? 4 : (isInteractive ? 2 : 6)
        readonly property real preferredBelowY: overlayRoot.anchorY + overlayRoot.anchorH + gapPx
        readonly property real preferredAboveY: overlayRoot.anchorY - height - gapPx
        readonly property bool canPlaceLeft: isInteractive && !isNotice && (overlayRoot.anchorX - width - 4 >= 6)

        x: {
            if (isNotice) {
                const centered = overlayRoot.anchorX + (overlayRoot.anchorW - width) * 0.5
                return Math.max(6, Math.min(overlayRoot.width - width - 6, centered))
            }
            if (canPlaceLeft) {
                return overlayRoot.anchorX - width - 4
            }
            return Math.max(6, Math.min(overlayRoot.width - width - 6, overlayRoot.anchorX))
        }
        y: {
            if (isNotice) {
                if (preferredAboveY >= 6) {
                    return preferredAboveY
                }
                return Math.max(6, Math.min(overlayRoot.height - height - 6, preferredBelowY))
            }
            if (canPlaceLeft) {
                return Math.max(6, Math.min(overlayRoot.height - height - 6, overlayRoot.anchorY))
            }
            if (preferredBelowY + height <= overlayRoot.height - 6) {
                return preferredBelowY
            }
            return Math.max(6, Math.min(overlayRoot.height - height - 6, preferredAboveY))
        }

        // 仅在交互式可滚动模式下启用气泡悬浮保持，防止移入气泡滚动时消失
        HoverHandler {
            enabled: tipBox.visible && tipBox.isInteractive
            onHoveredChanged: TooltipBus.setTooltipHovered(hovered)
        }

        Text {
            id: tipMeasure
            visible: false
            text: TooltipBus.activeText
            font.family: TooltipBus.activeMonospace ? Theme.monoFontFamily : Theme.fontFamily
            font.pixelSize: TooltipBus.activeMonospace ? Theme.monoFontSizeXs : Theme.fontSizeXs
        }

        // 瞬时反馈内容行（左侧图标 + 文字，如 "Copied"）
        Row {
            id: noticeRow
            visible: tipBox.isNotice
            anchors.centerIn: parent
            spacing: Theme.spacingXs

            AppIcon {
                id: noticeIcon
                objectName: "appTooltipNoticeIcon"
                visible: tipBox.hasIcon
                anchors.verticalCenter: parent.verticalCenter
                width: 12
                height: 12
                source: TooltipBus.activeIconSource
                color: Theme.iconDefault
            }

            Text {
                id: noticeLabel
                objectName: "appTooltipNoticeText"
                anchors.verticalCenter: parent.verticalCenter
                text: TooltipBus.activeText
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                font.weight: Font.Medium
                color: Theme.textPrimary
            }
        }

        // 普通 / 交互式长文本内容区（带可滚动 Flickable，四边内边距严格等宽）
        Flickable {
            id: tipScrollView
            objectName: "appTooltipScrollView"
            visible: !tipBox.isNotice
            anchors.fill: parent
            anchors.leftMargin: tipBox.pad
            anchors.rightMargin: tipBox.pad + tipBox.scrollbarReserve
            anchors.topMargin: tipBox.pad
            anchors.bottomMargin: tipBox.pad
            contentWidth: width
            contentHeight: Math.max(0, Math.ceil(tipLabel.implicitHeight) - tipBox.multilineTrailingLead)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: tipBox.isInteractive && (contentHeight > height)

            Text {
                id: tipLabel
                objectName: "appTooltipText"
                width: tipScrollView.width
                wrapMode: TooltipBus.activeMonospace ? Text.WrapAnywhere : Text.Wrap
                lineHeight: tipBox.isSingleLine ? 1.0 : 1.25
                text: TooltipBus.activeText
                font.family: TooltipBus.activeMonospace ? Theme.monoFontFamily : Theme.fontFamily
                font.pixelSize: TooltipBus.activeMonospace ? Theme.monoFontSizeXs : Theme.fontSizeXs
                color: Theme.textPrimary
            }
        }

        // 交互式可滚动气泡溢出时的右侧细滚动指示条
        Rectangle {
            visible: !tipBox.isNotice && tipBox.isInteractive && tipScrollView.contentHeight > tipScrollView.height
            anchors.top: tipScrollView.top
            anchors.bottom: tipScrollView.bottom
            anchors.right: parent.right
            anchors.rightMargin: 3
            width: 3
            radius: 1
            color: Theme.bgBase

            Rectangle {
                width: parent.width
                radius: 1
                color: Theme.borderStrong
                y: Math.max(0, Math.min(parent.height - height,
                    tipScrollView.visibleArea.yPosition * parent.height))
                height: Math.max(16, tipScrollView.visibleArea.heightRatio * parent.height)
            }
        }
    }
}
