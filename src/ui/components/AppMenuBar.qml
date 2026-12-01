import QtQuick

// 自绘跨平台工业风顶栏菜单组件：
// - 纯数据驱动（menus 数组），支持图标/文字顶层菜单、分隔线、禁用态、左侧对勾勾选态与二级级联子菜单；
// - 下拉弹层自动挂载至窗口顶层覆盖层（overlayParent），绝不被工具栏、面板或 OpenGL 视口裁切；
// - 支持桌面端标准菜单交互：点击展开/收起、展开态划过切换顶层菜单、悬停展开二级子菜单、空白处点击与 Esc 收起。
Rectangle {
    id: root

    // 菜单数据模型：[{ id, title?, iconSource?, iconSize?, items: [{ type?, id, label, enabled?, checkable?, checked?, submenu? }] }]
    property var menus: []
    // 弹层挂载父节点（默认挂载到父容器，通常即主窗口根内容项）
    property Item overlayParent: null
    property bool embeddedInTitleBar: false
    property int barHeight: Theme.titleBarHeight
    property int overlayZ: 320
    property int minMenuWidth: 164
    property int maxMenuWidth: 320

    // 当前展开的一级菜单与二级子菜单标识
    property string activeMenuId: ""
    property string activeSubmenuItemId: ""
    property real primaryMenuX: 0
    property real primaryMenuY: 0
    property real submenuAnchorY: 0
    property int primaryMenuWidth: minMenuWidth
    property int subMenuWidth: minMenuWidth

    readonly property bool menuOpen: activeMenuId.length > 0 && activeMenuData !== null
    readonly property var activeMenuData: findMenuById(activeMenuId)
    readonly property var activePrimaryItems: activeMenuData ? (activeMenuData.items || []) : []
    readonly property var activeSubmenuParentItem: findItemById(activePrimaryItems, activeSubmenuItemId)
    readonly property var activeSubmenuItems: (activeSubmenuParentItem && activeSubmenuParentItem.submenu)
                                                  ? activeSubmenuParentItem.submenu
                                                  : []
    readonly property bool submenuOpen: menuOpen && activeSubmenuItems.length > 0
    readonly property alias primaryMenuPanelItem: primaryMenuPanel
    readonly property alias subMenuPanelItem: subMenuPanel

    signal aboutToOpen()
    signal itemTriggered(string itemId)

    implicitWidth: topBarRow.implicitWidth + Theme.spacingSm * 2
    height: visible ? barHeight : 0
    color: embeddedInTitleBar ? "transparent" : Theme.bgSurface
    z: overlayZ + 5

    Component.onCompleted: syncTopMenusModel()

    onVisibleChanged: {
        if (!visible) {
            closeMenu()
        }
    }

    onMenusChanged: {
        syncTopMenusModel()
        if (activeMenuId.length > 0 && !findMenuById(activeMenuId)) {
            closeMenu()
            return
        }
        if (activeSubmenuItemId.length > 0 &&
            !findItemById(activePrimaryItems, activeSubmenuItemId)) {
            activeSubmenuItemId = ""
        }
        if (menuOpen) {
            primaryMenuWidth = measureMenuWidth(activePrimaryItems)
            subMenuWidth = measureMenuWidth(activeSubmenuItems)
        }
    }

    // 持久化顶层菜单项模型：状态高频刷新时原地对比，绝不销毁重建顶层菜单按钮与图标
    ListModel {
        id: topMenusModel
    }

    function syncTopMenusModel() {
        const src = root.menus || []
        let structureSame = (topMenusModel.count === src.length)
        if (structureSame) {
            for (let i = 0; i < src.length; ++i) {
                const cur = topMenusModel.get(i)
                const nextId = (src[i] && src[i].id) ? src[i].id : ""
                if (cur.menuId !== nextId) {
                    structureSame = false
                    break
                }
            }
        }
        if (structureSame) {
            for (let i = 0; i < src.length; ++i) {
                const entry = src[i] || {}
                const cur = topMenusModel.get(i)
                const nextTitle = entry.title || ""
                const nextIcon = entry.iconSource || ""
                const nextIconSize = entry.iconSize || 16
                if (cur.title !== nextTitle) topMenusModel.setProperty(i, "title", nextTitle)
                if (cur.iconSource !== nextIcon) topMenusModel.setProperty(i, "iconSource", nextIcon)
                if (cur.iconSize !== nextIconSize) topMenusModel.setProperty(i, "iconSize", nextIconSize)
            }
        } else {
            topMenusModel.clear()
            for (let i = 0; i < src.length; ++i) {
                const entry = src[i] || {}
                topMenusModel.append({
                    menuId: entry.id || "",
                    title: entry.title || "",
                    iconSource: entry.iconSource || "",
                    iconSize: entry.iconSize || 16
                })
            }
        }
    }

    onActivePrimaryItemsChanged: {
        if (menuOpen) {
            primaryMenuWidth = measureMenuWidth(activePrimaryItems)
        }
    }

    onActiveSubmenuItemsChanged: {
        if (submenuOpen) {
            subMenuWidth = measureMenuWidth(activeSubmenuItems)
        }
    }

    function findMenuById(menuId) {
        if (!menuId || !menus) {
            return null
        }
        for (let i = 0; i < menus.length; ++i) {
            if (menus[i] && menus[i].id === menuId) {
                return menus[i]
            }
        }
        return null
    }

    function findItemById(items, itemId) {
        if (!itemId || !items) {
            return null
        }
        for (let i = 0; i < items.length; ++i) {
            if (items[i] && items[i].id === itemId) {
                return items[i]
            }
        }
        return null
    }

    function measureMenuWidth(items) {
        let maxW = minMenuWidth
        if (!items) {
            return maxW
        }
        for (let i = 0; i < items.length; ++i) {
            const entry = items[i]
            if (!entry || entry.type === "separator") {
                continue
            }
            itemTextMetrics.text = entry.label || ""
            const hasSub = Boolean(entry.submenu && entry.submenu.length > 0)
            // 左侧对勾槽位(24) + 文本宽 + 右侧留白/箭头槽位
            const w = Math.ceil(itemTextMetrics.advanceWidth) + (hasSub ? 52 : 38)
            if (w > maxW) {
                maxW = w
            }
        }
        return Math.min(maxMenuWidth, maxW)
    }

    function openMenuForTrigger(menuId, triggerItem) {
        if (!menuId || !triggerItem) {
            return
        }
        TooltipBus.hideAll()
        if (!menuOpen) {
            aboutToOpen()
        }
        const host = menuOverlay
        const pt = triggerItem.mapToItem(host, 0, root.height)
        const targetMenu = findMenuById(menuId)
        const targetW = measureMenuWidth(targetMenu ? targetMenu.items : [])
        primaryMenuWidth = targetW
        primaryMenuX = Math.max(2, Math.min(host.width - targetW - 2, Math.round(pt.x)))
        primaryMenuY = Math.round(pt.y)
        activeSubmenuItemId = ""
        activeMenuId = menuId
    }

    function toggleMenuForTrigger(menuId, triggerItem) {
        if (activeMenuId === menuId) {
            closeMenu()
        } else {
            openMenuForTrigger(menuId, triggerItem)
        }
    }

    function openSubmenuForRow(itemId, rowItem) {
        if (!itemId || !rowItem) {
            return
        }
        const pt = rowItem.mapToItem(menuOverlay, 0, 0)
        submenuAnchorY = Math.round(pt.y) - 2
        const entry = findItemById(activePrimaryItems, itemId)
        subMenuWidth = measureMenuWidth(entry ? entry.submenu : [])
        activeSubmenuItemId = itemId
    }

    function closeMenu() {
        activeSubmenuItemId = ""
        activeMenuId = ""
    }

    function triggerAction(entry) {
        if (!entry || entry.type === "separator" || entry.type === "section" || entry.enabled === false) {
            return
        }
        const actionId = entry.id || ""
        const shouldClose = !Boolean(entry.keepOpen)
        Qt.callLater(function() {
            if (shouldClose) {
                root.closeMenu()
            }
            if (actionId.length > 0) {
                root.itemTriggered(actionId)
            }
        })
    }

    TextMetrics {
        id: itemTextMetrics
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
    }

    Shortcut {
        enabled: root.menuOpen
        sequence: "Escape"
        context: Qt.WindowShortcut
        onActivated: root.closeMenu()
    }

    // 菜单栏空白区域点击：独立模式下点击右侧空白即收起当前菜单（嵌入标题栏模式由标题栏统一处理拖动/右键/收起）
    MouseArea {
        visible: !root.embeddedInTitleBar
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: {
            if (root.menuOpen) {
                root.closeMenu()
            }
        }
    }

    // 顶部水平菜单项列表
    Row {
        id: topBarRow
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacingSm
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        spacing: 2

        Repeater {
            id: topMenuRepeater
            model: topMenusModel

            Rectangle {
                id: triggerBtn
                required property string menuId
                required property string title
                required property string iconSource
                required property int iconSize
                readonly property bool isIconOnly: iconSource.length > 0 && title.length === 0
                readonly property bool isOpen: root.activeMenuId === menuId
                readonly property bool isHovered: triggerMouse.containsMouse

                objectName: "appMenuBarTrigger_" + menuId
                anchors.verticalCenter: parent.verticalCenter
                height: root.barHeight - 4
                width: isIconOnly
                           ? 30
                           : Math.max(38, Math.ceil(triggerLabel.implicitWidth) + 14)
                radius: Theme.radiusSm
                color: isOpen
                           ? Theme.accentSoft
                           : (isHovered ? Theme.bgHover : "transparent")
                border.width: isOpen ? 1 : 0
                border.color: Theme.borderAccent

                Image {
                    visible: triggerBtn.iconSource.length > 0
                    anchors.centerIn: parent
                    width: Math.min(triggerBtn.iconSize, 16)
                    height: Math.min(triggerBtn.iconSize, 16)
                    source: triggerBtn.iconSource
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }

                Text {
                    id: triggerLabel
                    visible: !triggerBtn.isIconOnly
                    anchors.centerIn: parent
                    text: triggerBtn.title
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    color: Theme.textPrimary
                }

                MouseArea {
                    id: triggerMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor

                    onEntered: {
                        if (root.menuOpen && root.activeMenuId !== triggerBtn.menuId) {
                            root.openMenuForTrigger(triggerBtn.menuId, triggerBtn)
                        }
                    }
                    onPressed: TooltipBus.hideAll()
                    onClicked: root.toggleMenuForTrigger(triggerBtn.menuId, triggerBtn)
                }
            }
        }
    }

    // 底部 1px 硬分隔线（嵌入标题栏模式由外层标题栏绘制通栏底线）
    Rectangle {
        visible: !root.embeddedInTitleBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: Theme.borderSubtle
    }

    // 顶层覆盖层：自动挂载到窗口根节点，承载一级下拉菜单与二级级联子菜单
    Item {
        id: menuOverlay
        objectName: "appMenuBarOverlay"
        parent: root.overlayParent ? root.overlayParent : root.parent
        anchors.fill: parent
        visible: root.menuOpen
        z: root.overlayZ

        // 空白处点击立即收起菜单
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            z: 1
            onClicked: root.closeMenu()
        }

        // 一级下拉菜单面板
        Rectangle {
            id: primaryMenuPanel
            objectName: "appMenuPrimaryPanel"
            z: 2
            visible: root.menuOpen
            x: Math.max(2, Math.min(menuOverlay.width - width - 2, root.primaryMenuX))
            y: Math.max(2, Math.min(menuOverlay.height - height - 2, root.primaryMenuY))
            width: root.primaryMenuWidth
            height: Math.min(Math.max(40, menuOverlay.height - 8), primaryColumn.implicitHeight + 4)
            radius: Theme.radiusSm
            color: Theme.bgElevated
            border.width: 1
            border.color: Theme.borderStrong

            // 防止菜单面板内部空白点击穿透到背景关闭层
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: function(mouse) { mouse.accepted = true }
            }

            Flickable {
                id: primaryFlick
                anchors.fill: parent
                anchors.margins: 2
                contentWidth: width
                contentHeight: primaryColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                Column {
                    id: primaryColumn
                    width: primaryFlick.width
                    spacing: 0

                    Repeater {
                        model: root.activePrimaryItems

                        Item {
                            id: primaryEntryHost
                            required property var modelData
                            readonly property bool isSeparator: modelData.type === "separator"
                            readonly property bool isSection: modelData.type === "section"
                            readonly property bool isEnabled: !isSeparator && !isSection && modelData.enabled !== false
                            readonly property bool hasSubmenu: !isSeparator && !isSection &&
                                                               Boolean(modelData.submenu && modelData.submenu.length > 0)
                            readonly property string itemId: modelData.id || ""
                            readonly property bool isSubmenuOpen: hasSubmenu && root.activeSubmenuItemId === itemId
                            readonly property bool isHighlighted: !isSeparator && !isSection && isEnabled &&
                                                                  (primaryRowMouse.containsMouse || isSubmenuOpen)

                            objectName: isSeparator
                                            ? ""
                                            : (isSection
                                                   ? (itemId.length > 0 ? ("appMenuSection_" + itemId) : "")
                                                   : ("appMenuItem_" + itemId))
                            width: primaryColumn.width
                            height: isSeparator ? 7 : (isSection ? Math.max(20, Theme.menuItemHeight - 4) : Theme.menuItemHeight)

                            // 分隔线条目
                            Rectangle {
                                visible: primaryEntryHost.isSeparator
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.leftMargin: 6
                                anchors.rightMargin: 6
                                anchors.verticalCenter: parent.verticalCenter
                                height: 1
                                color: Theme.borderSubtle
                            }

                            // 不可点击的分组小标题条目
                            Item {
                                visible: primaryEntryHost.isSection
                                anchors.fill: parent

                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 10
                                    anchors.right: parent.right
                                    anchors.rightMargin: 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.verticalCenterOffset: 1
                                    text: primaryEntryHost.modelData.label || ""
                                    elide: Text.ElideRight
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeXs
                                    font.weight: Font.DemiBold
                                    color: Theme.textMuted
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onEntered: root.activeSubmenuItemId = ""
                                    onClicked: function(mouse) { mouse.accepted = true }
                                }
                            }

                            // 常规/勾选/二级子菜单条目
                            Rectangle {
                                visible: !primaryEntryHost.isSeparator && !primaryEntryHost.isSection
                                anchors.fill: parent
                                radius: 1
                                color: primaryEntryHost.isHighlighted ? Theme.bgHover : "transparent"

                                // 左侧对勾槽位
                                Item {
                                    id: primaryCheckSlot
                                    anchors.left: parent.left
                                    anchors.leftMargin: 5
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 16
                                    height: 16

                                    AppIcon {
                                        visible: Boolean(primaryEntryHost.modelData.checked)
                                        anchors.centerIn: parent
                                        width: 11
                                        height: 11
                                        source: ":/ui_icons/checked.png"
                                        color: primaryEntryHost.isEnabled
                                                   ? Theme.accent
                                                   : Theme.iconDisabled
                                    }
                                }

                                // 菜单项文本
                                Text {
                                    anchors.left: primaryCheckSlot.right
                                    anchors.leftMargin: 3
                                    anchors.right: primaryEntryHost.hasSubmenu ? primaryArrowSlot.left : parent.right
                                    anchors.rightMargin: primaryEntryHost.hasSubmenu ? 4 : 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: primaryEntryHost.modelData.label || ""
                                    elide: Text.ElideRight
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm
                                    color: primaryEntryHost.isEnabled
                                               ? Theme.textPrimary
                                               : Theme.textMuted
                                }

                                // 右侧二级子菜单箭头
                                Item {
                                    id: primaryArrowSlot
                                    visible: primaryEntryHost.hasSubmenu
                                    anchors.right: parent.right
                                    anchors.rightMargin: 5
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 12
                                    height: 16

                                    AppIcon {
                                        anchors.centerIn: parent
                                        width: 9
                                        height: 9
                                        source: ":/ui_icons/card_collapsed.png"
                                        color: primaryEntryHost.isEnabled
                                                   ? Theme.textSecondary
                                                   : Theme.iconDisabled
                                    }
                                }

                                MouseArea {
                                    id: primaryRowMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: primaryEntryHost.isEnabled
                                                     ? Qt.PointingHandCursor
                                                     : Qt.ArrowCursor

                                    onEntered: {
                                        if (!primaryEntryHost.isEnabled) {
                                            return
                                        }
                                        if (primaryEntryHost.hasSubmenu) {
                                            root.openSubmenuForRow(primaryEntryHost.itemId, primaryEntryHost)
                                        } else {
                                            root.activeSubmenuItemId = ""
                                        }
                                    }
                                    onClicked: {
                                        if (!primaryEntryHost.isEnabled) {
                                            return
                                        }
                                        if (primaryEntryHost.hasSubmenu) {
                                            root.openSubmenuForRow(primaryEntryHost.itemId, primaryEntryHost)
                                        } else {
                                            root.triggerAction(primaryEntryHost.modelData)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // 二级级联子菜单面板（优先展开在右侧，空间不足时自动向左翻转）
        Rectangle {
            id: subMenuPanel
            objectName: "appMenuSubPanel"
            z: 3
            visible: root.submenuOpen
            readonly property int computedWidth: root.subMenuWidth
            readonly property real rightEdgeX: primaryMenuPanel.x + primaryMenuPanel.width - 2
            readonly property real leftEdgeX: primaryMenuPanel.x - computedWidth + 2
            x: (rightEdgeX + computedWidth <= menuOverlay.width - 4)
                   ? rightEdgeX
                   : Math.max(2, leftEdgeX)
            y: Math.max(2, Math.min(menuOverlay.height - height - 2, root.submenuAnchorY))
            width: computedWidth
            height: Math.min(Math.max(40, menuOverlay.height - 8), subColumn.implicitHeight + 4)
            radius: Theme.radiusSm
            color: Theme.bgElevated
            border.width: 1
            border.color: Theme.borderStrong

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: function(mouse) { mouse.accepted = true }
            }

            Flickable {
                id: subFlick
                anchors.fill: parent
                anchors.margins: 2
                contentWidth: width
                contentHeight: subColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                Column {
                    id: subColumn
                    width: subFlick.width
                    spacing: 0

                    Repeater {
                        model: root.activeSubmenuItems

                        Item {
                            id: subEntryHost
                            required property var modelData
                            readonly property bool isSeparator: modelData.type === "separator"
                            readonly property bool isSection: modelData.type === "section"
                            readonly property bool isEnabled: !isSeparator && !isSection && modelData.enabled !== false
                            readonly property string itemId: modelData.id || ""

                            objectName: isSeparator
                                            ? ""
                                            : (isSection
                                                   ? (itemId.length > 0 ? ("appMenuSection_" + itemId) : "")
                                                   : ("appMenuItem_" + itemId))
                            width: subColumn.width
                            height: isSeparator ? 7 : (isSection ? Math.max(20, Theme.menuItemHeight - 4) : Theme.menuItemHeight)

                            Rectangle {
                                visible: subEntryHost.isSeparator
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.leftMargin: 6
                                anchors.rightMargin: 6
                                anchors.verticalCenter: parent.verticalCenter
                                height: 1
                                color: Theme.borderSubtle
                            }

                            Item {
                                visible: subEntryHost.isSection
                                anchors.fill: parent

                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 10
                                    anchors.right: parent.right
                                    anchors.rightMargin: 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.verticalCenterOffset: 1
                                    text: subEntryHost.modelData.label || ""
                                    elide: Text.ElideRight
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeXs
                                    font.weight: Font.DemiBold
                                    color: Theme.textMuted
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onClicked: function(mouse) { mouse.accepted = true }
                                }
                            }

                            Rectangle {
                                visible: !subEntryHost.isSeparator && !subEntryHost.isSection
                                anchors.fill: parent
                                radius: 1
                                color: (subEntryHost.isEnabled && subRowMouse.containsMouse)
                                           ? Theme.bgHover
                                           : "transparent"

                                Item {
                                    id: subCheckSlot
                                    anchors.left: parent.left
                                    anchors.leftMargin: 5
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 16
                                    height: 16

                                    AppIcon {
                                        visible: Boolean(subEntryHost.modelData.checked)
                                        anchors.centerIn: parent
                                        width: 11
                                        height: 11
                                        source: ":/ui_icons/checked.png"
                                        color: subEntryHost.isEnabled
                                                   ? Theme.accent
                                                   : Theme.iconDisabled
                                    }
                                }

                                Text {
                                    anchors.left: subCheckSlot.right
                                    anchors.leftMargin: 3
                                    anchors.right: parent.right
                                    anchors.rightMargin: 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: subEntryHost.modelData.label || ""
                                    elide: Text.ElideRight
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm
                                    color: subEntryHost.isEnabled
                                               ? Theme.textPrimary
                                               : Theme.textMuted
                                }

                                MouseArea {
                                    id: subRowMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: subEntryHost.isEnabled
                                                     ? Qt.PointingHandCursor
                                                     : Qt.ArrowCursor

                                    onClicked: {
                                        if (subEntryHost.isEnabled) {
                                            root.triggerAction(subEntryHost.modelData)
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
