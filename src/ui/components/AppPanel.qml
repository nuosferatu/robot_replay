import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 统一可停靠/可弹出侧边栏基础组件（LAYERS、LOGS、DEBUG & PROBE 共用）：
// - 停靠态：直角、1px 硬分隔线、居中标题，右上角内置“独立窗口弹出”与“关闭”按钮；
// - 独立窗口态：点击弹出按钮后将内容平滑迁移至非模态系统标题栏独立窗口（含最小化/最大化/关闭按钮），
//   关闭独立窗口时发出 closeRequested 并自动复位 detached=false，下次从 View 菜单重新打开即恢复停靠。
Rectangle {
    id: root

    property string title: ""
    property string windowTitle: ""
    property bool panelVisible: true
    property bool closable: true
    property bool detachable: true
    property bool detached: false
    property bool statusBarVisible: true
    property string statusBarDefaultHint: ""
    property string closeTooltipText: TooltipBus.text("panel.close")
    property string floatTooltipText: TooltipBus.text("panel.float")
    property int detachedDefaultWidth: 340
    property int detachedDefaultHeight: 560
    property int detachedMinWidth: 240
    property int detachedMinHeight: 240
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    readonly property int detachedStatusBarHeight: 60
    readonly property bool isDockedVisible: panelVisible && !detached
    readonly property alias detachedWindowItem: detachedWindow
    readonly property alias contentHostItem: contentHost

    default property alias contentData: contentHost.data

    signal closeRequested()
    signal detachRequested()

    visible: isDockedVisible
    color: Theme.bgSurface
    radius: 0

    // 当业务可见性关闭时自动复位独立窗口标志，确保下次从侧边栏方式打开时默认停靠回边栏
    onPanelVisibleChanged: {
        if (!panelVisible && detached) {
            detachedWindow.closeHostedPopup()
            detached = false
        }
    }

    onWindowTitleChanged: {
        if (detachedWindow.visible) {
            AppViewModel.configureWindow(detachedWindow, false)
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
            Math.round(root.height > 0 ? root.height : root.detachedDefaultHeight)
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
    }

    Component.onDestruction: {
        AppViewModel.unregisterFloatingWindowTitlebarMenu(detachedWindow)
    }

    Column {
        anchors.fill: parent

        Rectangle {
            width: parent.width
            height: Theme.panelHeaderHeight
            visible: root.title.length > 0
            color: Theme.bgHeader

            // 严格水平居中的面板标题
            Text {
                anchors.centerIn: parent
                text: root.title
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                font.weight: Font.DemiBold
                font.letterSpacing: 0.4
                color: Theme.textSecondary
            }

            // 关闭按钮左侧：弹出为独立系统窗口按钮
            Rectangle {
                id: detachButton
                objectName: "panelDetachButton"
                visible: root.detachable
                width: 18
                height: 18
                radius: Theme.radiusSm
                anchors.right: root.closable ? closeButton.left : parent.right
                anchors.rightMargin: root.closable ? 2 : Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                color: {
                    if (detachMouse.pressed) {
                        return Theme.bgPressed
                    }
                    return detachMouse.containsMouse ? Theme.bgHover : "transparent"
                }

                AppIcon {
                    anchors.centerIn: parent
                    width: 11
                    height: 11
                    source: ":/ui_icons/outside.png"
                    color: Theme.iconDefault
                    overlayColor: {
                        if (detachMouse.pressed) {
                            return Theme.iconPressedOverlay
                        }
                        if (detachMouse.containsMouse) {
                            return Theme.iconHoverOverlay
                        }
                        return "transparent"
                    }
                }

                MouseArea {
                    id: detachMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor

                    onContainsMouseChanged: {
                        TooltipBus.handleHover(detachButton, containsMouse, root.floatTooltipText)
                    }
                    onPressed: TooltipBus.hideAll()
                    onClicked: root.floatToWindow()
                }
            }

            // 右上角自建“叉”形关闭按钮
            Rectangle {
                id: closeButton
                objectName: "panelCloseButton"
                visible: root.closable
                width: 18
                height: 18
                radius: Theme.radiusSm
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                color: {
                    if (closeMouse.pressed) {
                        return Theme.bgPressed
                    }
                    return closeMouse.containsMouse ? Theme.bgHover : "transparent"
                }

                AppIcon {
                    anchors.centerIn: parent
                    width: 10
                    height: 10
                    source: ":/ui_icons/close.png"
                    color: Theme.iconDefault
                    overlayColor: {
                        if (closeMouse.pressed) {
                            return Theme.iconPressedOverlay
                        }
                        if (closeMouse.containsMouse) {
                            return Theme.iconHoverOverlay
                        }
                        return "transparent"
                    }
                }

                MouseArea {
                    id: closeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor

                    onContainsMouseChanged: {
                        TooltipBus.handleHover(closeButton, containsMouse, root.closeTooltipText)
                    }
                    onPressed: TooltipBus.hideAll()
                    onClicked: root.closeRequested()
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderSubtle
            }
        }

        Item {
            id: dockedBody
            width: parent.width
            height: parent.height - (root.title.length > 0 ? Theme.panelHeaderHeight : 0)
        }
    }

    // 共享内容宿主：停靠态挂在 dockedBody，弹出态平滑重挂至 detachedBody，完整保留状态与绑定
    Item {
        id: contentHost
        parent: (root.panelVisible && root.detached) ? detachedBody : dockedBody
        anchors.fill: parent
    }

    // 非模态独立系统标题栏窗口（含最小化、最大化与系统关闭按钮）
    Window {
        id: detachedWindow
        objectName: root.objectName.length > 0 ? (root.objectName + "DetachedWindow") : "panelDetachedWindow"

        property bool isSecondaryWindow: true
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
        minimumWidth: root.detachedMinWidth
        minimumHeight: root.detachedMinHeight
        title: root.windowTitle.length > 0 ? root.windowTitle : root.title
        color: Theme.bgSurface
        modality: Qt.NonModal
        flags: Qt.Window | Qt.WindowTitleHint | Qt.WindowMinMaxButtonsHint | Qt.WindowCloseButtonHint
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
            if (visible) {
                closeHostedPopup()
                AppViewModel.configureWindow(detachedWindow, false)
                AppViewModel.registerFloatingWindowTitlebarMenu(detachedWindow, root)
            } else {
                closeHostedPopup()
                AppViewModel.unregisterFloatingWindowTitlebarMenu(detachedWindow)
            }
        }

        onClosing: function(closeEvent) {
            TooltipBus.hideAll()
            TooltipBus.clearStatusHintForRoot(detachedWindow.contentItem)
            closeEvent.accepted = false
            closeHostedPopup()
            root.detached = false
            root.closeRequested()
        }

        Item {
            id: detachedBody
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: detachedStatusBar.visible ? detachedStatusBar.top : parent.bottom
            property var hostedWindowRef: detachedWindow
        }

        // 独立窗口底部统一 3 行实时操作提示状态栏（0ms 响应本窗口内悬浮，可通过 View 二级菜单控制显隐）
        Rectangle {
            id: detachedStatusBar
            objectName: "detachedPanelStatusBar"
            visible: root.statusBarVisible
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: root.detachedStatusBarHeight
            color: Theme.bgHeader

            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderSubtle
            }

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
