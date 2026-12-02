import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 统一可停靠/可弹出侧边栏基础组件（Displays、Selection、Details、Images、Logs、Debug 共用）：
// - 停靠态：顶部面板行包含左侧 Float 按钮、居中面板名与右侧 Close 按钮；
// - 浮动态：标准原生系统窗体，无自绘标题栏，仅在窗口内容区第一行单独放置一个 Dock 按钮。
Rectangle {
    id: root

    property string title: ""
    property string windowTitle: ""
    property bool panelVisible: true
    property bool closable: true
    property bool detachable: true
    property bool detached: false
    property bool reorderable: false
    property bool canMoveUp: false
    property bool canMoveDown: false
    property string statusBarDefaultHint: ""
    property int detachedDefaultWidth: 340
    property int detachedDefaultHeight: 560
    property int detachedMinWidth: Theme.minDetachedPanelWidth
    property int detachedMinHeight: Math.max(240, 200 + detachedStatusBarHeight)
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    readonly property int detachedStatusBarHeight: Theme.settingsStatusBarHeight
    readonly property bool isDockedVisible: panelVisible && !detached
    readonly property bool isDockedCard: panelVisible && !detached
    readonly property alias detachedWindowItem: detachedWindow
    readonly property alias contentHostItem: contentHost

    default property alias contentData: contentHost.data

    signal closeRequested()
    signal detachRequested()
    signal docked()
    signal moveUpRequested()
    signal moveDownRequested()

    visible: isDockedVisible
    color: Theme.bgSurface
    radius: isDockedCard ? Theme.dp(6) : 0
    border.width: isDockedCard ? 1 : 0
    border.color: Theme.borderSubtle
    clip: isDockedCard

    // 当业务可见性关闭时自动复位独立窗口标志，确保下次从侧边栏方式打开时默认停靠回边栏
    onPanelVisibleChanged: {
        if (!panelVisible && detached) {
            detachedWindow.closeHostedPopup()
            detached = false
        }
    }

    function floatToWindow() {
        if (!detachable) {
            return
        }
        if (detached) {
            AppViewModel.activateWindow(detachedWindow)
            return
        }
        TooltipBus.hideAll()
        root.detachRequested()
        detachedWindow.width = Math.max(
            root.detachedMinWidth,
            Math.round(root.width > 0 ? root.width : root.detachedDefaultWidth)
        )
        detachedWindow.height = Math.max(
            root.detachedMinHeight,
            Math.round(root.height > 0 ? root.height : root.detachedDefaultHeight) + root.detachedStatusBarHeight
        )
        root.detached = true
    }

    function dockToSidebar() {
        if (!detached) {
            return
        }
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(detachedWindow.contentItem)
        detachedWindow.closeHostedPopup()
        root.detached = false
        root.docked()
    }

    function hidePanel() {
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(detachedWindow.contentItem)
        detachedWindow.closeHostedPopup()
        root.detached = false
        root.closeRequested()
    }

    Column {
        anchors.fill: parent
        anchors.margins: root.isDockedCard ? 1 : 0

        Item {
            id: headerBar
            objectName: "panelHeaderBar"
            width: parent.width
            height: visible ? (Theme.controlHeight + Theme.spacingXs * 2) : 0
            visible: root.title.length > 0

            readonly property bool showHeaderActions: headerHoverHandler.hovered

            HoverHandler {
                id: headerHoverHandler
            }

            Text {
                objectName: "panelHeaderTitleText"
                z: 0
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingXs
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                text: root.title
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                font.weight: Font.Bold
                color: Theme.textPrimary
            }

            // 左侧 Float 按钮遮罩底板（悬浮显示时干净遮挡底层超长标题）
            Rectangle {
                visible: floatBtn.visible
                z: 1
                anchors.fill: floatBtn
                color: Theme.bgSurface
            }

            // 左侧 Float 按钮（仅鼠标悬浮标题行时显示）
            AppButton {
                id: floatBtn
                objectName: "titleBarFloatButton"
                z: 2
                visible: headerBar.showHeaderActions && root.detachable
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                iconSource: ":/ui_icons/outside.png"
                iconSize: Theme.iconSizeXs
                borderless: true
                tooltipText: TooltipBus.text("panel.float")
                onClicked: root.floatToWindow()
            }

            // 右侧操作按钮遮罩底板（悬浮显示时干净遮挡底层超长标题）
            Rectangle {
                visible: moveUpBtn.visible || moveDownBtn.visible || closeBtn.visible
                z: 1
                anchors.top: closeBtn.visible ? closeBtn.top : (moveDownBtn.visible ? moveDownBtn.top : moveUpBtn.top)
                anchors.bottom: closeBtn.visible ? closeBtn.bottom : (moveDownBtn.visible ? moveDownBtn.bottom : moveUpBtn.bottom)
                anchors.left: moveUpBtn.visible ? moveUpBtn.left : (moveDownBtn.visible ? moveDownBtn.left : closeBtn.left)
                anchors.right: closeBtn.visible ? closeBtn.right : (moveDownBtn.visible ? moveDownBtn.right : moveUpBtn.right)
                color: Theme.bgSurface
            }

            // 右侧上移按钮（位于下移按钮与关闭按钮左侧，仅鼠标悬浮标题行时显示）
            AppButton {
                id: moveUpBtn
                objectName: "titleBarMoveUpButton"
                z: 2
                visible: headerBar.showHeaderActions && root.reorderable
                enabledState: root.canMoveUp
                anchors.right: moveDownBtn.visible
                                   ? moveDownBtn.left
                                   : (closeBtn.visible ? closeBtn.left : parent.right)
                anchors.rightMargin: (moveDownBtn.visible || closeBtn.visible) ? 2 : Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                iconSource: ":/ui_icons/up.png"
                iconSize: Theme.iconSizeXs
                borderless: true
                tooltipText: TooltipBus.text("panel.move_up")
                onClicked: root.moveUpRequested()
            }

            // 右侧下移按钮（位于关闭按钮左侧，仅鼠标悬浮标题行时显示）
            AppButton {
                id: moveDownBtn
                objectName: "titleBarMoveDownButton"
                z: 2
                visible: headerBar.showHeaderActions && root.reorderable
                enabledState: root.canMoveDown
                anchors.right: closeBtn.visible ? closeBtn.left : parent.right
                anchors.rightMargin: closeBtn.visible ? 2 : Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                iconSource: ":/ui_icons/down.png"
                iconSize: Theme.iconSizeXs
                borderless: true
                tooltipText: TooltipBus.text("panel.move_down")
                onClicked: root.moveDownRequested()
            }

            // 右侧 Close 按钮（仅鼠标悬浮标题行时显示）
            AppButton {
                id: closeBtn
                objectName: "titleBarCloseButton"
                z: 2
                visible: headerBar.showHeaderActions && root.closable
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                iconSource: ":/ui_icons/close.png"
                iconSize: Theme.dp(11)
                borderless: true
                tooltipText: I18n.tr("common.close")
                onClicked: root.closeRequested()
            }
        }

        Item {
            id: dockedBody
            width: parent.width
            height: parent.height - headerBar.height
        }
    }

    // 共享内容宿主：停靠态挂在 dockedBody，弹出态平滑重挂至 detachedBody，完整保留状态与绑定
    Item {
        id: contentHost
        parent: (root.panelVisible && root.detached) ? detachedBody : dockedBody
        anchors.fill: parent
    }

    // 非模态独立浮动窗口（标准原生系统窗体，无自绘标题栏，第一行单独放置 Dock 按钮）
    Window {
        id: detachedWindow
        objectName: root.objectName.length > 0 ? (root.objectName + "DetachedWindow") : "panelDetachedWindow"

        property bool popupOpen: false
        property string activePopupTag: ""
        property real popupX: 0
        property real popupY: 0
        property real popupAnchorTopY: 0
        property bool popupOpenUpward: false
        property int popupWidth: 140
        property bool popupMultiSelect: false
        property bool popupDeletable: false
        property var popupItems: []
        property var popupSelectCallback: null
        property var popupDeleteCallback: null

        width: root.detachedDefaultWidth
        height: root.detachedDefaultHeight
        minimumWidth: Math.min(Math.round(root.detachedMinWidth * Theme.canvasScale), 1200)
        minimumHeight: Math.min(Math.round(root.detachedMinHeight * Theme.canvasScale), 760)
        title: root.windowTitle.length > 0 ? root.windowTitle : root.title
        color: Theme.bgBase
        modality: Qt.NonModal
        flags: Qt.Window
        visible: root.panelVisible && root.detached

        function closeHostedPopup() {
            popupOpen = false
            activePopupTag = ""
            popupDeletable = false
            popupSelectCallback = null
            popupDeleteCallback = null
        }

        function openHostedPopup(tag, anchorItem, items, callback, multiSelect, minWidth, deletable, deleteCallback) {
            if (popupOpen && activePopupTag === tag) {
                closeHostedPopup()
                return
            }

            const w = Math.max(minWidth || 0, Math.round(anchorItem.width))
            const actualHeight = items.length > 0 ? Math.min(260, items.length * 24 + 4) : 4
            const bottomPt = anchorItem.mapToItem(detachedPopupOverlay, 0, anchorItem.height)
            const topPt = anchorItem.mapToItem(detachedPopupOverlay, 0, 0)

            popupX = Math.max(2, Math.min(detachedPopupOverlay.width - w - 2, bottomPt.x))
            popupAnchorTopY = topPt.y
            if (bottomPt.y + 1 + actualHeight <= detachedPopupOverlay.height - 4) {
                popupOpenUpward = false
                popupY = bottomPt.y + 1
            } else {
                popupOpenUpward = true
                popupY = Math.max(2, topPt.y - actualHeight - 1)
            }

            popupWidth = w
            popupMultiSelect = Boolean(multiSelect)
            popupDeletable = Boolean(deletable)
            popupItems = items
            popupSelectCallback = callback
            popupDeleteCallback = deleteCallback || null
            activePopupTag = tag
            popupOpen = true
        }

        function openHostedContextMenu(tag, anchorItem, localX, localY, items, callback, menuWidth) {
            const pt = anchorItem.mapToItem(detachedPopupOverlay, localX, localY)
            const w = menuWidth || 136
            const actualHeight = items.length > 0 ? Math.min(260, items.length * 24 + 4) : 4
            popupX = Math.max(2, Math.min(detachedPopupOverlay.width - w - 2, pt.x))
            popupOpenUpward = false
            popupY = Math.max(2, Math.min(detachedPopupOverlay.height - actualHeight - 2, pt.y))
            popupWidth = w
            popupMultiSelect = false
            popupDeletable = false
            popupItems = items
            popupSelectCallback = callback
            popupDeleteCallback = null
            activePopupTag = tag
            popupOpen = true
        }

        onVisibleChanged: {
            TooltipBus.hideAll()
            TooltipBus.clearStatusHintForRoot(detachedWindow.contentItem)
            closeHostedPopup()
        }

        onClosing: function(closeEvent) {
            void closeEvent
            TooltipBus.hideAll()
            TooltipBus.clearStatusHintForRoot(detachedWindow.contentItem)
            closeHostedPopup()
            if (root.detached) {
                root.detached = false
                root.closeRequested()
            }
        }

        Item {
            id: detachedWindowRoot
            width: parent.width / Theme.canvasScale
            height: parent.height / Theme.canvasScale
            scale: Theme.canvasScale
            transformOrigin: Item.TopLeft

            Rectangle {
                id: detachedCard
                objectName: "detachedPanelCard"
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: detachedStatusBar.top
                anchors.leftMargin: Theme.spacingXs
                anchors.rightMargin: Theme.spacingXs
                anchors.topMargin: Theme.spacingXs
                anchors.bottomMargin: 0
                radius: Theme.dp(6)
                color: Theme.bgSurface
                border.width: 1
                border.color: Theme.borderSubtle
                clip: true

                Item {
                    anchors.fill: parent
                    anchors.margins: 1

            // 窗口第一行：与停靠模式保持一致（无额外背景色，左侧 Dock 按钮 + 中间居中标题文本）
            Item {
                id: detachedDockRow
                objectName: "detachedDockActionRow"
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: Theme.controlHeight + Theme.spacingXs * 2

                AppButton {
                    id: dockBtn
                    objectName: "titleBarDockButton"
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.spacingXs
                    anchors.verticalCenter: parent.verticalCenter
                    iconSource: ":/ui_icons/inside.png"
                    iconSize: Theme.iconSizeXs
                    borderless: true
                    tooltipText: TooltipBus.text("panel.dock")
                    onClicked: root.dockToSidebar()
                }

                Text {
                    objectName: "detachedWindowHeaderTitleText"
                    anchors.left: parent.left
                    anchors.leftMargin: dockBtn.width + Theme.spacingXs + 6
                    anchors.right: parent.right
                    anchors.rightMargin: dockBtn.width + Theme.spacingXs + 6
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    text: detachedWindow.title
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    font.weight: Font.Bold
                    color: Theme.textPrimary
                }
            }

            Item {
                id: detachedBody
                anchors.top: detachedDockRow.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                property var hostedWindowRef: detachedWindow
            }
                }
            }

            // 独立窗口底部统一 3 行实时操作提示状态栏（永久默认开启，0ms 响应本窗口内悬浮）
            Rectangle {
                id: detachedStatusBar
                objectName: "detachedPanelStatusBar"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: root.detachedStatusBarHeight
                color: Theme.bgBase

                readonly property string liveHint: TooltipBus.statusHintFor(detachedWindow.contentItem)

                Text {
                    id: detachedStatusText
                    objectName: "detachedPanelStatusText"
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spacingMd
                    anchors.rightMargin: Theme.spacingMd
                    anchors.topMargin: Theme.spacingSm
                    anchors.bottomMargin: Theme.spacingSm
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    lineHeight: 1.35
                    text: detachedStatusBar.liveHint.length > 0
                              ? detachedStatusBar.liveHint
                              : root.statusBarDefaultHint
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                    color: detachedStatusBar.liveHint.length > 0
                               ? Theme.textPrimary
                               : Theme.textMuted
                }
            }

        // 独立窗口内顶层弹出菜单层（确保弹出态下的所有下拉与右键菜单零裁切）
        Item {
            id: detachedPopupOverlay
            anchors.fill: parent
            visible: detachedWindow.popupOpen
            z: 300

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: detachedWindow.closeHostedPopup()
                onWheel: function(wheel) {
                    wheel.accepted = true
                }
            }

            AppPopupMenu {
                id: detachedPopupMenu
                z: 2
                visible: detachedWindow.popupOpen
                x: detachedWindow.popupX
                y: detachedWindow.popupOpenUpward
                       ? Math.max(2, detachedWindow.popupAnchorTopY - height - 1)
                       : detachedWindow.popupY
                menuWidth: detachedWindow.popupWidth
                maxMenuHeight: 260
                multiSelect: detachedWindow.popupMultiSelect
                deletable: detachedWindow.popupDeletable
                multiline: detachedWindow.popupDeletable
                items: detachedWindow.popupItems
                onItemTriggered: function(itemId) {
                    const cb = detachedWindow.popupSelectCallback
                    if (cb) {
                        cb(itemId)
                    }
                }
                onItemDeleteRequested: function(itemId) {
                    const cb = detachedWindow.popupDeleteCallback
                    if (cb) {
                        cb(itemId)
                    }
                }
                onCloseRequested: detachedWindow.closeHostedPopup()
            }
        }

        AppTooltipLayer {
            anchors.fill: parent
        }

        UiDebugOverlay {
            anchors.fill: parent
            active: detachedWindow.visible && root.uiDebugActive
            showLabels: root.uiDebugShowLabels
            targetRoot: detachedBody
            extraRoots: detachedWindow.popupOpen ? [detachedPopupMenu] : []
        }
        }
    }
}
