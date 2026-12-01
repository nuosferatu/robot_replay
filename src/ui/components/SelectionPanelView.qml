import QtQuick
import RobotReplay
import RobotReplay.App 1.0

// 可停靠/可弹出 3D 视口选择面板（与 Displays / Debug 面板同款 AppPanel 容器）：
// - 提供粒度（Object / Element，默认 Element）、包含规则（Intersect / Contain）与穿透规则（Pass-Through / Visible Only）控制；
// - 选择模式的开关统一由 3D 视口右下角 Play / Select 模式按钮控制，选择模式下轻点视口任意位置即可清空选区；
// - 下方以与渲染器卡片一致的可折叠无复选框只读卡片列表展示已选中的对象/元素详情；
// - 只要不取消选中，即使恢复播放列表内容也保持冻结不刷新，方便与动态画面对比观察。
Item {
    id: root

    property bool panelVisible: false
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true
    property int defaultDetachedWidth: 300
    property bool optionsExpanded: false
    property var popupController: null

    property alias detached: panel.detached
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

    AppPanel {
        id: panel
        objectName: "selectionPanel"
        anchors.fill: parent
        panelVisible: root.panelVisible
        title: I18n.tr("panel.selection")
        windowTitle: I18n.tr("panel.selection")
        detachedDefaultWidth: Math.max(300, root.defaultDetachedWidth)
        detachedDefaultHeight: 560
        uiDebugActive: root.uiDebugActive
        uiDebugShowLabels: root.uiDebugShowLabels
        statusBarDefaultHint: I18n.tr("selection.default_hint")

        onDetachRequested: root.detachRequested()
        onDocked: root.docked()
        onCloseRequested: root.closeRequested()

        Item {
            anchors.fill: parent
            anchors.margins: Theme.spacingSm

            // 顶部选择规则配置区
            Column {
                id: controlsCol
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                spacing: Theme.spacingXs

                // 顶部选择规则可折叠卡片（默认折叠，点击标题栏展开/收起）
                Rectangle {
                    id: optionsCard
                    objectName: "selectionOptionsCard"
                    width: parent.width
                    height: optionsCardCol.implicitHeight + 2
                    color: Theme.bgElevated
                    border.width: 1
                    border.color: Theme.borderSubtle
                    radius: Theme.radiusMd + 2

                    Column {
                        id: optionsCardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 1

                        Rectangle {
                            id: optionsCardHeader
                            objectName: "selectionOptionsHeader"
                            width: parent.width
                            height: Theme.cardHeaderHeight
                            color: Theme.bgHeader
                            radius: Math.max(0, optionsCard.radius - 1)

                            Rectangle {
                                visible: root.optionsExpanded
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: parent.radius
                                color: parent.color
                            }

                            Text {
                                anchors.left: parent.left
                                anchors.leftMargin: Theme.spacingSm
                                anchors.right: optionsFoldIcon.left
                                anchors.rightMargin: Theme.spacingXs
                                anchors.verticalCenter: parent.verticalCenter
                                elide: Text.ElideRight
                                text: I18n.tr("selection.options")
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeSm
                                color: Theme.textPrimary
                            }

                            AppIcon {
                                id: optionsFoldIcon
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.spacingSm
                                anchors.verticalCenter: parent.verticalCenter
                                width: 11
                                height: 11
                                source: root.optionsExpanded
                                            ? ":/ui_icons/card_expanded.png"
                                            : ":/ui_icons/card_collapsed.png"
                                color: Theme.iconDefault
                            }

                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.optionsExpanded = !root.optionsExpanded
                            }
                        }

                        Column {
                            id: optionsBodyCol
                            visible: root.optionsExpanded
                            width: parent.width
                            padding: Theme.spacingSm
                            spacing: Theme.spacingXs

                // 1. 选中粒度（Object 对象级 / Element 元素级，默认 Element）
                Item {
                    width: parent.width - Theme.spacingSm * 2
                    height: Math.max(Theme.controlHeight, Theme.cardHeaderHeight + 2)

                    readonly property int labelColWidth: 54
                    readonly property int segGap: 3
                    readonly property int btnWidth: Math.max(40, Math.floor((width - labelColWidth - segGap) / 2))

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: I18n.tr("selection.level")
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textSecondary

                        AppTooltipArea {
                            tooltipText: TooltipBus.text("selection.granularity_label")
                        }
                    }

                    AppRadioGroup {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(83, parent.width - parent.labelColWidth)
                        equalWidth: true
                        spacing: parent.segGap
                        horizontalPadding: 4
                        currentValue: AppViewModel.selectionGranularity
                        options: [
                            {
                                value: "object",
                                label: I18n.tr("selection.object"),
                                objectName: "selectionGranularityObjectBtn",
                                tooltip: TooltipBus.text("selection.granularity_object"),
                                statusHint: TooltipBus.text("status.selection_granularity_object")
                            },
                            {
                                value: "element",
                                label: I18n.tr("selection.element"),
                                objectName: "selectionGranularityElementBtn",
                                tooltip: TooltipBus.text("selection.granularity_element"),
                                statusHint: TooltipBus.text("status.selection_granularity_element")
                            }
                        ]
                        onSelected: function(val) { AppViewModel.setSelectionGranularity(val) }
                    }
                }

                // 3. 包含规则（Intersect 相交即选 / Contain 完全包含）
                Item {
                    width: parent.width - Theme.spacingSm * 2
                    height: Math.max(Theme.controlHeight, Theme.cardHeaderHeight + 2)

                    readonly property int labelColWidth: 54
                    readonly property int segGap: 3
                    readonly property int btnWidth: Math.max(40, Math.floor((width - labelColWidth - segGap) / 2))

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: I18n.tr("selection.match")
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textSecondary

                        AppTooltipArea {
                            tooltipText: TooltipBus.text("selection.containment_label")
                        }
                    }

                    AppRadioGroup {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(83, parent.width - parent.labelColWidth)
                        equalWidth: true
                        spacing: parent.segGap
                        horizontalPadding: 4
                        currentValue: AppViewModel.selectionContainment
                        options: [
                            {
                                value: "intersect",
                                label: I18n.tr("selection.intersect"),
                                objectName: "selectionContainmentIntersectBtn",
                                tooltip: TooltipBus.text("selection.containment_intersect"),
                                statusHint: TooltipBus.text("status.selection_containment_intersect")
                            },
                            {
                                value: "contain",
                                label: I18n.tr("selection.contain"),
                                objectName: "selectionContainmentContainBtn",
                                tooltip: TooltipBus.text("selection.containment_contain"),
                                statusHint: TooltipBus.text("status.selection_containment_contain")
                            }
                        ]
                        onSelected: function(val) { AppViewModel.setSelectionContainment(val) }
                    }
                }

                // 4. 穿透规则（Pass-Through 穿透全选 / Visible 仅可见面）
                Item {
                    width: parent.width - Theme.spacingSm * 2
                    height: Math.max(Theme.controlHeight, Theme.cardHeaderHeight + 2)

                    readonly property int labelColWidth: 54
                    readonly property int segGap: 3
                    readonly property int btnWidth: Math.max(40, Math.floor((width - labelColWidth - segGap) / 2))

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: I18n.tr("selection.depth")
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textSecondary

                        AppTooltipArea {
                            tooltipText: TooltipBus.text("selection.occlusion_label")
                        }
                    }

                    AppRadioGroup {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(83, parent.width - parent.labelColWidth)
                        equalWidth: true
                        spacing: parent.segGap
                        horizontalPadding: 4
                        currentValue: AppViewModel.selectionOcclusion
                        options: [
                            {
                                value: "pass_through",
                                label: I18n.tr("selection.through"),
                                objectName: "selectionOcclusionPassThroughBtn",
                                tooltip: TooltipBus.text("selection.occlusion_pass_through"),
                                statusHint: TooltipBus.text("status.selection_occlusion_pass_through")
                            },
                            {
                                value: "visible_only",
                                label: I18n.tr("selection.visible"),
                                objectName: "selectionOcclusionVisibleBtn",
                                tooltip: TooltipBus.text("selection.occlusion_visible"),
                                statusHint: TooltipBus.text("status.selection_occlusion_visible")
                            }
                        ]
                        onSelected: function(val) { AppViewModel.setSelectionOcclusion(val) }
                    }
                }
                        }
                    }
                }

                Rectangle {
                    width: parent.width
                    height: 1
                    color: Theme.borderSubtle
                }

                // 5. 选中条目汇总栏
                Item {
                    width: parent.width
                    height: 20

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: {
                            if (AppViewModel.selectionTotalMatchedCount > AppViewModel.selectionCount) {
                                return I18n.trFmt("selection.selected_partial", [
                                    AppViewModel.selectionCount,
                                    AppViewModel.selectionTotalMatchedCount
                                ])
                            }
                            return I18n.trFmt("selection.selected_count", [
                                AppViewModel.selectionTotalMatchedCount
                            ])
                        }
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        font.weight: Font.DemiBold
                        color: Theme.textMuted
                    }

                    Text {
                        visible: AppViewModel.selectionCapturedTsText.length > 0
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacingXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: "@ " + AppViewModel.selectionCapturedTsText
                        font.family: Theme.monoFontFamily
                        font.pixelSize: 10
                        color: Theme.textMuted
                    }
                }
            }

            // 下方虚拟化选中条目只读卡片列表（外形对齐渲染器卡片：支持折叠、无复选框、全字段只读）
            ListView {
                id: selectionListView
                objectName: "selectionItemsListView"
                anchors.top: controlsCol.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                clip: true
                spacing: Theme.spacingXs
                boundsBehavior: Flickable.StopAtBounds
                model: AppViewModel.selectionItemsModel

                delegate: Rectangle {
                    id: selCard
                    objectName: "selectionCardItem"
                    required property var modelData
                    width: selectionListView.width
                    height: selCardCol.implicitHeight + 2
                    color: Theme.bgElevated
                    border.width: 1
                    border.color: Theme.borderSubtle
                    radius: Theme.radiusSm

                    Column {
                        id: selCardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 1

                        // 卡片标题行（无 Checkbox，单击整行折叠/展开）
                        Rectangle {
                            id: selHeaderBar
                            width: parent.width
                            height: Theme.trackTopicRowHeight
                            color: Theme.bgHeader

                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onContainsMouseChanged: {
                                    TooltipBus.setStatusHint(
                                        selHeaderBar,
                                        containsMouse,
                                        TooltipBus.text("status.selection_card_header")
                                    )
                                }
                                Component.onDestruction: TooltipBus.clearStatusHintFor(selHeaderBar)
                                onClicked: {
                                    AppViewModel.setSelectionItemExpanded(
                                        modelData.key,
                                        !Boolean(modelData.expanded)
                                    )
                                }
                            }

                            Text {
                                id: titleText
                                anchors.left: parent.left
                                anchors.leftMargin: Theme.spacingSm
                                anchors.right: badgeRect.left
                                anchors.rightMargin: Theme.spacingXs
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.displayTitle
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeSm
                                color: Theme.textPrimary
                            }

                            Rectangle {
                                id: badgeRect
                                anchors.right: expandIcon.left
                                anchors.rightMargin: Theme.spacingXs
                                anchors.verticalCenter: parent.verticalCenter
                                width: badgeLabel.implicitWidth + 8
                                height: 16
                                radius: 2
                                color: Theme.bgBase
                                border.width: 1
                                border.color: Theme.borderSubtle

                                Text {
                                    id: badgeLabel
                                    anchors.centerIn: parent
                                    text: modelData.badgeText
                                    font.family: Theme.monoFontFamily
                                    font.pixelSize: 9
                                    color: Theme.textSecondary
                                }
                            }

                            AppIcon {
                                id: expandIcon
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.spacingSm
                                anchors.verticalCenter: parent.verticalCenter
                                width: 11
                                height: 11
                                source: Boolean(modelData.expanded)
                                            ? ":/ui_icons/card_expanded.png"
                                            : ":/ui_icons/card_collapsed.png"
                                color: Theme.iconDefault
                            }
                        }

                        // 只读详情字段区（展开时显示）
                        Column {
                            visible: Boolean(modelData.expanded)
                            width: parent.width
                            padding: Theme.spacingSm
                            spacing: 3

                            Repeater {
                                model: modelData.properties || []

                                Item {
                                    required property var modelData
                                    width: parent.width - Theme.spacingSm * 2
                                    height: Math.max(16, valText.implicitHeight)

                                    readonly property int keyColWidth: Math.min(92, Math.floor(width * 0.42))

                                    Text {
                                        anchors.left: parent.left
                                        anchors.top: parent.top
                                        width: parent.keyColWidth
                                        text: I18n.selectionPropLabel(modelData.label)
                                        elide: Text.ElideRight
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeXs
                                        color: Theme.textSecondary
                                    }

                                    Text {
                                        id: valText
                                        anchors.left: parent.left
                                        anchors.leftMargin: parent.keyColWidth + 4
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        text: I18n.selectionPropValue(modelData.value)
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

            // 空选区提示占位文本
            Text {
                visible: !AppViewModel.hasSelection
                anchors.centerIn: selectionListView
                width: Math.max(120, selectionListView.width - Theme.spacingLg)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                lineHeight: 1.4
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                color: Theme.textMuted
                text: AppViewModel.selectionToolActive
                          ? I18n.tr("selection.empty_active")
                          : I18n.tr("selection.empty_inactive")
            }
        }
    }
}
