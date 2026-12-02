import QtQuick

// 紧凑工业风纯下拉选择控件：原生支持单选（multiSelect: false）和复选（multiSelect: true）。
// - 单选：点击选项后立即收起列表并触发 optionSelected(value)；
// - 复选：点击选项切换勾选标记并触发 optionToggled(value)，保持展开便于连续多选。
Item {
    id: root

    property var options: []
    property string currentValue: ""
    property string displayTextOverride: ""
    property string currentBadge: ""
    property string currentSwatchColor: ""
    property var currentSwatchGradient: []
    property var selectedValues: []
    property bool multiSelect: false
    property string emptyPlaceholder: I18n.tr("common.none")
    property bool expanded: false
    property bool boldText: false
    property bool monospace: false
    property bool enabledState: true
    property bool openUpward: false
    property int maxPopupHeight: 0
    // 若置于窄高度顶栏中，设为 true 并由顶层覆盖层托管弹出面板，避免越界被拦截
    property bool externalPopup: false
    property string tooltipText: ""
    property string statusHint: ""
    // 当未显式设置功能性 tooltipText 时，若当前选中值文本因宽度不足被省略，悬浮自动展开完整内容
    property bool showValueTooltipWhenTruncated: true

    signal optionSelected(string value)
    signal optionToggled(string value)
    signal toggleRequested()

    implicitWidth: Theme.dropdownMinWidth
    implicitHeight: Theme.controlHeight
    z: expanded ? 100 : 1

    onEnabledStateChanged: {
        if (!enabledState && expanded) {
            expanded = false
        }
    }

    function isOptionChecked(value) {
        if (multiSelect) {
            return selectedValues.indexOf(value) >= 0
        }
        return value === currentValue
    }

    function displayText() {
        if (!multiSelect) {
            return displayTextOverride.length > 0 ? displayTextOverride : currentValue
        }
        if (selectedValues.length === 0) {
            return emptyPlaceholder
        }
        if (selectedValues.length === 1) {
            return selectedValues[0]
        }
        return I18n.trFmt("common.n_selected", [selectedValues.length])
    }

    Rectangle {
        id: triggerBox
        anchors.fill: parent
        radius: Theme.radiusSm
        color: !root.enabledState
                   ? Theme.bgSurface
                   : ((triggerMouse.containsMouse || root.expanded) ? Theme.bgHover : Theme.bgElevated)
        border.width: 1
        border.color: (root.enabledState && root.expanded) ? Theme.borderAccent : Theme.borderSubtle

        // 可选当前项类型标签（灰色小圆角矩形，位于触发框左侧）
        Rectangle {
            id: triggerBadgePill
            visible: !root.multiSelect && root.currentBadge.length > 0 && root.currentValue !== "None"
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingXs
            anchors.verticalCenter: parent.verticalCenter
            width: visible ? (triggerBadgeText.implicitWidth + Theme.spacingXs * 2) : 0
            height: Theme.badgeHeight
            radius: 3
            color: Theme.isLight ? "#D2D7E0" : "#3A3F49"
            border.width: 1
            border.color: Theme.borderSubtle

            Text {
                id: triggerBadgeText
                anchors.centerIn: parent
                text: root.currentBadge
                font.family: Theme.fontFamily
                font.pixelSize: Theme.badgeFontSize
                font.weight: Font.Medium
                color: root.enabledState ? Theme.textSecondary : Theme.textMuted
            }
        }

        // 可选当前项颜色小方块 / 渐变色带（位于触发框左侧）
        Rectangle {
            id: triggerSwatchBox
            readonly property bool hasSwatch: !root.multiSelect &&
                                              (root.currentSwatchColor.length > 0 ||
                                               (root.currentSwatchGradient && root.currentSwatchGradient.length >= 2))
            visible: hasSwatch
            anchors.left: triggerBadgePill.visible ? triggerBadgePill.right : parent.left
            anchors.leftMargin: triggerBadgePill.visible ? Theme.spacingXs : Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            width: visible ? ((root.currentSwatchGradient && root.currentSwatchGradient.length >= 2) ? (Theme.isComfortable ? 28 : 24) : (Theme.isComfortable ? 16 : 13)) : 0
            height: Theme.isComfortable ? 16 : 13
            radius: 2
            color: root.currentSwatchColor.length > 0 ? root.currentSwatchColor : "transparent"
            border.width: 1
            border.color: Theme.borderStrong

            Rectangle {
                visible: root.currentSwatchGradient && root.currentSwatchGradient.length >= 2
                anchors.fill: parent
                anchors.margins: 1
                radius: 1
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop {
                        position: 0.0
                        color: (root.currentSwatchGradient && root.currentSwatchGradient.length > 0)
                                   ? root.currentSwatchGradient[0] : "transparent"
                    }
                    GradientStop {
                        position: 0.33
                        color: (root.currentSwatchGradient && root.currentSwatchGradient.length > 1)
                                   ? root.currentSwatchGradient[1] : "transparent"
                    }
                    GradientStop {
                        position: 0.67
                        color: (root.currentSwatchGradient && root.currentSwatchGradient.length > 2)
                                   ? root.currentSwatchGradient[2] : "transparent"
                    }
                    GradientStop {
                        position: 1.0
                        color: (root.currentSwatchGradient && root.currentSwatchGradient.length > 3)
                                   ? root.currentSwatchGradient[3]
                                   : ((root.currentSwatchGradient && root.currentSwatchGradient.length > 0)
                                          ? root.currentSwatchGradient[root.currentSwatchGradient.length - 1]
                                          : "transparent")
                    }
                }
            }
        }

        Text {
            id: valueLabel
            anchors.left: triggerSwatchBox.visible
                              ? triggerSwatchBox.right
                              : (triggerBadgePill.visible ? triggerBadgePill.right : parent.left)
            anchors.leftMargin: (triggerSwatchBox.visible || triggerBadgePill.visible) ? Theme.spacingXs : Theme.spacingSm
            anchors.right: arrowIcon.left
            anchors.rightMargin: Theme.spacingXs
            anchors.verticalCenter: parent.verticalCenter
            elide: Text.ElideRight
            text: root.displayText()
            font.family: root.monospace ? Theme.monoFontFamily : Theme.fontFamily
            font.pixelSize: root.monospace ? Theme.monoFontSizeSm : Theme.fontSizeSm
            font.weight: root.boldText ? Font.Bold : Font.Normal
            color: root.enabledState ? Theme.textPrimary : Theme.textMuted
        }

        AppIcon {
            id: arrowIcon
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            width: 11
            height: 11
            source: (root.enabledState && root.expanded)
                        ? ":/ui_icons/dropdown_on.png"
                        : ":/ui_icons/dropdown_off.png"
            color: root.enabledState ? Theme.iconDefault : Theme.iconDisabled
            overlayColor: {
                if (!root.enabledState) {
                    return "transparent"
                }
                if (triggerMouse.pressed) {
                    return Theme.iconPressedOverlay
                }
                if (triggerMouse.containsMouse) {
                    return Theme.iconHoverOverlay
                }
                return "transparent"
            }
        }

        MouseArea {
            id: triggerMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: root.enabledState ? Qt.PointingHandCursor : Qt.ArrowCursor

            function resolvedTooltip() {
                if (root.tooltipText.length > 0) {
                    return root.tooltipText
                }
                if (root.showValueTooltipWhenTruncated && valueLabel.truncated) {
                    if (!root.multiSelect && root.currentBadge.length > 0 && root.currentValue !== "None") {
                        return "[" + root.currentBadge + "] " + root.displayText()
                    }
                    return root.displayText()
                }
                return ""
            }

            onContainsMouseChanged: {
                TooltipBus.handleHover(root, containsMouse && !root.expanded, resolvedTooltip(),
                                       { monospace: root.tooltipText.length === 0 && root.monospace })
                TooltipBus.setStatusHint(root, containsMouse, root.statusHint)
            }
            onPressed: TooltipBus.hideAll()
            onClicked: {
                if (!root.enabledState) {
                    return
                }
                if (root.externalPopup) {
                    root.toggleRequested()
                } else {
                    root.expanded = !root.expanded
                }
            }
        }
    }

    onTooltipTextChanged: {
        if (triggerMouse.containsMouse && !root.expanded) {
            TooltipBus.handleHover(root, true, triggerMouse.resolvedTooltip(),
                                   { monospace: root.tooltipText.length === 0 && root.monospace })
        }
    }
    onStatusHintChanged: {
        if (triggerMouse.containsMouse) {
            TooltipBus.setStatusHint(root, true, statusHint)
        }
    }
    onVisibleChanged: {
        if (!visible) {
            TooltipBus.hideFor(root)
            TooltipBus.clearStatusHintFor(root)
        }
    }
    Component.onDestruction: {
        TooltipBus.hideFor(root)
        TooltipBus.clearStatusHintFor(root)
    }

    // 非托管模式下直接在触发框正下方（或上方）左对齐渲染弹出列表
    Rectangle {
        id: popupMenu
        visible: root.enabledState && !root.externalPopup && root.expanded
        anchors.top: root.openUpward ? undefined : triggerBox.bottom
        anchors.topMargin: root.openUpward ? 0 : 1
        anchors.bottom: root.openUpward ? triggerBox.top : undefined
        anchors.bottomMargin: root.openUpward ? 1 : 0
        anchors.left: triggerBox.left
        width: triggerBox.width
        height: (root.maxPopupHeight > 0)
                    ? Math.min(optionColumn.implicitHeight + 4, root.maxPopupHeight)
                    : (optionColumn.implicitHeight + 4)
        radius: Theme.radiusSm
        color: Theme.bgElevated
        border.width: 1
        border.color: Theme.borderStrong

        // 当选项较少未触发滚动时，拦截下拉列表区域内的鼠标滚轮，防止穿透到下方视口或列表
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.NoButton
            onWheel: function(wheel) {
                wheel.accepted = true
            }
        }

        Flickable {
            id: optionScrollView
            anchors.fill: parent
            anchors.margins: 2
            clip: true
            contentWidth: width
            contentHeight: optionColumn.implicitHeight
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: optionColumn
                width: optionScrollView.width
                spacing: 0

            Repeater {
                model: root.options

                Rectangle {
                    required property string modelData
                    readonly property bool isChecked: root.isOptionChecked(modelData)

                    width: optionColumn.width
                    height: Theme.menuItemHeight
                    color: itemMouse.containsMouse ? Theme.bgHover : "transparent"

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.spacingSm
                        anchors.rightMargin: Theme.spacingSm
                        spacing: Theme.spacingXs

                        // 左侧固定宽度选中标记槽位（选中条目显示实心蓝色小方块）
                        Item {
                            width: 12
                            height: parent.height

                            Rectangle {
                                anchors.centerIn: parent
                                visible: isChecked
                                width: 6
                                height: 6
                                radius: 1
                                color: Theme.accent
                            }
                        }

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData
                            font.family: root.monospace ? Theme.monoFontFamily : Theme.fontFamily
                            font.pixelSize: root.monospace ? Theme.monoFontSizeSm : Theme.fontSizeSm
                            font.weight: isChecked ? Font.DemiBold : Font.Normal
                            color: Theme.textPrimary
                        }
                    }

                    MouseArea {
                        id: itemMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor

                        onContainsMouseChanged: TooltipBus.handleHover(parent, containsMouse, modelData,
                                                                       { monospace: root.monospace })
                        onPressed: TooltipBus.hideAll()
                        onClicked: {
                            const value = modelData
                            if (root.multiSelect) {
                                root.optionToggled(value)
                            } else {
                                root.expanded = false
                                root.optionSelected(value)
                            }
                        }
                    }
                }
            }
            }
        }
    }
}
