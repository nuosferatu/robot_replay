import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 工作区独立参数配置模态窗口（标准原生系统窗体）：
// - 内容完全由当前工作区的 C++ ConfigSchema 动态驱动，config.json 仅负责保存纯数据键值；
// - 支持 Checkbox、Dropdown（含内置顶层防裁切弹出菜单）、Radio、TextInput 四类控件及同组条件显隐；
// - 底部内置 3 行实时状态栏展示当前悬浮参数的完整说明。
Window {
    id: configWindow
    objectName: "configWindow"

    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true
    property var collapsedGroupMap: ({})

    function isGroupExpanded(groupName) {
        return !Boolean(collapsedGroupMap[groupName])
    }

    function toggleGroupExpanded(groupName) {
        closePopup()
        let next = {}
        for (let k in collapsedGroupMap) {
            next[k] = collapsedGroupMap[k]
        }
        next[groupName] = !Boolean(collapsedGroupMap[groupName])
        collapsedGroupMap = next
    }

    readonly property int contentPadding: Theme.spacingMd
    readonly property int rowWidth: Theme.configRowWidth
    readonly property int controlColWidth: Theme.configControlWidth
    property real customLabelRatio: -1
    readonly property int statusBarHeight: Theme.settingsStatusBarHeight
    readonly property int targetWidth: rowWidth + contentPadding * 2
    readonly property int maxWindowHeight: Theme.dp(600)
    readonly property int targetHeight: Math.min(
        maxWindowHeight,
        Math.max(180, contentColumn.implicitHeight + contentPadding * 2 + statusBarHeight)
    )

    // 窗口内顶层下拉菜单托管状态，确保下拉列表不被 Flickable 裁切
    property bool popupOpen: false
    property string activePopupTag: ""
    property real popupX: 0
    property real popupY: 0
    property real popupAnchorTopY: 0
    property bool popupOpenUpward: false
    property int popupWidth: Theme.configControlWidth
    property var popupItems: []
    property var popupSelectCallback: null

    width: targetWidth
    height: targetHeight
    minimumWidth: targetWidth
    minimumHeight: Math.min(260, targetHeight)

    title: I18n.tr("config.title_prefix") + AppViewModel.activeWorkspace
    color: Theme.bgSurface
    modality: Qt.ApplicationModal
    flags: Qt.Window
    visible: AppViewModel.configWindowOpen

    function closePopup() {
        popupOpen = false
        activePopupTag = ""
        popupSelectCallback = null
    }

    function openDropdownPopup(tag, anchorItem, options, currentVal, onSelect) {
        if (popupOpen && activePopupTag === tag) {
            closePopup()
            return
        }

        let items = []
        for (let i = 0; i < options.length; ++i) {
            const opt = options[i]
            items.push({ id: opt, label: I18n.configOptionLabel(opt), checked: opt === currentVal })
        }

        const w = Math.max(120, Math.round(anchorItem.width))
        const actualHeight = items.length > 0 ? Math.min(240, items.length * Theme.menuItemHeight + 4) : 4
        const bottomPt = anchorItem.mapToItem(configPopupOverlay, 0, anchorItem.height)
        const topPt = anchorItem.mapToItem(configPopupOverlay, 0, 0)

        popupX = Math.max(2, Math.min(configPopupOverlay.width - w - 2, bottomPt.x))
        popupAnchorTopY = topPt.y
        if (bottomPt.y + 1 + actualHeight <= configPopupOverlay.height - 4) {
            popupOpenUpward = false
            popupY = bottomPt.y + 1
        } else {
            popupOpenUpward = true
            popupY = Math.max(2, topPt.y - actualHeight - 1)
        }

        popupWidth = w
        popupItems = items
        popupSelectCallback = onSelect
        activePopupTag = tag
        popupOpen = true
    }

    onVisibleChanged: {
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(configWindow.contentItem)
        closePopup()
    }

    onClosing: function(closeEvent) {
        void closeEvent
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(configWindow.contentItem)
        closePopup()
        if (AppViewModel.configWindowOpen) {
            AppViewModel.setConfigWindowOpen(false)
        }
    }

    Item {
        id: configWindowRoot
        anchors.fill: parent

        Flickable {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: configStatusBar.top
            anchors.margins: configWindow.contentPadding
            contentWidth: width
        contentHeight: contentColumn.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: contentColumn
            objectName: "configContent"
            width: parent.width
            spacing: Theme.spacingMd

            Repeater {
                model: AppViewModel.workspaceConfigGroups

                Column {
                    id: groupBlock
                    required property var modelData
                    readonly property string groupName: String(groupBlock.modelData.groupName || "")
                    readonly property bool groupExpanded: configWindow.isGroupExpanded(groupName)
                    readonly property bool hasAdjustableControl: {
                        const list = groupBlock.modelData.items || []
                        for (let i = 0; i < list.length; ++i) {
                            const entry = list[i]
                            if (entry && entry.visible !== false && (entry.widget || "checkbox") !== "checkbox") {
                                return true
                            }
                        }
                        return false
                    }
                    width: parent.width
                    spacing: Theme.spacingXs

                    // 第一层分组标题栏：支持点击折叠/展开（与 Details / Images 分组样式一致）
                    Rectangle {
                        width: parent.width
                        height: Theme.controlHeight
                        radius: Theme.radiusSm
                        color: groupHeaderMouse.containsMouse ? Theme.bgHover : Theme.bgBase
                        border.width: 1
                        border.color: Theme.borderSubtle

                        MouseArea {
                            id: groupHeaderMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: configWindow.toggleGroupExpanded(groupBlock.groupName)
                        }

                        Text {
                            objectName: "configGroupHeader_" + groupBlock.groupName
                            anchors.left: parent.left
                            anchors.leftMargin: Theme.spacingSm
                            anchors.right: groupExpandIcon.left
                            anchors.rightMargin: Theme.spacingXs
                            anchors.verticalCenter: parent.verticalCenter
                            elide: Text.ElideRight
                            text: I18n.configGroupTitle(
                                      groupBlock.groupName,
                                      groupBlock.modelData.title || groupBlock.groupName
                                  )
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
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
                            source: groupBlock.groupExpanded
                                        ? ":/ui_icons/card_expanded.png"
                                        : ":/ui_icons/card_collapsed.png"
                            color: Theme.iconDefault
                        }
                    }

                    // 第二层参数条目：相对分组标题向右缩进并辅以 1px 竖向层级引导线，按 C++ Schema 动态渲染控件
                    Item {
                        id: groupItemsContainer
                        visible: groupBlock.groupExpanded
                        width: parent.width
                        height: groupItemsCol.implicitHeight

                        readonly property int innerWidth: Math.max(1, groupItemsCol.width)
                        readonly property int minLabelColWidth: Theme.dp(72)
                        readonly property int minControlColWidth: Theme.dp(120)
                        readonly property int maxLabelColWidth: Math.max(minLabelColWidth, innerWidth - minControlColWidth)
                        readonly property int labelColWidth: Math.max(
                            minLabelColWidth,
                            Math.min(
                                maxLabelColWidth,
                                configWindow.customLabelRatio >= 0
                                    ? Math.round(innerWidth * configWindow.customLabelRatio)
                                    : (innerWidth - configWindow.controlColWidth)
                            )
                        )
                        readonly property int controlColWidth: Math.max(minControlColWidth, innerWidth - labelColWidth)

                        Rectangle {
                            x: 5
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            width: 1
                            color: Theme.borderSubtle
                        }

                        Column {
                            id: groupItemsCol
                            x: 12
                            width: Math.max(0, parent.width - 12)
                            spacing: 3

                        Repeater {
                            model: groupBlock.modelData.items

                            Item {
                                id: paramRow
                                required property var modelData
                                readonly property string widgetKind: paramRow.modelData.widget || "checkbox"
                                readonly property string popupTag: groupBlock.modelData.groupName + "." + paramRow.modelData.key
                                // 参数详细说明优先从外部多语言 tooltips 词典读取（config.<group>.<key>），其次回退 Schema 文本，实时展示在底部状态栏
                                readonly property string catalogHint: TooltipBus.text("config." + groupBlock.modelData.groupName + "." + paramRow.modelData.key)
                                readonly property string resolvedHint: catalogHint.length > 0
                                                                           ? catalogHint
                                                                           : (paramRow.modelData.tooltip || "")
                                readonly property string resolvedLabel: I18n.configFieldLabel(
                                                                            groupBlock.modelData.groupName,
                                                                            paramRow.modelData.key,
                                                                            paramRow.modelData.label || paramRow.modelData.key
                                                                        )
                                objectName: "configItem_" + groupBlock.modelData.groupName + "_" + paramRow.modelData.key
                                visible: paramRow.modelData.visible !== false
                                width: parent.width
                                height: visible ? Math.max(Theme.controlHeight, Theme.cardHeaderHeight + 2) : 0

                                AppTooltipArea {
                                    statusHint: paramRow.resolvedHint
                                }

                                // 1) Checkbox 布尔开关行（整行可点击，左标签、右工业风方框）
                                Item {
                                    anchors.fill: parent
                                    visible: paramRow.widgetKind === "checkbox"

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: Theme.radiusSm
                                        color: checkRowMouse.containsMouse ? Theme.bgHover : "transparent"
                                    }

                                    Text {
                                        anchors.left: parent.left
                                        anchors.leftMargin: Theme.spacingXs
                                        anchors.right: checkBoxRect.left
                                        anchors.rightMargin: Theme.spacingSm
                                        anchors.verticalCenter: parent.verticalCenter
                                        elide: Text.ElideRight
                                        text: paramRow.resolvedLabel
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeSm
                                        color: Boolean(paramRow.modelData.value)
                                                   ? Theme.textPrimary
                                                   : Theme.textSecondary
                                    }

                                    Rectangle {
                                        id: checkBoxRect
                                        objectName: "configCheckbox"
                                        width: Theme.checkboxSize
                                        height: Theme.checkboxSize
                                        radius: 1
                                        anchors.right: parent.right
                                        anchors.rightMargin: Theme.spacingXs
                                        anchors.verticalCenter: parent.verticalCenter
                                        color: Theme.bgBase
                                        border.width: 1
                                        border.color: Boolean(paramRow.modelData.value)
                                                          ? Theme.borderAccent
                                                          : Theme.borderStrong

                                        Rectangle {
                                            anchors.fill: parent
                                            anchors.margins: 2
                                            visible: Boolean(paramRow.modelData.value)
                                            color: Theme.accent
                                        }
                                    }

                                    MouseArea {
                                        id: checkRowMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onContainsMouseChanged: {
                                            TooltipBus.setStatusHint(paramRow, containsMouse, paramRow.resolvedHint)
                                        }
                                        onClicked: {
                                            AppViewModel.setWorkspaceConfigValue(
                                                groupBlock.modelData.groupName,
                                                paramRow.modelData.key,
                                                !Boolean(paramRow.modelData.value)
                                            )
                                        }
                                    }
                                }

                                // 2) Dropdown 下拉单选行（左标签、右 AppDropdown）
                                Item {
                                    anchors.fill: parent
                                    visible: paramRow.widgetKind === "dropdown"

                                    Text {
                                        anchors.left: parent.left
                                        anchors.leftMargin: Theme.spacingXs
                                        anchors.right: fieldDropdown.left
                                        anchors.rightMargin: Theme.spacingSm
                                        anchors.verticalCenter: parent.verticalCenter
                                        elide: Text.ElideRight
                                        text: paramRow.resolvedLabel
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeSm
                                        color: Theme.textPrimary
                                    }

                                    AppDropdown {
                                        id: fieldDropdown
                                        objectName: "configDropdown_" + groupBlock.modelData.groupName + "_" + paramRow.modelData.key
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: groupItemsContainer.controlColWidth
                                        currentValue: paramRow.modelData.value !== undefined
                                                          ? paramRow.modelData.value.toString()
                                                          : ""
                                        displayTextOverride: paramRow.modelData.value !== undefined
                                                                 ? I18n.configOptionLabel(paramRow.modelData.value.toString())
                                                                 : ""
                                        statusHint: paramRow.resolvedHint
                                        externalPopup: true
                                        expanded: configWindow.popupOpen &&
                                                  configWindow.activePopupTag === paramRow.popupTag
                                        onToggleRequested: {
                                            const gName = groupBlock.modelData.groupName
                                            const fKey = paramRow.modelData.key
                                            const opts = paramRow.modelData.options || []
                                            const cur = fieldDropdown.currentValue
                                            configWindow.openDropdownPopup(
                                                paramRow.popupTag,
                                                fieldDropdown,
                                                opts,
                                                cur,
                                                function(selected) {
                                                    AppViewModel.setWorkspaceConfigValue(gName, fKey, selected)
                                                }
                                            )
                                        }
                                    }
                                }

                                // 3) Radio 单选按钮组行（左标签、右水平选项按钮组）
                                Item {
                                    anchors.fill: parent
                                    visible: paramRow.widgetKind === "radio"

                                    Text {
                                        anchors.left: parent.left
                                        anchors.leftMargin: Theme.spacingXs
                                        anchors.right: radioRow.left
                                        anchors.rightMargin: Theme.spacingSm
                                        anchors.verticalCenter: parent.verticalCenter
                                        elide: Text.ElideRight
                                        text: paramRow.resolvedLabel
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeSm
                                        color: Theme.textPrimary
                                    }

                                    AppRadioGroup {
                                        id: radioRow
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: groupItemsContainer.controlColWidth
                                        equalWidth: true
                                        horizontalPadding: 6
                                        statusHint: paramRow.resolvedHint
                                        options: {
                                            void I18n.language
                                            const raw = paramRow.modelData.options || []
                                            let mapped = []
                                            for (let i = 0; i < raw.length; ++i) {
                                                const v = String(raw[i])
                                                mapped.push({ value: v, label: I18n.configOptionLabel(v) })
                                            }
                                            return mapped
                                        }
                                        currentValue: paramRow.modelData.value !== undefined
                                                          ? paramRow.modelData.value.toString()
                                                          : ""
                                        onSelected: function(val) {
                                            AppViewModel.setWorkspaceConfigValue(
                                                groupBlock.modelData.groupName,
                                                paramRow.modelData.key,
                                                val
                                            )
                                        }
                                    }
                                }

                                // 4) TextInput 文本/数值编辑框行（左标签、右 AppTextField，提交后走 C++ 校验）
                                Item {
                                    anchors.fill: parent
                                    visible: paramRow.widgetKind === "text_input"

                                    Text {
                                        anchors.left: parent.left
                                        anchors.leftMargin: Theme.spacingXs
                                        anchors.right: fieldInput.left
                                        anchors.rightMargin: Theme.spacingSm
                                        anchors.verticalCenter: parent.verticalCenter
                                        elide: Text.ElideRight
                                        text: paramRow.resolvedLabel
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeSm
                                        color: Theme.textPrimary
                                    }

                                    AppTextField {
                                        id: fieldInput
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: groupItemsContainer.controlColWidth
                                        statusHint: paramRow.resolvedHint
                                        text: paramRow.modelData.value !== undefined
                                                  ? paramRow.modelData.value.toString()
                                                  : ""
                                        onEditingCommitted: function(nextVal) {
                                            AppViewModel.setWorkspaceConfigValue(
                                                groupBlock.modelData.groupName,
                                                paramRow.modelData.key,
                                                nextVal
                                            )
                                        }
                                    }
                                }
                            }
                        }
                    }

                        // 贯穿该分组所有配置项的可调整隐藏分割线（仅对含下拉/单选/输入框的分组启用）
                        Item {
                            id: groupLabelDivider
                            objectName: "configGroupLabelDivider_" + groupBlock.groupName
                            visible: groupBlock.hasAdjustableControl
                            x: groupItemsCol.x + groupItemsContainer.labelColWidth - Math.max(3, Math.floor(Theme.spacingSm / 2))
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            width: 1
                            z: 10

                            Rectangle {
                                objectName: "configGroupLabelDividerHighlight"
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: (groupLabelDividerMouse.containsMouse || groupLabelDividerMouse.pressed) ? 3 : 1
                                color: (groupLabelDividerMouse.containsMouse || groupLabelDividerMouse.pressed)
                                           ? Theme.borderAccent
                                           : "transparent"
                            }

                            MouseArea {
                                id: groupLabelDividerMouse
                                objectName: "configGroupLabelDividerMouse_" + groupBlock.groupName
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: 6
                                acceptedButtons: Qt.LeftButton
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: Qt.SplitHCursor

                                property real pressLocalX: 0
                                property int startLabelWidth: 0

                                onPressed: function(mouse) {
                                    configWindow.closePopup()
                                    TooltipBus.hideAll()
                                    pressLocalX = mapToItem(groupItemsCol, mouse.x, 0).x
                                    startLabelWidth = groupItemsContainer.labelColWidth
                                }

                                onPositionChanged: function(mouse) {
                                    if (!pressed) {
                                        return
                                    }
                                    const curX = mapToItem(groupItemsCol, mouse.x, 0).x
                                    const nextWidth = Math.max(
                                        groupItemsContainer.minLabelColWidth,
                                        Math.min(groupItemsContainer.maxLabelColWidth, Math.round(startLabelWidth + (curX - pressLocalX)))
                                    )
                                    configWindow.customLabelRatio = nextWidth / Math.max(1, groupItemsContainer.innerWidth)
                                }
                            }
                        }
                    }
                }
            }

            Text {
                visible: AppViewModel.workspaceConfigGroups.length === 0
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: I18n.tr("config.empty")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textMuted
            }
        }
    }

    // 底部 4 行实时详细说明状态栏（0ms 响应鼠标悬浮）
    Rectangle {
        id: configStatusBar
        objectName: "configStatusBar"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: configWindow.statusBarHeight
        color: Theme.bgHeader

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.borderSubtle
        }

        readonly property string liveHint: TooltipBus.statusHintFor(configWindow.contentItem)

        Text {
            id: configStatusText
            objectName: "configStatusText"
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingMd
            anchors.rightMargin: Theme.spacingMd
            anchors.topMargin: Theme.spacingSm
            anchors.bottomMargin: Theme.spacingSm
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            lineHeight: 1.35
            text: configStatusBar.liveHint.length > 0
                      ? configStatusBar.liveHint
                      : TooltipBus.text("config.default_hint")
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
            color: configStatusBar.liveHint.length > 0
                       ? Theme.textPrimary
                       : Theme.textMuted
        }
    }
    }

    // 窗口内顶层下拉弹出菜单层
    Item {
        id: configPopupOverlay
        anchors.fill: parent
        visible: configWindow.popupOpen
        z: 200

        MouseArea {
            anchors.fill: parent
            onClicked: configWindow.closePopup()
            onWheel: function(wheel) {
                wheel.accepted = true
            }
        }

        AppPopupMenu {
            id: configPopupMenu
            objectName: "configPopupMenu"
            z: 2
            visible: configWindow.popupOpen
            x: configWindow.popupX
            y: configWindow.popupOpenUpward
                   ? Math.max(2, configWindow.popupAnchorTopY - height - 1)
                   : configWindow.popupY
            menuWidth: configWindow.popupWidth
            maxMenuHeight: 240
            items: configWindow.popupItems
            onItemTriggered: function(itemId) {
                const cb = configWindow.popupSelectCallback
                if (cb) {
                    cb(itemId)
                }
            }
            onCloseRequested: configWindow.closePopup()
        }
    }

    // 独立窗口内点击穿透悬浮提示层（仅用于下拉菜单超长选项的内容展开）
    AppTooltipLayer {
        anchors.fill: parent
    }

    // 独立窗口内点击穿透 UI 布局调试叠加层（同步覆盖动态配置项与内置下拉菜单）
    UiDebugOverlay {
        id: configUiDebugOverlay
        objectName: "configUiDebugOverlay"
        anchors.fill: parent
        active: configWindow.visible && configWindow.uiDebugActive
        showLabels: configWindow.uiDebugShowLabels
        targetRoot: contentColumn
        extraRoots: configWindow.popupOpen ? [configPopupMenu] : []
    }
}
