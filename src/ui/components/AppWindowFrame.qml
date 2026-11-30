import QtQuick
import QtQuick.Window
import RobotReplay.App 1.0

// 全平台统一无边框窗口外壳（四角直角 + 1px 硬外框 + 统一自绘标题栏 + 边缘缩放 + 标题栏右键菜单）：
// - 取代各平台差异化的系统原生标题栏与系统菜单，确保 Windows / macOS / Linux 外观与交互 100% 一致；
// - 通过 Qt 6 原生 startSystemMove / startSystemResize 实现顺滑拖动与八向缩放；
// - 标题栏右键统一弹出 QML 风格 AppPopupMenu，并支持 Esc 与空白处点击收起。
Rectangle {
    id: root

    property var targetWindow: null
    property string title: ""
    property var menus: []
    property bool resizable: true

    property bool showFloat: false
    property bool showDock: false
    property bool showMinimize: false
    property bool showMaximize: false
    property bool showClose: true

    property int titleBarHeight: Theme.titleBarHeight
    property color backgroundColor: Theme.bgSurface
    property color borderColor: Theme.borderStrong
    property var titleBarContextMenuItems: []
    property int contextMenuMinWidth: 148

    // 标题栏右键菜单内部状态
    property bool contextMenuOpen: false
    property real contextMenuX: 0
    property real contextMenuY: 0
    property int contextMenuWidth: 148

    readonly property bool isMaximized: {
        void AppViewModel.windowStateRevision
        return Boolean(targetWindow &&
                       (targetWindow.visibility === Window.Maximized ||
                        AppViewModel.isWindowMaximized(targetWindow)))
    }
    readonly property bool isFullScreen: Boolean(targetWindow && targetWindow.visibility === Window.FullScreen)
    readonly property int frameBorderWidth: (isMaximized || isFullScreen) ? 0 : 1
    readonly property int resizeEdgeThickness: 4
    readonly property int resizeCornerSize: 6

    readonly property alias titleBarItem: titleBar
    readonly property alias menuBarItem: titleBar.menuBarItem
    readonly property alias contentAreaItem: contentArea
    readonly property alias contextMenuPanelItem: titleBarContextMenu

    default property alias contentData: contentArea.data

    signal menuAboutToOpen()
    signal menuItemTriggered(string itemId)
    signal floatRequested()
    signal dockRequested()
    signal minimizeRequested()
    signal maximizeRequested()
    signal closeRequested()
    signal titleBarContextMenuAboutToOpen()
    signal contextMenuActionTriggered(string actionId)

    color: backgroundColor
    radius: 0

    function closeContextMenu() {
        contextMenuOpen = false
    }

    function closeAllChromeMenus() {
        titleBar.closeMenu()
        contextMenuOpen = false
    }

    function measureContextMenuWidth(items) {
        let w = contextMenuMinWidth
        if (!items) {
            return w
        }
        for (let i = 0; i < items.length; ++i) {
            const entry = items[i]
            if (!entry || entry.type === "separator") {
                continue
            }
            ctxTextMetrics.text = entry.label || ""
            const candidate = Math.ceil(ctxTextMetrics.advanceWidth) + 38
            if (candidate > w) {
                w = candidate
            }
        }
        return Math.min(260, w)
    }

    function openContextMenuAt(anchorItem, localX, localY) {
        if (!titleBarContextMenuItems || titleBarContextMenuItems.length === 0) {
            return
        }
        TooltipBus.hideAll()
        titleBar.closeMenu()
        titleBarContextMenuAboutToOpen()

        const pt = anchorItem.mapToItem(titleBarContextMenuOverlay, localX, localY)
        const w = measureContextMenuWidth(titleBarContextMenuItems)
        let estimatedH = 4
        for (let i = 0; i < titleBarContextMenuItems.length; ++i) {
            const entry = titleBarContextMenuItems[i]
            estimatedH += (entry && entry.type === "separator") ? 7 : 24
        }
        estimatedH = Math.min(320, estimatedH)

        contextMenuWidth = w
        contextMenuX = Math.max(2, Math.min(titleBarContextMenuOverlay.width - w - 2, Math.round(pt.x)))
        contextMenuY = Math.max(2, Math.min(titleBarContextMenuOverlay.height - estimatedH - 2, Math.round(pt.y)))
        contextMenuOpen = true
    }

    TextMetrics {
        id: ctxTextMetrics
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
    }

    // 统一标题栏（左侧可选菜单 + 中间加粗标题 + 右侧按钮）
    AppTitleBar {
        id: titleBar
        objectName: "windowTitleBar"
        anchors.top: parent.top
        anchors.topMargin: root.frameBorderWidth
        anchors.left: parent.left
        anchors.leftMargin: root.frameBorderWidth
        anchors.right: parent.right
        anchors.rightMargin: root.frameBorderWidth
        barHeight: root.titleBarHeight
        title: root.title
        menus: root.menus
        overlayParent: root
        targetWindow: root.targetWindow
        showFloat: root.showFloat
        showDock: root.showDock
        showMinimize: root.showMinimize
        showMaximize: root.showMaximize
        showClose: root.showClose
        z: 400

        onMenuAboutToOpen: {
            root.closeContextMenu()
            root.menuAboutToOpen()
        }
        onMenuItemTriggered: function(itemId) {
            root.menuItemTriggered(itemId)
        }
        onFloatRequested: root.floatRequested()
        onDockRequested: root.dockRequested()
        onMinimizeRequested: root.minimizeRequested()
        onMaximizeRequested: root.maximizeRequested()
        onCloseRequested: root.closeRequested()
        onContextMenuRequested: function(anchorItem, localX, localY) {
            root.openContextMenuAt(anchorItem, localX, localY)
        }
    }

    // 窗口主内容宿主区
    Item {
        id: contentArea
        objectName: "windowContentArea"
        anchors.top: titleBar.bottom
        anchors.left: parent.left
        anchors.leftMargin: root.frameBorderWidth
        anchors.right: parent.right
        anchors.rightMargin: root.frameBorderWidth
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.frameBorderWidth
        z: 1
    }

    // 1px 硬朗直角外边框（置于内容与 OpenGL 视口之上，确保暗色多窗重叠时边界清晰）
    Rectangle {
        id: outerFrameBorder
        objectName: "windowOuterBorder"
        visible: root.frameBorderWidth > 0
        anchors.fill: parent
        color: "transparent"
        radius: 0
        border.width: root.frameBorderWidth
        border.color: root.borderColor
        z: 800
    }

    // 标题栏右键弹出菜单顶层覆盖层
    Item {
        id: titleBarContextMenuOverlay
        objectName: "titleBarContextMenuOverlay"
        anchors.fill: parent
        visible: root.contextMenuOpen
        z: 850

        Shortcut {
            enabled: root.contextMenuOpen
            sequence: "Escape"
            context: Qt.WindowShortcut
            onActivated: root.closeContextMenu()
        }

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            z: 1
            onClicked: root.closeContextMenu()
        }

        AppPopupMenu {
            id: titleBarContextMenu
            objectName: "titleBarContextMenu"
            z: 2
            visible: root.contextMenuOpen
            x: root.contextMenuX
            y: root.contextMenuY
            menuWidth: root.contextMenuWidth
            maxMenuHeight: 320
            items: root.titleBarContextMenuItems
            onItemTriggered: function(itemId) {
                root.contextMenuActionTriggered(itemId)
            }
            onCloseRequested: root.closeContextMenu()
        }
    }

    // 无边框窗口八向系统缩放热区（仅在可缩放且非最大化/非全屏态启用）
    Item {
        id: resizeHandlesLayer
        anchors.fill: parent
        visible: root.resizable &&
                 !root.isMaximized &&
                 !root.isFullScreen &&
                 root.targetWindow !== null &&
                 typeof root.targetWindow.startSystemResize === "function"
        z: 900

        // 左边
        MouseArea {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.topMargin: root.resizeCornerSize
            anchors.bottom: parent.bottom
            anchors.bottomMargin: root.resizeCornerSize
            width: root.resizeEdgeThickness
            cursorShape: Qt.SizeHorCursor
            onPressed: root.targetWindow.startSystemResize(Qt.LeftEdge)
        }

        // 右边
        MouseArea {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: root.resizeCornerSize
            anchors.bottom: parent.bottom
            anchors.bottomMargin: root.resizeCornerSize
            width: root.resizeEdgeThickness
            cursorShape: Qt.SizeHorCursor
            onPressed: root.targetWindow.startSystemResize(Qt.RightEdge)
        }

        // 顶边（较细的 3px，避免干扰标题栏菜单与按钮点击）
        MouseArea {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.leftMargin: root.resizeCornerSize
            anchors.right: parent.right
            anchors.rightMargin: root.resizeCornerSize
            height: 3
            cursorShape: Qt.SizeVerCursor
            onPressed: root.targetWindow.startSystemResize(Qt.TopEdge)
        }

        // 底边
        MouseArea {
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.leftMargin: root.resizeCornerSize
            anchors.right: parent.right
            anchors.rightMargin: root.resizeCornerSize
            height: root.resizeEdgeThickness
            cursorShape: Qt.SizeVerCursor
            onPressed: root.targetWindow.startSystemResize(Qt.BottomEdge)
        }

        // 左上角（极窄 3x3，确保贴近左上角也能轻松点击 Dock 按钮）
        MouseArea {
            anchors.left: parent.left
            anchors.top: parent.top
            width: 3
            height: 3
            cursorShape: Qt.SizeFDiagCursor
            onPressed: root.targetWindow.startSystemResize(Qt.TopEdge | Qt.LeftEdge)
        }

        // 右上角（极窄 3x3，确保贴近右上角也能轻松点击关闭按钮）
        MouseArea {
            anchors.right: parent.right
            anchors.top: parent.top
            width: 3
            height: 3
            cursorShape: Qt.SizeBDiagCursor
            onPressed: root.targetWindow.startSystemResize(Qt.TopEdge | Qt.RightEdge)
        }

        // 左下角
        MouseArea {
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            width: root.resizeCornerSize
            height: root.resizeCornerSize
            cursorShape: Qt.SizeBDiagCursor
            onPressed: root.targetWindow.startSystemResize(Qt.BottomEdge | Qt.LeftEdge)
        }

        // 右下角
        MouseArea {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            width: root.resizeCornerSize
            height: root.resizeCornerSize
            cursorShape: Qt.SizeFDiagCursor
            onPressed: root.targetWindow.startSystemResize(Qt.BottomEdge | Qt.RightEdge)
        }
    }
}
