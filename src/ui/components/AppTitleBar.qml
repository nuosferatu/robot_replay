import QtQuick
import QtQuick.Window
import RobotReplay.App 1.0

// 全平台统一自绘 QML 标题栏（与菜单栏二合一，供主窗口、浮动窗口、停靠边栏及全部模态弹窗共用）：
// - 左侧：主窗口承载菜单栏（AppMenuBar），其他独立窗口与停靠面板保持为空；
// - 中间：严格居中的加粗标题（窗口收窄时自动退让至左右安全区间内居中并省略，永不重叠）；
// - 右侧：按窗口类型可配的工业风按钮区（Float / Dock / Minimize / Maximize-Restore / Close）；
// - 标题栏本体不提供鼠标悬浮高亮反馈，仅各独立操作按钮具备悬浮与按下反馈。
Rectangle {
    id: root

    property string title: ""
    property var menus: []
    property Item overlayParent: null
    property var targetWindow: null
    property int barHeight: Theme.titleBarHeight

    // 右侧按钮开关（严格按左->右顺序排列：Float / Dock / Minimize / Maximize / Close）
    property bool showFloat: false
    property bool showDock: false
    property bool showMinimize: false
    property bool showMaximize: false
    property bool showClose: true

    // 标题栏操作按钮图标路径（均来自 assets/icons 内嵌单色资源，支持主题着色）
    property string floatIconSource: ":/ui_icons/outside.png"
    property string dockIconSource: ":/ui_icons/inside.png"
    property string closeIconSource: ":/ui_icons/close.png"
    property string minimizeIconSource: ":/ui_icons/minimize.png"
    property string maximizeIconSource: ":/ui_icons/maximize.png"
    property string restoreIconSource: ":/ui_icons/restore.png"

    property string headerStatusHint: ""
    property int buttonWidth: Theme.titleBarButtonWidth

    readonly property bool hasMenus: Boolean(menus && menus.length > 0)
    readonly property bool isMaximized: {
        void AppViewModel.windowStateRevision
        return Boolean(targetWindow &&
                       (targetWindow.visibility === Window.Maximized ||
                        AppViewModel.isWindowMaximized(targetWindow)))
    }
    readonly property bool menuOpen: embeddedMenuBar.menuOpen
    readonly property alias menuBarItem: embeddedMenuBar

    signal menuAboutToOpen()
    signal menuItemTriggered(string itemId)
    signal floatRequested()
    signal dockRequested()
    signal minimizeRequested()
    signal maximizeRequested()
    signal closeRequested()
    signal contextMenuRequested(Item anchorItem, real localX, real localY)

    function closeMenu() {
        embeddedMenuBar.closeMenu()
    }

    height: visible ? barHeight : 0
    color: Theme.bgHeader
    radius: 0

    onVisibleChanged: {
        if (!visible) {
            closeMenu()
            TooltipBus.clearStatusHintFor(root)
        }
    }

    // 标题栏空白区域交互层：左键拖动系统移动、双击最大化/还原、右键弹出统一标题栏菜单（本体无任何 hover 变色）
    MouseArea {
        id: titleDragArea
        objectName: "titleBarDragArea"
        anchors.fill: parent
        anchors.bottomMargin: 1
        z: 0
        hoverEnabled: root.headerStatusHint.length > 0
        acceptedButtons: Qt.LeftButton | Qt.RightButton

        property real pressX: 0
        property real pressY: 0
        property bool dragStarted: false
        property bool closedMenuOnPress: false

        onContainsMouseChanged: {
            if (root.headerStatusHint.length > 0) {
                TooltipBus.setStatusHint(root, containsMouse, root.headerStatusHint)
            }
        }

        onPressed: function(mouse) {
            TooltipBus.hideAll()
            dragStarted = false
            closedMenuOnPress = false
            if (root.menuOpen) {
                root.closeMenu()
                closedMenuOnPress = true
            }
            if (mouse.button === Qt.LeftButton) {
                pressX = mouse.x
                pressY = mouse.y
            }
        }

        onPositionChanged: function(mouse) {
            if (!dragStarted &&
                !closedMenuOnPress &&
                (mouse.buttons & Qt.LeftButton) &&
                !root.menuOpen &&
                root.targetWindow !== null &&
                typeof root.targetWindow.startSystemMove === "function") {
                if (Math.abs(mouse.x - pressX) >= 3 || Math.abs(mouse.y - pressY) >= 3) {
                    dragStarted = true
                    if (root.isMaximized) {
                        AppViewModel.restoreWindow(root.targetWindow)
                    }
                    root.targetWindow.startSystemMove()
                }
            }
        }

        onDoubleClicked: function(mouse) {
            if (mouse.button === Qt.LeftButton &&
                !closedMenuOnPress &&
                root.showMaximize &&
                root.targetWindow !== null) {
                root.maximizeRequested()
            }
        }

        onClicked: function(mouse) {
            if (mouse.button === Qt.RightButton) {
                root.contextMenuRequested(root, mouse.x, mouse.y)
            }
        }
    }

    // 左侧操作按钮区：Float Window（停靠面板）与 Dock Window（浮动窗口）固定置于标题栏最左侧
    Row {
        id: leftButtonsRow
        objectName: "titleBarLeftButtonsRow"
        z: 2
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        spacing: 0

        // 1. Float Window（停靠态面板专属）
        Rectangle {
            id: floatBtn
            objectName: "titleBarFloatButton"
            visible: root.showFloat
            width: root.buttonWidth
            height: parent.height
            radius: 0
            color: floatMouse.pressed
                       ? Theme.bgPressed
                       : (floatMouse.containsMouse ? Theme.bgHover : "transparent")

            AppIcon {
                anchors.centerIn: parent
                width: 12
                height: 12
                source: root.floatIconSource
                color: Theme.iconDefault
            }

            MouseArea {
                id: floatMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onContainsMouseChanged: TooltipBus.handleHover(floatBtn, containsMouse, TooltipBus.text("panel.float"))
                onPressed: TooltipBus.hideAll()
                onClicked: root.floatRequested()
            }
        }

        // 2. Dock Window（浮动独立窗口专属）
        Rectangle {
            id: dockBtn
            objectName: "titleBarDockButton"
            visible: root.showDock
            width: root.buttonWidth
            height: parent.height
            radius: 0
            color: dockMouse.pressed
                       ? Theme.bgPressed
                       : (dockMouse.containsMouse ? Theme.bgHover : "transparent")

            AppIcon {
                anchors.centerIn: parent
                width: 12
                height: 12
                source: root.dockIconSource
                color: Theme.iconDefault
            }

            MouseArea {
                id: dockMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onContainsMouseChanged: TooltipBus.handleHover(dockBtn, containsMouse, TooltipBus.text("panel.dock"))
                onPressed: TooltipBus.hideAll()
                onClicked: root.dockRequested()
            }
        }
    }

    // 左侧：仅主窗口显示自绘菜单栏，其余小窗口与停靠面板保持为空
    AppMenuBar {
        id: embeddedMenuBar
        objectName: root.hasMenus ? "appMenuBar" : ""
        visible: root.hasMenus
        embeddedInTitleBar: true
        anchors.left: leftButtonsRow.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        width: visible ? implicitWidth : 0
        barHeight: Math.max(20, root.barHeight - 1)
        overlayParent: root.overlayParent
        menus: root.menus
        z: 2

        onAboutToOpen: root.menuAboutToOpen()
        onItemTriggered: function(itemId) {
            root.menuItemTriggered(itemId)
        }
    }

    // 中间：加粗标题文本（优先相对整栏严格居中，宽度受限时自动收窄于左右安全区间内并省略）
    Item {
        id: titleCenterHost
        z: 1
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        readonly property real leftMarginBound: leftButtonsRow.width + (embeddedMenuBar.visible ? embeddedMenuBar.width : 0) + 8
        readonly property real rightMarginBound: rightButtonsRow.width + 8
        readonly property real availableWidth: Math.max(0, root.width - leftMarginBound - rightMarginBound)
        readonly property real symmetricHalf: Math.max(
            0,
            Math.min(root.width * 0.5 - leftMarginBound, root.width * 0.5 - rightMarginBound)
        )
        readonly property bool fitsStrictlyCentered: titleText.implicitWidth <= symmetricHalf * 2

        x: fitsStrictlyCentered
               ? Math.round((root.width - titleText.implicitWidth) * 0.5)
               : leftMarginBound
        width: fitsStrictlyCentered ? titleText.implicitWidth : availableWidth

        Text {
            id: titleText
            objectName: "titleBarTitleText"
            anchors.fill: parent
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: root.title
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            font.weight: Font.Bold
            color: Theme.textPrimary
        }
    }

    // 右侧：可配置工业风窗口控制按钮组（Minimize / Maximize-Restore / Close）
    Row {
        id: rightButtonsRow
        objectName: "titleBarButtonsRow"
        z: 2
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        spacing: 0

        // 1. Minimize（主窗口与浮动窗口）
        Rectangle {
            id: minimizeBtn
            objectName: "titleBarMinimizeButton"
            visible: root.showMinimize
            width: root.buttonWidth
            height: parent.height
            radius: 0
            color: minimizeMouse.pressed
                       ? Theme.bgPressed
                       : (minimizeMouse.containsMouse ? Theme.bgHover : "transparent")

            AppIcon {
                id: minimizeIcon
                objectName: "titleBarMinimizeIcon"
                visible: root.minimizeIconSource.length > 0
                anchors.centerIn: parent
                width: 11
                height: 11
                source: root.minimizeIconSource
                color: Theme.iconDefault
            }

            // 工业风默认细线最小化图标（待外部图标就绪后可直接无缝切换）
            Rectangle {
                visible: root.minimizeIconSource.length === 0
                anchors.centerIn: parent
                width: 10
                height: 1
                color: Theme.iconDefault
            }

            MouseArea {
                id: minimizeMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onContainsMouseChanged: TooltipBus.handleHover(minimizeBtn, containsMouse, I18n.tr("common.minimize"))
                onPressed: TooltipBus.hideAll()
                onClicked: root.minimizeRequested()
            }
        }

        // 4. Maximize / Restore（主窗口、偏好设置、参数配置窗口）
        Rectangle {
            id: maximizeBtn
            objectName: "titleBarMaximizeButton"
            visible: root.showMaximize
            width: root.buttonWidth
            height: parent.height
            radius: 0
            color: maximizeMouse.pressed
                       ? Theme.bgPressed
                       : (maximizeMouse.containsMouse ? Theme.bgHover : "transparent")

            readonly property string resolvedMaxIcon: root.isMaximized
                                                          ? root.restoreIconSource
                                                          : root.maximizeIconSource

            AppIcon {
                id: maximizeIcon
                objectName: "titleBarMaximizeIcon"
                visible: maximizeBtn.resolvedMaxIcon.length > 0
                anchors.centerIn: parent
                width: 11
                height: 11
                source: maximizeBtn.resolvedMaxIcon
                color: Theme.iconDefault
            }

            // 工业风默认单框最大化图标
            Rectangle {
                visible: maximizeBtn.resolvedMaxIcon.length === 0 && !root.isMaximized
                anchors.centerIn: parent
                width: 9
                height: 9
                color: "transparent"
                border.width: 1
                border.color: Theme.iconDefault
            }

            // 工业风默认双框还原图标
            Item {
                visible: maximizeBtn.resolvedMaxIcon.length === 0 && root.isMaximized
                anchors.centerIn: parent
                width: 10
                height: 10

                Rectangle {
                    x: 2
                    y: 0
                    width: 8
                    height: 8
                    color: "transparent"
                    border.width: 1
                    border.color: Theme.iconDefault
                }

                Rectangle {
                    x: 0
                    y: 2
                    width: 8
                    height: 8
                    color: maximizeBtn.color !== "transparent" ? maximizeBtn.color : Theme.bgHeader
                    border.width: 1
                    border.color: Theme.iconDefault
                }
            }

            MouseArea {
                id: maximizeMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onContainsMouseChanged: TooltipBus.handleHover(
                    maximizeBtn,
                    containsMouse,
                    root.isMaximized ? I18n.tr("common.restore") : I18n.tr("common.maximize")
                )
                onPressed: TooltipBus.hideAll()
                onClicked: root.maximizeRequested()
            }
        }

        // 5. Close（全窗口统一关闭按钮）
        Rectangle {
            id: closeBtn
            objectName: "titleBarCloseButton"
            visible: root.showClose
            width: root.buttonWidth
            height: parent.height
            radius: 0
            color: closeMouse.pressed
                       ? Qt.darker(Theme.statusError, 1.15)
                       : (closeMouse.containsMouse ? Theme.statusError : "transparent")

            AppIcon {
                anchors.centerIn: parent
                width: 11
                height: 11
                source: root.closeIconSource
                color: (closeMouse.containsMouse || closeMouse.pressed)
                           ? Theme.textOnAccent
                           : Theme.iconDefault
            }

            MouseArea {
                id: closeMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onContainsMouseChanged: TooltipBus.handleHover(closeBtn, containsMouse, I18n.tr("common.close"))
                onPressed: TooltipBus.hideAll()
                onClicked: root.closeRequested()
            }
        }
    }

    // 底部 1px 硬分隔线
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: Theme.borderSubtle
        z: 3
    }
}
