import QtQuick
import RobotReplay
import RobotReplay.App 1.0

// 可停靠/可弹出 Details 键值文本面板（默认停靠右侧边栏）：
// - 顶部提供统一 Decay (ms) 运行期编辑框（默认 100ms，不计入工作区布局）；
// - 内容区按订阅 Topic 分组展示，组内每条 key-value 均以默认展开的可折叠卡片呈现；
// - 卡片展开/折叠与 Decay 编辑均为纯运行期交互，不触发未保存工作区脏标记。
Item {
    id: root

    property bool panelVisible: false
    property bool showTopDivider: false
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true
    property int defaultDetachedWidth: 360
    property var popupController: null

    // 纯运行期折叠状态表（key -> true 表示用户已手动折叠；缺省 false 即默认展开，不写入布局配置）
    property var collapsedGroupMap: ({})
    property var collapsedEntryMap: ({})

    property alias detached: panel.detached
    property alias statusBarVisible: panel.statusBarVisible
    readonly property bool isDockedVisible: panel.isDockedVisible
    readonly property alias detachedWindowItem: panel.detachedWindowItem
    readonly property alias panelItem: panel
    readonly property string windowTitle: panel.windowTitle

    signal closeRequested()
    signal detachRequested()
    signal docked()

    visible: isDockedVisible

    function floatToWindow() {
        panel.floatToWindow()
    }

    function dockToSidebar() {
        panel.dockToSidebar()
    }

    function isGroupExpanded(topic) {
        return !Boolean(collapsedGroupMap[topic])
    }

    function toggleGroupExpanded(topic) {
        let next = {}
        for (let k in collapsedGroupMap) {
            next[k] = collapsedGroupMap[k]
        }
        next[topic] = !Boolean(collapsedGroupMap[topic])
        collapsedGroupMap = next
    }

    function isEntryExpanded(entryKey) {
        return !Boolean(collapsedEntryMap[entryKey])
    }

    function toggleEntryExpanded(entryKey) {
        let next = {}
        for (let k in collapsedEntryMap) {
            next[k] = collapsedEntryMap[k]
        }
        next[entryKey] = !Boolean(collapsedEntryMap[entryKey])
        collapsedEntryMap = next
    }

    function applyDecayText(rawText) {
        const trimmed = (rawText || "").trim()
        if (trimmed.length === 0) {
            decayInput.text = String(Math.round(AppViewModel.detailsDecayMs))
            return
        }
        const parsed = Number(trimmed)
        if (!isFinite(parsed) || parsed < 0) {
            decayInput.text = String(Math.round(AppViewModel.detailsDecayMs))
            return
        }
        AppViewModel.setDetailsDecayMs(Math.round(parsed))
        decayInput.text = String(Math.round(AppViewModel.detailsDecayMs))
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
        objectName: "detailsPanel"
        panelVisible: root.panelVisible
        anchors.top: parent.top
        anchors.topMargin: (root.showTopDivider && root.isDockedVisible) ? 1 : 0
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        title: I18n.tr("panel.details")
        windowTitle: I18n.tr("panel.details")
        detachedDefaultWidth: Math.max(320, root.defaultDetachedWidth)
        detachedDefaultHeight: 520
        uiDebugActive: root.uiDebugActive
        uiDebugShowLabels: root.uiDebugShowLabels
        statusBarDefaultHint: I18n.tr("details.default_hint")

        onHeaderContextMenuRequested: function(anchorItem, localX, localY) {
            if (!root.popupController) {
                return
            }
            root.popupController.openContextMenu(
                "panel_header_details",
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
                        root.closeRequested()
                    }
                },
                140
            )
        }
        onDetachRequested: root.detachRequested()
        onDocked: root.docked()
        onCloseRequested: root.closeRequested()

        Item {
            anchors.fill: parent

            // 顶部工具栏：统一 Decay (ms) 运行期输入
            Item {
                id: detailsToolbar
                objectName: "detailsToolbar"
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.topMargin: Theme.spacingXs
                anchors.leftMargin: Theme.spacingSm
                anchors.rightMargin: Theme.spacingSm
                height: Theme.controlHeight

                Text {
                    id: decayLabel
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: I18n.tr("displays.prop_decay_ms")
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                    color: Theme.textSecondary

                    AppTooltipArea {
                        tooltipText: TooltipBus.text("details.decay_ms_label")
                        statusHint: TooltipBus.text("status.details_decay_input")
                    }
                }

                Rectangle {
                    id: decayInputBox
                    anchors.left: decayLabel.right
                    anchors.leftMargin: Theme.spacingSm
                    anchors.verticalCenter: parent.verticalCenter
                    width: 84
                    height: Theme.controlHeight
                    radius: Theme.radiusSm
                    color: Theme.bgBase
                    border.width: 1
                    border.color: decayInput.activeFocus ? Theme.borderAccent : Theme.borderSubtle
                    clip: true

                    TextInput {
                        id: decayInput
                        objectName: "detailsDecayInput"
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        verticalAlignment: TextInput.AlignVCenter
                        font.family: Theme.monoFontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textPrimary
                        selectByMouse: true
                        validator: IntValidator { bottom: 0; top: 86400000 }
                        text: String(Math.round(AppViewModel.detailsDecayMs))
                        onEditingFinished: root.applyDecayText(text)
                        Keys.onReturnPressed: {
                            root.applyDecayText(text)
                            focus = false
                        }
                        Keys.onEnterPressed: {
                            root.applyDecayText(text)
                            focus = false
                        }
                    }

                    Connections {
                        target: AppViewModel
                        function onStateChanged() {
                            if (!decayInput.activeFocus) {
                                const expected = String(Math.round(AppViewModel.detailsDecayMs))
                                if (decayInput.text !== expected) {
                                    decayInput.text = expected
                                }
                            }
                        }
                    }

                    AppTooltipArea {
                        tooltipText: TooltipBus.text("details.decay_ms_label")
                        statusHint: TooltipBus.text("status.details_decay_input")
                    }
                }
            }

            Rectangle {
                id: detailsToolbarDivider
                anchors.top: detailsToolbar.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderSubtle
            }

            // 内容区：按 Topic 分组 + 组内每项 key-value 可折叠卡片（默认展开）
            Flickable {
                id: detailsFlickable
                objectName: "detailsFlickable"
                anchors.top: detailsToolbarDivider.bottom
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: Theme.spacingXs
                anchors.rightMargin: Theme.spacingXs + 6
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: groupsCol.implicitHeight

                Column {
                    id: groupsCol
                    width: detailsFlickable.width
                    spacing: Theme.spacingSm

                    Repeater {
                        id: detailsGroupsRepeater
                        model: AppViewModel.detailsGroupsModel

                        delegate: Column {
                            id: groupDelegate
                            objectName: "detailsGroupItem"
                            required property var modelData
                            readonly property string topicName: String(modelData.topic || "")
                            readonly property bool groupExpanded: root.isGroupExpanded(topicName)

                            width: groupsCol.width
                            spacing: Theme.spacingXs

                            // Topic 分组标题栏（支持点击折叠整组，默认展开）
                            Rectangle {
                                id: groupHeaderBar
                                width: parent.width
                                height: 22
                                radius: Theme.radiusSm
                                color: groupHeaderMouse.containsMouse ? Theme.bgHover : Theme.bgBase
                                border.width: 1
                                border.color: Theme.borderSubtle

                                MouseArea {
                                    id: groupHeaderMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.toggleGroupExpanded(groupDelegate.topicName)
                                }

                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: Theme.spacingSm
                                    anchors.right: groupExpandIcon.left
                                    anchors.rightMargin: Theme.spacingXs
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: groupDelegate.topicName
                                    elide: Text.ElideRight
                                    font.family: Theme.monoFontFamily
                                    font.pixelSize: Theme.fontSizeXs
                                    font.weight: Font.DemiBold
                                    color: Theme.accent
                                }

                                AppIcon {
                                    id: groupExpandIcon
                                    anchors.right: parent.right
                                    anchors.rightMargin: Theme.spacingSm
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 10
                                    height: 10
                                    source: groupDelegate.groupExpanded
                                                ? ":/ui_icons/card_expanded.png"
                                                : ":/ui_icons/card_collapsed.png"
                                    color: Theme.iconDefault
                                }
                            }

                            // 组内各 key-value 可折叠卡片列表（相对 Topic 分组标题向右缩进并辅以 1px 竖向层级引导线，默认展开）
                            Item {
                                visible: groupDelegate.groupExpanded
                                width: parent.width
                                height: detailsCardsCol.implicitHeight

                                Rectangle {
                                    x: 5
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: 1
                                    color: Theme.borderSubtle
                                }

                                Column {
                                    id: detailsCardsCol
                                    x: 12
                                    width: Math.max(0, parent.width - 12)
                                    spacing: Theme.spacingXs

                                    Repeater {
                                        model: groupDelegate.modelData.entries || []

                                        delegate: Rectangle {
                                            id: kvCard
                                            objectName: "detailsKvCard"
                                            required property var modelData
                                            readonly property string entryKey: String(modelData.entryKey || "")
                                            readonly property string keyText: String(modelData.key || "")
                                            readonly property string valueText: String(modelData.value || "")
                                            readonly property bool cardExpanded: root.isEntryExpanded(entryKey)

                                            width: detailsCardsCol.width
                                            height: kvCardCol.implicitHeight + 2
                                            color: Theme.bgElevated
                                            border.width: 1
                                            border.color: Theme.borderSubtle
                                            radius: Theme.radiusSm

                                            Column {
                                                id: kvCardCol
                                                anchors.left: parent.left
                                                anchors.right: parent.right
                                                anchors.top: parent.top
                                                anchors.margins: 1

                                                // 卡片头：Key + 折叠箭头
                                                Rectangle {
                                                    id: kvHeader
                                                    width: parent.width
                                                    height: Theme.rowHeight
                                                    color: kvHeaderMouse.containsMouse ? Theme.bgHover : Theme.bgHeader

                                                    MouseArea {
                                                        id: kvHeaderMouse
                                                        anchors.fill: parent
                                                        hoverEnabled: true
                                                        cursorShape: Qt.PointingHandCursor
                                                        onContainsMouseChanged: {
                                                            TooltipBus.setStatusHint(
                                                                kvHeader,
                                                                containsMouse,
                                                                TooltipBus.text("status.details_card_header")
                                                            )
                                                        }
                                                        Component.onDestruction: TooltipBus.clearStatusHintFor(kvHeader)
                                                        onClicked: root.toggleEntryExpanded(kvCard.entryKey)
                                                    }

                                                    Text {
                                                        anchors.left: parent.left
                                                        anchors.leftMargin: Theme.spacingSm
                                                        anchors.right: kvExpandIcon.left
                                                        anchors.rightMargin: Theme.spacingXs
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: kvCard.keyText
                                                        elide: Text.ElideRight
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.fontSizeXs
                                                        font.weight: Font.Medium
                                                        color: Theme.textPrimary
                                                    }

                                                    AppIcon {
                                                        id: kvExpandIcon
                                                        anchors.right: parent.right
                                                        anchors.rightMargin: Theme.spacingSm
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        width: 11
                                                        height: 11
                                                        source: kvCard.cardExpanded
                                                                    ? ":/ui_icons/card_expanded.png"
                                                                    : ":/ui_icons/card_collapsed.png"
                                                        color: Theme.iconDefault
                                                    }
                                                }

                                                // 卡片体：Value 文本（点击可快速复制）
                                                Item {
                                                    id: kvBody
                                                    visible: kvCard.cardExpanded
                                                    width: parent.width
                                                    height: valueLabel.implicitHeight + Theme.spacingSm * 2

                                                    MouseArea {
                                                        anchors.fill: parent
                                                        hoverEnabled: true
                                                        cursorShape: Qt.PointingHandCursor
                                                        onContainsMouseChanged: {
                                                            TooltipBus.setStatusHint(
                                                                kvBody,
                                                                containsMouse,
                                                                TooltipBus.text("status.details_value_copy")
                                                            )
                                                        }
                                                        Component.onDestruction: TooltipBus.clearStatusHintFor(kvBody)
                                                        onClicked: {
                                                            AppViewModel.copyToClipboard(kvCard.valueText)
                                                            TooltipBus.showNotice(
                                                                kvBody, I18n.tr("common.copied"), ":/ui_icons/copy.png", 1200)
                                                        }
                                                    }

                                                    Text {
                                                        id: valueLabel
                                                        anchors.left: parent.left
                                                        anchors.right: parent.right
                                                        anchors.top: parent.top
                                                        anchors.margins: Theme.spacingSm
                                                        text: kvCard.valueText
                                                        wrapMode: Text.WrapAnywhere
                                                        font.family: Theme.monoFontFamily
                                                        font.pixelSize: Theme.fontSizeXs
                                                        color: Theme.textPrimary
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // 空状态提示
            Text {
                visible: AppViewModel.detailsGroupsModel.length === 0
                anchors.centerIn: detailsFlickable
                width: Math.max(120, detailsFlickable.width - Theme.spacingLg)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                lineHeight: 1.4
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                color: Theme.textMuted
                text: AppViewModel.hasPlaybackData
                          ? I18n.tr("details.empty_active")
                          : I18n.tr("details.empty_idle")
            }

            // 极简竖向滚动条
            Rectangle {
                visible: detailsFlickable.contentHeight > detailsFlickable.height
                anchors.top: detailsFlickable.top
                anchors.bottom: detailsFlickable.bottom
                anchors.right: parent.right
                anchors.rightMargin: 2
                width: 3
                radius: 1
                color: Theme.bgBase

                Rectangle {
                    width: parent.width
                    radius: 1
                    color: Theme.borderStrong
                    y: Math.max(
                        0,
                        Math.min(
                            parent.height - height,
                            detailsFlickable.visibleArea.yPosition * parent.height
                        )
                    )
                    height: Math.max(16, detailsFlickable.visibleArea.heightRatio * parent.height)
                }
            }
        }
    }
}
