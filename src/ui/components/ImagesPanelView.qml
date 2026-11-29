import QtQuick
import RobotReplay
import RobotReplay.App 1.0

// 可停靠/可弹出 Images 键值图片面板（默认停靠右侧边栏）：
// - 顶部提供统一 Decay (ms) 运行期编辑框（默认 100ms，不计入工作区布局）；
// - 内容区按订阅 Topic 分组展示，组内每张图片（key = 标签, value = 磁盘路径实时加载的图片）均以默认展开的可折叠卡片呈现；
// - 图片仅在当前帧实际渲染时按文件路径加载，不在核心内存仓库预存图像像素；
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
    property var collapsedItemMap: ({})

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

    function isItemExpanded(itemKey) {
        return !Boolean(collapsedItemMap[itemKey])
    }

    function toggleItemExpanded(itemKey) {
        let next = {}
        for (let k in collapsedItemMap) {
            next[k] = collapsedItemMap[k]
        }
        next[itemKey] = !Boolean(collapsedItemMap[itemKey])
        collapsedItemMap = next
    }

    function applyDecayText(rawText) {
        const trimmed = (rawText || "").trim()
        if (trimmed.length === 0) {
            decayInput.text = String(Math.round(AppViewModel.imagesDecayMs))
            return
        }
        const parsed = Number(trimmed)
        if (!isFinite(parsed) || parsed < 0) {
            decayInput.text = String(Math.round(AppViewModel.imagesDecayMs))
            return
        }
        AppViewModel.setImagesDecayMs(Math.round(parsed))
        decayInput.text = String(Math.round(AppViewModel.imagesDecayMs))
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
        objectName: "imagesPanel"
        panelVisible: root.panelVisible
        anchors.top: parent.top
        anchors.topMargin: (root.showTopDivider && root.isDockedVisible) ? 1 : 0
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        title: "Images Panel"
        windowTitle: "Images Panel"
        detachedDefaultWidth: Math.max(360, root.defaultDetachedWidth)
        detachedDefaultHeight: 540
        uiDebugActive: root.uiDebugActive
        uiDebugShowLabels: root.uiDebugShowLabels
        statusBarDefaultHint: "Hover over images controls or cards for information."

        onHeaderContextMenuRequested: function(anchorItem, localX, localY) {
            if (!root.popupController) {
                return
            }
            root.popupController.openContextMenu(
                "panel_header_images",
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

            // 顶部工具栏：统一 Decay (ms) 运行期输入
            Item {
                id: imagesToolbar
                objectName: "imagesToolbar"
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
                    text: "Decay (ms)"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                    color: Theme.textSecondary

                    AppTooltipArea {
                        tooltipText: TooltipBus.text("images.decay_ms_label")
                        statusHint: TooltipBus.text("status.images_decay_input")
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
                        objectName: "imagesDecayInput"
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        verticalAlignment: TextInput.AlignVCenter
                        font.family: Theme.monoFontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textPrimary
                        selectByMouse: true
                        validator: IntValidator { bottom: 0; top: 86400000 }
                        text: String(Math.round(AppViewModel.imagesDecayMs))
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
                                const expected = String(Math.round(AppViewModel.imagesDecayMs))
                                if (decayInput.text !== expected) {
                                    decayInput.text = expected
                                }
                            }
                        }
                    }

                    AppTooltipArea {
                        tooltipText: TooltipBus.text("images.decay_ms_label")
                        statusHint: TooltipBus.text("status.images_decay_input")
                    }
                }
            }

            Rectangle {
                id: imagesToolbarDivider
                anchors.top: imagesToolbar.bottom
                anchors.topMargin: Theme.spacingXs
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderSubtle
            }

            // 内容区：按 Topic 分组 + 组内每张图片（key-value）可折叠卡片（默认展开）
            Flickable {
                id: imagesFlickable
                objectName: "imagesFlickable"
                anchors.top: imagesToolbarDivider.bottom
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
                    width: imagesFlickable.width
                    spacing: Theme.spacingSm

                    Repeater {
                        id: imagesGroupsRepeater
                        model: AppViewModel.imagesGroupsModel

                        delegate: Column {
                            id: groupDelegate
                            objectName: "imagesGroupItem"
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

                            // 组内各图片（key-value）可折叠卡片列表（相对 Topic 分组标题向右缩进并辅以 1px 竖向层级引导线，默认展开）
                            Item {
                                visible: groupDelegate.groupExpanded
                                width: parent.width
                                height: imagesCardsCol.implicitHeight

                                Rectangle {
                                    x: 5
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: 1
                                    color: Theme.borderSubtle
                                }

                                Column {
                                    id: imagesCardsCol
                                    x: 12
                                    width: Math.max(0, parent.width - 12)
                                    spacing: Theme.spacingXs

                                    Repeater {
                                        model: groupDelegate.modelData.items || []

                                        delegate: Rectangle {
                                            id: imgCard
                                            objectName: "imagesKvCard"
                                            required property var modelData
                                            readonly property string itemKey: String(modelData.itemKey || "")
                                            readonly property string keyText: String(modelData.key || "")
                                            readonly property string filePath: String(modelData.path || "")
                                            readonly property string imageUrl: String(modelData.imageUrl || "")
                                            readonly property bool cardExpanded: root.isItemExpanded(itemKey)

                                            width: imagesCardsCol.width
                                            height: imgCardCol.implicitHeight + 2
                                            color: Theme.bgElevated
                                            border.width: 1
                                            border.color: Theme.borderSubtle
                                            radius: Theme.radiusSm

                                            Column {
                                                id: imgCardCol
                                                anchors.left: parent.left
                                                anchors.right: parent.right
                                                anchors.top: parent.top
                                                anchors.margins: 1

                                                // 卡片头：图片标签 Key + 折叠箭头
                                                Rectangle {
                                                    id: imgHeader
                                                    width: parent.width
                                                    height: 24
                                                    color: imgHeaderMouse.containsMouse ? Theme.bgHover : Theme.bgHeader

                                                    MouseArea {
                                                        id: imgHeaderMouse
                                                        anchors.fill: parent
                                                        hoverEnabled: true
                                                        cursorShape: Qt.PointingHandCursor
                                                        onContainsMouseChanged: {
                                                            TooltipBus.setStatusHint(
                                                                imgHeader,
                                                                containsMouse,
                                                                TooltipBus.text("status.images_card_header")
                                                            )
                                                        }
                                                        Component.onDestruction: TooltipBus.clearStatusHintFor(imgHeader)
                                                        onClicked: root.toggleItemExpanded(imgCard.itemKey)
                                                    }

                                                    Text {
                                                        anchors.left: parent.left
                                                        anchors.leftMargin: Theme.spacingSm
                                                        anchors.right: imgExpandIcon.left
                                                        anchors.rightMargin: Theme.spacingXs
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: imgCard.keyText
                                                        elide: Text.ElideRight
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.fontSizeXs
                                                        font.weight: Font.Medium
                                                        color: Theme.textPrimary
                                                    }

                                                    AppIcon {
                                                        id: imgExpandIcon
                                                        anchors.right: parent.right
                                                        anchors.rightMargin: Theme.spacingSm
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        width: 11
                                                        height: 11
                                                        source: imgCard.cardExpanded
                                                                    ? ":/ui_icons/card_expanded.png"
                                                                    : ":/ui_icons/card_collapsed.png"
                                                        color: Theme.iconDefault
                                                    }
                                                }

                                                // 卡片体：按磁盘路径实时加载的图片内容
                                                Item {
                                                    id: imgBody
                                                    visible: imgCard.cardExpanded
                                                    width: parent.width
                                                    height: imageFrame.height + Theme.spacingSm * 2

                                                    Rectangle {
                                                        id: imageFrame
                                                        anchors.left: parent.left
                                                        anchors.right: parent.right
                                                        anchors.top: parent.top
                                                        anchors.margins: Theme.spacingSm
                                                        height: {
                                                            if (previewImage.status === Image.Ready &&
                                                                previewImage.implicitWidth > 0 &&
                                                                previewImage.implicitHeight > 0) {
                                                                const aspectH = width * previewImage.implicitHeight /
                                                                                previewImage.implicitWidth
                                                                return Math.max(72, Math.min(280, Math.round(aspectH)))
                                                            }
                                                            return 120
                                                        }
                                                        color: Theme.bgBase
                                                        border.width: 1
                                                        border.color: Theme.borderSubtle
                                                        radius: Theme.radiusSm
                                                        clip: true

                                                        Image {
                                                            id: previewImage
                                                            objectName: "imagesPreviewImage"
                                                            anchors.fill: parent
                                                            anchors.margins: 1
                                                            source: imgCard.cardExpanded ? imgCard.imageUrl : ""
                                                            asynchronous: true
                                                            cache: false
                                                            smooth: true
                                                            fillMode: Image.PreserveAspectFit
                                                        }

                                                        Text {
                                                            visible: previewImage.status === Image.Error
                                                            anchors.centerIn: parent
                                                            width: Math.max(80, parent.width - Theme.spacingMd)
                                                            horizontalAlignment: Text.AlignHCenter
                                                            wrapMode: Text.WrapAnywhere
                                                            font.family: Theme.monoFontFamily
                                                            font.pixelSize: 10
                                                            color: Theme.statusWarn
                                                            text: "Image unavailable"
                                                        }

                                                        AppTooltipArea {
                                                            tooltipText: imgCard.filePath
                                                            statusHint: imgCard.filePath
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
            }

            // 空状态提示
            Text {
                visible: AppViewModel.imagesGroupsModel.length === 0
                anchors.centerIn: imagesFlickable
                width: Math.max(120, imagesFlickable.width - Theme.spacingLg)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                lineHeight: 1.4
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                color: Theme.textMuted
                text: AppViewModel.hasPlaybackData
                          ? "No active images within the current decay window."
                          : "Start playback and bind an Images topic in Displays to inspect camera frames."
            }

            // 极简竖向滚动条
            Rectangle {
                visible: imagesFlickable.contentHeight > imagesFlickable.height
                anchors.top: imagesFlickable.top
                anchors.bottom: imagesFlickable.bottom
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
                            imagesFlickable.visibleArea.yPosition * parent.height
                        )
                    )
                    height: Math.max(16, imagesFlickable.visibleArea.heightRatio * parent.height)
                }
            }
        }
    }
}
