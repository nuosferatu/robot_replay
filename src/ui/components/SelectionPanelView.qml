import QtQuick
import RobotReplay
import RobotReplay.App 1.0

// 可停靠/可弹出 3D 视口选择面板（与 Displays / Debug 面板同款 AppPanel 容器）：
// - 提供框选开关（播放中禁用，仅暂停时可用）、清空选择、粒度（Object / Element）、
//   包含规则（Intersect / Contain）与穿透规则（Pass-Through / Visible Only）控制；
// - 下方以与渲染器卡片一致的可折叠无复选框只读卡片列表展示已选中的对象/元素详情；
// - 只要不取消选中，即使恢复播放列表内容也保持冻结不刷新，方便与动态画面对比观察。
Item {
    id: root

    property bool panelVisible: false
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true
    property int defaultDetachedWidth: 300
    property var popupController: null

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

    AppPanel {
        id: panel
        objectName: "selectionPanel"
        anchors.fill: parent
        panelVisible: root.panelVisible
        title: "Selection Panel"
        windowTitle: "Selection Panel"
        detachedDefaultWidth: Math.max(300, root.defaultDetachedWidth)
        detachedDefaultHeight: 560
        uiDebugActive: root.uiDebugActive
        uiDebugShowLabels: root.uiDebugShowLabels
        statusBarDefaultHint: "Hover over any selection control or card for details."

        onHeaderContextMenuRequested: function(anchorItem, localX, localY) {
            if (!root.popupController) {
                return
            }
            root.popupController.openContextMenu(
                "panel_header_selection",
                anchorItem,
                localX,
                localY,
                [
                    { id: "float", label: "Float Window" },
                    { type: "separator" },
                    { id: "close", label: "Close" }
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
            anchors.margins: Theme.spacingSm

            // 顶部选择工具与规则配置区
            Column {
                id: controlsCol
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                spacing: Theme.spacingXs

                // 1. 主操作行：Box Select（仅暂停态可用） + Clear
                Row {
                    id: actionRow
                    width: parent.width
                    spacing: Theme.spacingXs

                    readonly property int clearWidth: 56
                    readonly property int selectWidth: Math.max(80, width - clearWidth - spacing)

                    AppButton {
                        id: boxSelectBtn
                        objectName: "selectionBoxSelectButton"
                        width: actionRow.selectWidth
                        implicitWidth: actionRow.selectWidth
                        text: AppViewModel.selectionToolActive ? "Box Select (On)" : "Box Select"
                        active: AppViewModel.selectionToolActive
                        enabled: AppViewModel.selectionCanUse
                        tooltipText: TooltipBus.text("selection.box_select_button")
                        statusHint: AppViewModel.selectionCanUse
                                        ? TooltipBus.text("status.selection_box_select")
                                        : TooltipBus.text("status.selection_paused_only")
                        onClicked: AppViewModel.setSelectionToolActive(!AppViewModel.selectionToolActive)
                    }

                    AppButton {
                        id: clearSelectionBtn
                        objectName: "selectionClearButton"
                        width: actionRow.clearWidth
                        implicitWidth: actionRow.clearWidth
                        text: "Clear"
                        enabled: AppViewModel.hasSelection
                        tooltipText: TooltipBus.text("selection.clear_button")
                        statusHint: TooltipBus.text("status.selection_clear")
                        onClicked: AppViewModel.clearSelection()
                    }
                }

                // 2. 选中粒度（Object 对象级 / Element 元素级）
                Item {
                    width: parent.width
                    height: Theme.controlHeight

                    readonly property int labelColWidth: 54
                    readonly property int segGap: 3
                    readonly property int btnWidth: Math.max(40, Math.floor((width - labelColWidth - segGap) / 2))

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Level"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textSecondary

                        AppTooltipArea {
                            tooltipText: TooltipBus.text("selection.granularity_label")
                        }
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: parent.segGap

                        AppButton {
                            objectName: "selectionGranularityObjectBtn"
                            width: parent.parent.btnWidth
                            implicitWidth: parent.parent.btnWidth
                            horizontalPadding: 4
                            text: "Object"
                            active: AppViewModel.selectionGranularity === "object"
                            tooltipText: TooltipBus.text("selection.granularity_object")
                            statusHint: TooltipBus.text("status.selection_granularity_object")
                            onClicked: AppViewModel.setSelectionGranularity("object")
                        }

                        AppButton {
                            objectName: "selectionGranularityElementBtn"
                            width: parent.parent.btnWidth
                            implicitWidth: parent.parent.btnWidth
                            horizontalPadding: 4
                            text: "Element"
                            active: AppViewModel.selectionGranularity === "element"
                            tooltipText: TooltipBus.text("selection.granularity_element")
                            statusHint: TooltipBus.text("status.selection_granularity_element")
                            onClicked: AppViewModel.setSelectionGranularity("element")
                        }
                    }
                }

                // 3. 包含规则（Intersect 相交即选 / Contain 完全包含）
                Item {
                    width: parent.width
                    height: Theme.controlHeight

                    readonly property int labelColWidth: 54
                    readonly property int segGap: 3
                    readonly property int btnWidth: Math.max(40, Math.floor((width - labelColWidth - segGap) / 2))

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Match"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textSecondary

                        AppTooltipArea {
                            tooltipText: TooltipBus.text("selection.containment_label")
                        }
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: parent.segGap

                        AppButton {
                            objectName: "selectionContainmentIntersectBtn"
                            width: parent.parent.btnWidth
                            implicitWidth: parent.parent.btnWidth
                            horizontalPadding: 4
                            text: "Intersect"
                            active: AppViewModel.selectionContainment === "intersect"
                            tooltipText: TooltipBus.text("selection.containment_intersect")
                            statusHint: TooltipBus.text("status.selection_containment_intersect")
                            onClicked: AppViewModel.setSelectionContainment("intersect")
                        }

                        AppButton {
                            objectName: "selectionContainmentContainBtn"
                            width: parent.parent.btnWidth
                            implicitWidth: parent.parent.btnWidth
                            horizontalPadding: 4
                            text: "Contain"
                            active: AppViewModel.selectionContainment === "contain"
                            tooltipText: TooltipBus.text("selection.containment_contain")
                            statusHint: TooltipBus.text("status.selection_containment_contain")
                            onClicked: AppViewModel.setSelectionContainment("contain")
                        }
                    }
                }

                // 4. 穿透规则（Pass-Through 穿透全选 / Visible 仅可见面）
                Item {
                    width: parent.width
                    height: Theme.controlHeight

                    readonly property int labelColWidth: 54
                    readonly property int segGap: 3
                    readonly property int btnWidth: Math.max(40, Math.floor((width - labelColWidth - segGap) / 2))

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Depth"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textSecondary

                        AppTooltipArea {
                            tooltipText: TooltipBus.text("selection.occlusion_label")
                        }
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: parent.segGap

                        AppButton {
                            objectName: "selectionOcclusionPassThroughBtn"
                            width: parent.parent.btnWidth
                            implicitWidth: parent.parent.btnWidth
                            horizontalPadding: 4
                            text: "Through"
                            active: AppViewModel.selectionOcclusion === "pass_through"
                            tooltipText: TooltipBus.text("selection.occlusion_pass_through")
                            statusHint: TooltipBus.text("status.selection_occlusion_pass_through")
                            onClicked: AppViewModel.setSelectionOcclusion("pass_through")
                        }

                        AppButton {
                            objectName: "selectionOcclusionVisibleBtn"
                            width: parent.parent.btnWidth
                            implicitWidth: parent.parent.btnWidth
                            horizontalPadding: 4
                            text: "Visible"
                            active: AppViewModel.selectionOcclusion === "visible_only"
                            tooltipText: TooltipBus.text("selection.occlusion_visible")
                            statusHint: TooltipBus.text("status.selection_occlusion_visible")
                            onClicked: AppViewModel.setSelectionOcclusion("visible_only")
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
                                return "SELECTED (" + AppViewModel.selectionCount + " / " +
                                       AppViewModel.selectionTotalMatchedCount + ")"
                            }
                            return "SELECTED (" + AppViewModel.selectionTotalMatchedCount + ")"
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
                            height: 26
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
                                        text: modelData.label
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
                                        text: modelData.value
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
                text: AppViewModel.selectionCanUse
                          ? "Enable Box Select and drag a dashed rectangle in the 3D viewport to inspect objects or elements."
                          : "Pause playback to enable 3D viewport box selection."
            }
        }
    }
}
