import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 统一可停靠/可弹出侧边栏基础组件（Displays、Logs、Debug 共用）：
// - 停靠态与独立浮动态共用完全一致的统一自绘标题栏（AppTitleBar，28px、居中加粗标题、本体无悬浮高亮）：
//   * 停靠态：最左侧为 Float Window（outside）按钮，最右侧为 Close 按钮，右键菜单仅含 Float Window / Close（无状态栏开关）；
//   * 浮动态：无边框直角窗 + 1px 外框（AppWindowFrame），最左侧为 Dock Window（inside）按钮，
//     最右侧为 Minimize / Maximize / Close 按钮，右键标题栏菜单含 Dock Window / Status Bar（勾选）/ Minimize / Maximize / Close。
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
    property string headerStatusHint: TooltipBus.text("status.panel_header")
    property int detachedDefaultWidth: 340
    property int detachedDefaultHeight: 560
    property int detachedMinWidth: 240
    property int detachedMinHeight: 240
    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true
    property bool localizeChrome: true

    readonly property int detachedStatusBarHeight: 60
    readonly property bool isDockedVisible: panelVisible && !detached
    readonly property alias detachedWindowItem: detachedWindow
    readonly property alias contentHostItem: contentHost

    default property alias contentData: contentHost.data

    signal closeRequested()
    signal detachRequested()
    signal docked()
    signal headerContextMenuRequested(Item anchorItem, real localX, real localY)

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
        root.docked()
    }

    function hidePanel() {
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(detachedWindow.contentItem)
        detachedWindow.closeHostedPopup()
        root.detached = false
        root.closeRequested()
    }

    Component.onDestruction: {
        TooltipBus.clearStatusHintFor(headerBar)
        AppViewModel.unregisterWindowTitlebarMenu(detachedWindow)
    }

    Column {
        anchors.fill: parent

        AppTitleBar {
            id: headerBar
            objectName: "panelHeaderBar"
            width: parent.width
            visible: root.title.length > 0
            barHeight: Theme.panelHeaderHeight
            title: root.title
            targetWindow: null
            showFloat: root.detachable
            showDock: false
            showMinimize: false
            showMaximize: false
            showClose: root.closable
            headerStatusHint: root.headerStatusHint

            onFloatRequested: root.floatToWindow()
            onCloseRequested: root.closeRequested()
            onContextMenuRequested: function(anchorItem, localX, localY) {
                root.headerContextMenuRequested(anchorItem, localX, localY)
            }
        }

        Item {
            id: dockedBody
            width: parent.width
            height: parent.height - (root.title.length > 0 ? headerBar.height : 0)
        }
    }

    // 共享内容宿主：停靠态挂在 dockedBody，弹出态平滑重挂至 detachedBody，完整保留状态与绑定
    Item {
        id: contentHost
        parent: (root.panelVisible && root.detached) ? detachedBody : dockedBody
        anchors.fill: parent
    }

    // 非模态独立无边框直角窗口（统一 1px 外框 + 自绘标题栏：仅含 Dock 与 Close 按钮）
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
        minimumWidth: root.detachedMinWidth
        minimumHeight: root.detachedMinHeight
        title: root.windowTitle.length > 0 ? root.windowTitle : root.title
        color: Theme.bgSurface
        modality: Qt.NonModal
        flags: Qt.Window | Qt.FramelessWindowHint
        visible: root.panelVisible && root.detached

        function closeHostedPopup() {
            popupOpen = false
            activePopupTag = ""
            popupDeletable = false
            popupSelectCallback = null
            popupDeleteCallback = null
        }

        function openHostedPopup(tag, anchorItem, items, callback, multiSelect, minWidth, deletable, deleteCallback) {
            detachedWindowFrame.closeContextMenu()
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
            detachedWindowFrame.closeContextMenu()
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
            detachedWindowFrame.closeContextMenu()
            if (visible) {
                closeHostedPopup()
                AppViewModel.configureWindow(detachedWindow, false)
                AppViewModel.registerFloatingWindowTitlebarMenu(detachedWindow, root)
            } else {
                closeHostedPopup()
                AppViewModel.restoreWindow(detachedWindow)
                AppViewModel.unregisterWindowTitlebarMenu(detachedWindow)
            }
        }

        onClosing: function(closeEvent) {
            void closeEvent
            TooltipBus.hideAll()
            TooltipBus.clearStatusHintForRoot(detachedWindow.contentItem)
            detachedWindowFrame.closeContextMenu()
            closeHostedPopup()
            if (root.detached) {
                root.detached = false
                root.closeRequested()
            }
        }

        AppWindowFrame {
            id: detachedWindowFrame
            objectName: "detachedWindowFrame"
            anchors.fill: parent
            targetWindow: detachedWindow
            title: detachedWindow.title
            backgroundColor: Theme.bgSurface
            resizable: true
            showFloat: false
            showDock: true
            showMinimize: true
            showMaximize: true
            showClose: true
            titleBarContextMenuItems: [
                { id: "dock", label: root.localizeChrome ? I18n.tr("common.dock_window") : "Dock Window" },
                { type: "separator" },
                { id: "toggle_status_bar", label: root.localizeChrome ? I18n.tr("common.status_bar") : "Status Bar", checked: root.statusBarVisible },
                { type: "separator" },
                { id: "minimize", label: root.localizeChrome ? I18n.tr("common.minimize") : "Minimize" },
                { id: "maximize", label: detachedWindowFrame.isMaximized ? (root.localizeChrome ? I18n.tr("common.restore") : "Restore") : (root.localizeChrome ? I18n.tr("common.maximize") : "Maximize") },
                { id: "close", label: root.localizeChrome ? I18n.tr("common.close") : "Close" }
            ]
            onTitleBarContextMenuAboutToOpen: detachedWindow.closeHostedPopup()
            onDockRequested: root.dockToSidebar()
            onMinimizeRequested: AppViewModel.minimizeWindow(detachedWindow)
            onMaximizeRequested: AppViewModel.zoomWindow(detachedWindow)
            onCloseRequested: root.hidePanel()
            onContextMenuActionTriggered: function(actionId) {
                if (actionId === "dock") {
                    root.dockToSidebar()
                } else if (actionId === "toggle_status_bar") {
                    root.statusBarVisible = !root.statusBarVisible
                } else if (actionId === "minimize") {
                    AppViewModel.minimizeWindow(detachedWindow)
                } else if (actionId === "maximize") {
                    AppViewModel.zoomWindow(detachedWindow)
                } else if (actionId === "close") {
                    root.hidePanel()
                }
            }

            Item {
                id: detachedBody
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: detachedStatusBar.visible ? detachedStatusBar.top : parent.bottom
                property var hostedWindowRef: detachedWindow
            }

            // 独立窗口底部统一 3 行实时操作提示状态栏（0ms 响应本窗口内悬浮，可通过 View 二级菜单与标题栏右键开关）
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
