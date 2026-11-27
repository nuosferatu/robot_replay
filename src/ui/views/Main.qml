import QtQuick
import QtQuick.Window
import Qt.labs.platform as Platform
import RobotReplay
import RobotReplay.App 1.0
import RobotReplay.Render 1.0

// 主窗口视图：
// - 外框与系统顶栏菜单采用平台原生风格；
// - 左侧仅置顶 Frame 与可折叠 Camera，其余 Grid/Axes/PointCloud/Pose/Log 均为统一渲染器；
// - 支持左右停靠边栏自由拖拽调宽、右键菜单管理渲染器、自定义 Topic 预设与视口左上角高亮时间戳。
Window {
    id: mainWindow

    width: 1360
    height: 840
    minimumWidth: 980
    minimumHeight: 620
    visible: true
    color: Theme.bgBase
    title: "Robot Replay"

    // 停靠边栏可调宽度（随工作区自动同步并在拖拽结束时写回）
    property int leftPanelWidth: 272
    property int rightPanelWidth: 360
    property string activeInspectorTab: "state"

    // 统一顶层弹窗托管状态（所有下拉与右键菜单共用，自动互斥、永不被裁切）
    property bool popupOpen: false
    property string activePopupTag: ""
    property real popupX: 0
    property real popupY: 0
    property int popupWidth: 140
    property bool popupMultiSelect: false
    property bool popupDeletable: false
    property var popupItems: []
    property var popupSelectCallback: null
    property var popupDeleteCallback: null

    // 手动输入自定义 Topic 弹窗状态
    property bool customTopicModalOpen: false
    property string customTopicTitle: "Add Custom Topic"
    property string customTopicValue: ""
    property var customTopicCallback: null

    readonly property var colorPresets: ["gray", "cyan", "green", "amber", "red", "blue", "white"]
    readonly property string customSentinel: "__custom_topic__"

    Component.onCompleted: {
        leftPanelWidth = AppViewModel.leftPanelWidth
        rightPanelWidth = AppViewModel.rightPanelWidth
    }

    Connections {
        target: AppViewModel
        function onStateChanged() {
            if (!leftResizeMouse.pressed) {
                mainWindow.leftPanelWidth = AppViewModel.leftPanelWidth
            }
            if (!rightResizeMouse.pressed) {
                mainWindow.rightPanelWidth = AppViewModel.rightPanelWidth
            }
        }
    }

    // 按锚点控件打开左对齐下拉菜单（下方空间不足时自动向上展开，可选支持条目右侧删除）
    function openPopup(tag, anchorItem, items, callback, multiSelect, minWidth, deletable, deleteCallback) {
        if (popupOpen && activePopupTag === tag) {
            closePopup()
            return
        }

        const w = Math.max(minWidth || 0, Math.round(anchorItem.width))
        const estimatedHeight = items.length * 25 + 6
        const bottomPt = anchorItem.mapToItem(popupOverlay, 0, anchorItem.height)
        const topPt = anchorItem.mapToItem(popupOverlay, 0, 0)

        popupX = Math.max(2, Math.min(popupOverlay.width - w - 2, bottomPt.x))
        if (bottomPt.y + 1 + estimatedHeight <= popupOverlay.height - 4) {
            popupY = bottomPt.y + 1
        } else {
            popupY = Math.max(2, topPt.y - estimatedHeight - 1)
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

    // 在指定窗口坐标处打开右键上下文菜单
    function openContextMenu(tag, sceneX, sceneY, items, callback, menuWidth) {
        const w = menuWidth || 136
        const estimatedHeight = items.length * 25 + 6
        popupX = Math.max(2, Math.min(popupOverlay.width - w - 2, sceneX))
        popupY = Math.max(2, Math.min(popupOverlay.height - estimatedHeight - 2, sceneY))
        popupWidth = w
        popupMultiSelect = false
        popupDeletable = false
        popupItems = items
        popupSelectCallback = callback
        popupDeleteCallback = null
        activePopupTag = tag
        popupOpen = true
    }

    function closePopup() {
        popupOpen = false
        activePopupTag = ""
        popupDeletable = false
        popupSelectCallback = null
        popupDeleteCallback = null
    }

    function buildLogHistoryItems() {
        const dirs = AppViewModel.recentLogDirectories
        let list = []
        for (let i = 0; i < dirs.length; ++i) {
            const p = dirs[i]
            list.push({
                id: p,
                label: p,
                checked: p === AppViewModel.logDirectory,
                deletable: true
            })
        }
        return list
    }

    function openCustomTopicPrompt(title, initialValue, onConfirm) {
        customTopicTitle = title
        customTopicValue = initialValue || ""
        customTopicCallback = onConfirm
        customTopicModalOpen = true
        customTopicInput.forceActiveFocus()
    }

    function confirmCustomTopic() {
        const trimmed = customTopicInput.text.trim()
        const cb = customTopicCallback
        customTopicModalOpen = false
        customTopicCallback = null
        if (trimmed.length > 0 && cb) {
            cb(trimmed)
        }
    }

    function buildCheckItems(options, currentVal, includeCustomAdd) {
        let list = []
        for (let i = 0; i < options.length; ++i) {
            const v = options[i]
            list.push({ id: v, label: v, checked: v === currentVal })
        }
        if (includeCustomAdd) {
            list.push({ id: customSentinel, label: "Custom...", checked: false })
        }
        return list
    }

    Binding {
        target: Theme
        property: "isLight"
        value: AppViewModel.isLightTheme
    }

    Binding {
        target: Theme
        property: "bundledUiFont"
        value: AppViewModel.uiFontFamily
    }

    Binding {
        target: Theme
        property: "bundledMonoFont"
        value: AppViewModel.monoFontFamily
    }

    // 平台原生顶级菜单栏
    Platform.MenuBar {
        id: nativeMenuBar

        Platform.Menu {
            id: appMenu
            title: "Robot Replay"

            Platform.MenuItem {
                objectName: "menuPreferences"
                text: "Preferences..."
                role: Platform.MenuItem.PreferencesRole
                shortcut: StandardKey.Preferences
                onTriggered: AppViewModel.setSettingsWindowOpen(true)
            }
        }

        Platform.Menu {
            id: fileMenu
            title: "File"

            Platform.MenuItem {
                text: "Open Log Directory..."
                shortcut: StandardKey.Open
                onTriggered: folderDialog.open()
            }
        }

        Platform.Menu {
            id: viewMenu
            title: "View"

            Platform.MenuItem {
                id: sidebarMenuItem
                objectName: "menuToggleSidebar"
                text: "Left Sidebar"
                checkable: true
                onTriggered: AppViewModel.setLeftPanelVisible(!AppViewModel.leftPanelVisible)
            }

            Platform.MenuItem {
                id: statusBarMenuItem
                objectName: "menuToggleStatusBar"
                text: "Status Bar"
                checkable: true
                onTriggered: AppViewModel.setStatusBarVisible(!AppViewModel.statusBarVisible)
            }

            Platform.MenuItem {
                id: debugPanelMenuItem
                objectName: "menuToggleDebugPanel"
                text: "Debug & Probe Panel"
                checkable: true
                onTriggered: AppViewModel.setDebugPanelVisible(!AppViewModel.debugPanelVisible)
            }
        }
    }

    Binding {
        target: sidebarMenuItem
        property: "checked"
        value: AppViewModel.leftPanelVisible
    }

    Binding {
        target: statusBarMenuItem
        property: "checked"
        value: AppViewModel.statusBarVisible
    }

    Binding {
        target: debugPanelMenuItem
        property: "checked"
        value: AppViewModel.debugPanelVisible
    }

    // 系统原生目录选择器（选定目录后只显示路径，绝不在点击 Play 前预加载）
    Platform.FolderDialog {
        id: folderDialog
        title: "Select Log Directory"
        onAccepted: {
            AppViewModel.setLogDirectory(folderDialog.folder.toString())
        }
    }

    SettingsWindow {
        id: settingsWindow
        transientParent: mainWindow
    }

    // 顶层统一弹出菜单覆盖层
    Item {
        id: popupOverlay
        anchors.fill: parent
        visible: mainWindow.popupOpen
        z: 300

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            z: 1
            onClicked: mainWindow.closePopup()
        }

        AppPopupMenu {
            id: sharedPopupMenu
            objectName: "framePopupMenu"
            z: 2
            visible: mainWindow.popupOpen
            x: mainWindow.popupX
            y: mainWindow.popupY
            menuWidth: mainWindow.popupWidth
            multiSelect: mainWindow.popupMultiSelect
            deletable: mainWindow.popupDeletable
            items: mainWindow.popupItems
            onItemTriggered: function(itemId) {
                const cb = mainWindow.popupSelectCallback
                if (cb) {
                    cb(itemId)
                }
            }
            onItemDeleteRequested: function(itemId) {
                const cb = mainWindow.popupDeleteCallback
                if (cb) {
                    cb(itemId)
                }
            }
            onCloseRequested: mainWindow.closePopup()
        }
    }

    // 手动输入自定义 Topic 轻量模态层
    Item {
        id: customTopicOverlay
        anchors.fill: parent
        visible: mainWindow.customTopicModalOpen
        z: 400

        Rectangle {
            anchors.fill: parent
            color: "#66000000"

            MouseArea {
                anchors.fill: parent
                onClicked: mainWindow.customTopicModalOpen = false
            }
        }

        Rectangle {
            width: 310
            height: 112
            anchors.centerIn: parent
            color: Theme.bgSurface
            border.width: 1
            border.color: Theme.borderStrong
            radius: Theme.radiusSm

            Column {
                anchors.fill: parent
                anchors.margins: Theme.spacingMd
                spacing: Theme.spacingSm

                Text {
                    text: mainWindow.customTopicTitle
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    font.weight: Font.DemiBold
                    color: Theme.textPrimary
                }

                Rectangle {
                    width: parent.width
                    height: Theme.controlHeight
                    radius: Theme.radiusSm
                    color: Theme.bgBase
                    border.width: 1
                    border.color: customTopicInput.activeFocus
                                      ? Theme.borderAccent
                                      : Theme.borderSubtle
                    clip: true

                    TextInput {
                        id: customTopicInput
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        verticalAlignment: TextInput.AlignVCenter
                        text: mainWindow.customTopicValue
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeSm
                        color: Theme.textPrimary
                        selectByMouse: true
                        Keys.onReturnPressed: mainWindow.confirmCustomTopic()
                        Keys.onEnterPressed: mainWindow.confirmCustomTopic()
                        Keys.onEscapePressed: mainWindow.customTopicModalOpen = false
                    }
                }

                Item {
                    width: parent.width
                    height: Theme.controlHeight

                    Row {
                        anchors.right: parent.right
                        spacing: Theme.spacingXs

                        AppButton {
                            text: "Cancel"
                            implicitWidth: 64
                            onClicked: mainWindow.customTopicModalOpen = false
                        }

                        AppButton {
                            text: "Apply"
                            primary: true
                            implicitWidth: 64
                            onClicked: mainWindow.confirmCustomTopic()
                        }
                    }
                }
            }
        }
    }

    // -------------------- 顶部日志目录历史与工作区栏 --------------------
    Rectangle {
        id: directoryBar
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 32
        color: Theme.bgHeader

        Text {
            id: logDirLabel
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            text: "Log Directory"
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
            color: Theme.textSecondary
        }

        // 右侧操作组：Browse... 按钮 + 工作区切换下拉
        Row {
            id: topBarRightRow
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingSm

            AppButton {
                anchors.verticalCenter: parent.verticalCenter
                text: "Browse..."
                implicitWidth: 74
                onClicked: folderDialog.open()
            }

            Rectangle {
                width: 1
                height: 16
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.borderSubtle
            }

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "Workspace"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                color: Theme.textSecondary
            }

            AppDropdown {
                id: workspaceDropdown
                objectName: "workspaceDropdown"
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 112
                currentValue: AppViewModel.activeWorkspace
                externalPopup: true
                expanded: mainWindow.popupOpen && mainWindow.activePopupTag === "workspace"
                onToggleRequested: {
                    mainWindow.openPopup(
                        "workspace",
                        workspaceDropdown,
                        mainWindow.buildCheckItems(
                            AppViewModel.availableWorkspaces,
                            AppViewModel.activeWorkspace,
                            false
                        ),
                        function(val) { AppViewModel.selectWorkspace(val) },
                        false,
                        workspaceDropdown.width
                    )
                }
            }
        }

        // 中间：可点击展开历史路径的可删除下拉框
        Rectangle {
            id: logDirDropdown
            objectName: "logDirDropdown"
            readonly property bool isExpanded: mainWindow.popupOpen &&
                                               mainWindow.activePopupTag === "log_history"
            anchors.left: logDirLabel.right
            anchors.leftMargin: Theme.spacingSm
            anchors.right: topBarRightRow.left
            anchors.rightMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            height: Theme.controlHeight
            radius: Theme.radiusSm
            color: dirMouse.pressed
                       ? Theme.bgPressed
                       : (dirMouse.containsMouse ? Theme.bgSurface : Theme.bgBase)
            border.width: 1
            border.color: isExpanded
                              ? Theme.borderAccent
                              : (dirMouse.containsMouse ? Theme.borderStrong : Theme.borderSubtle)
            clip: true

            Text {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingSm
                anchors.right: dirArrow.left
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideMiddle
                text: AppViewModel.logDirectory.length > 0
                          ? AppViewModel.logDirectory
                          : "No log directory selected"
                font.family: Theme.monoFontFamily
                font.pixelSize: Theme.fontSizeXs
                color: AppViewModel.logDirectory.length > 0
                           ? Theme.textPrimary
                           : Theme.textMuted
            }

            Text {
                id: dirArrow
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingSm
                anchors.verticalCenter: parent.verticalCenter
                text: logDirDropdown.isExpanded ? "▴" : "▾"
                font.pixelSize: 10
                color: AppViewModel.recentLogDirectories.length > 0
                           ? Theme.textSecondary
                           : Theme.textMuted
            }

            MouseArea {
                id: dirMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: AppViewModel.recentLogDirectories.length > 0
                                 ? Qt.PointingHandCursor
                                 : Qt.ArrowCursor
                onClicked: {
                    if (AppViewModel.recentLogDirectories.length === 0) {
                        return
                    }
                    mainWindow.openPopup(
                        "log_history",
                        logDirDropdown,
                        mainWindow.buildLogHistoryItems(),
                        function(val) { AppViewModel.setLogDirectory(val) },
                        false,
                        logDirDropdown.width,
                        true,
                        function(removedPath) {
                            AppViewModel.removeRecentLogDirectory(removedPath)
                            const remaining = AppViewModel.recentLogDirectories
                            if (remaining.length === 0) {
                                mainWindow.closePopup()
                            } else {
                                mainWindow.popupItems = mainWindow.buildLogHistoryItems()
                            }
                        }
                    )
                }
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

    // -------------------- 中央主工作区（左图层边栏 + 3D 视口 + 右停靠面板） --------------------
    Item {
        id: workspaceArea
        anchors.top: directoryBar.bottom
        anchors.bottom: playbackBar.top
        anchors.left: parent.left
        anchors.right: parent.right

        // 左侧可调宽图层边栏
        AppPanel {
            id: leftPanel
            objectName: "leftPanel"
            visible: AppViewModel.leftPanelVisible
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            width: mainWindow.leftPanelWidth
            title: "LAYERS"
            onCloseRequested: AppViewModel.setLeftPanelVisible(false)

            Flickable {
                anchors.fill: parent
                anchors.margins: Theme.spacingSm
                contentWidth: width
                contentHeight: sidebarColumn.implicitHeight
                clip: true

                Column {
                    id: sidebarColumn
                    width: parent.width
                    spacing: Theme.spacingSm

                    // 非渲染器全局项 1：坐标系 Frame
                    Item {
                        width: parent.width
                        height: Theme.controlHeight

                        Text {
                            id: frameLabel
                            anchors.left: parent.left
                            anchors.leftMargin: Theme.spacingXs
                            anchors.verticalCenter: parent.verticalCenter
                            text: "Frame"
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
                            color: Theme.textSecondary
                        }

                        AppDropdown {
                            id: frameDropdown
                            objectName: "frameDropdown"
                            anchors.left: frameLabel.right
                            anchors.leftMargin: Theme.spacingSm
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            options: ["map", "base_link"]
                            currentValue: AppViewModel.coordFrame
                            externalPopup: true
                            expanded: mainWindow.popupOpen && mainWindow.activePopupTag === "frame"
                            onToggleRequested: {
                                mainWindow.openPopup(
                                    "frame",
                                    frameDropdown,
                                    mainWindow.buildCheckItems(["map", "base_link"], AppViewModel.coordFrame, false),
                                    function(val) { AppViewModel.setCoordFrame(val) },
                                    false,
                                    frameDropdown.width
                                )
                            }
                        }
                    }

                    // 非渲染器全局项 2：可展开/折叠的 Camera 信息条目（位于 Frame 正下方）
                    Rectangle {
                        width: parent.width
                        height: cameraCardCol.implicitHeight + 2
                        color: Theme.bgElevated
                        border.width: 1
                        border.color: Theme.borderSubtle
                        radius: Theme.radiusSm

                        Column {
                            id: cameraCardCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 1

                            Rectangle {
                                width: parent.width
                                height: 24
                                color: Theme.bgHeader

                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: Theme.spacingSm
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: "Camera"
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm
                                    color: Theme.textPrimary
                                }

                                // 右侧纯展示折叠状态字符（不具备独立悬浮或按下反馈）
                                Text {
                                    anchors.right: parent.right
                                    anchors.rightMargin: Theme.spacingSm
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: AppViewModel.cameraExpanded ? "▾" : "▸"
                                    font.pixelSize: 10
                                    color: Theme.textSecondary
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: AppViewModel.setCameraExpanded(!AppViewModel.cameraExpanded)
                                }
                            }

                            Item {
                                visible: AppViewModel.cameraExpanded
                                width: parent.width
                                height: camInfoText.implicitHeight + Theme.spacingSm * 2

                                Text {
                                    id: camInfoText
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.margins: Theme.spacingSm
                                    font.family: Theme.monoFontFamily
                                    font.pixelSize: Theme.fontSizeXs
                                    color: Theme.textSecondary
                                    lineHeight: 1.45
                                    text: "Yaw   " + AppViewModel.cameraYawDeg.toFixed(1) + "\n"
                                        + "Pitch " + AppViewModel.cameraPitchDeg.toFixed(1) + "\n"
                                        + "Dist  " + AppViewModel.cameraDistance.toFixed(2) + "\n"
                                        + "Focus "
                                        + AppViewModel.cameraTargetX.toFixed(2) + ", "
                                        + AppViewModel.cameraTargetY.toFixed(2) + ", "
                                        + AppViewModel.cameraTargetZ.toFixed(2)
                                }
                            }
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Theme.borderSubtle
                    }

                    // 统一渲染器列表标题行与 + Add（支持 Grid / Axes / Point Cloud / Pose / Log View）
                    Item {
                        width: parent.width
                        height: Theme.controlHeight

                        Text {
                            anchors.left: parent.left
                            anchors.leftMargin: Theme.spacingXs
                            anchors.verticalCenter: parent.verticalCenter
                            text: "RENDERERS"
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeXs
                            font.weight: Font.DemiBold
                            color: Theme.textMuted
                        }

                        AppButton {
                            id: addRendererBtn
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: "+ Add"
                            implicitWidth: 58
                            onClicked: {
                                mainWindow.openPopup(
                                    "add_renderer",
                                    addRendererBtn,
                                    [
                                        { id: "grid", label: "Grid", checked: false },
                                        { id: "axes", label: "Axes", checked: false },
                                        { id: "point_cloud", label: "Point Cloud", checked: false },
                                        { id: "pose", label: "Pose", checked: false },
                                        { id: "log_view", label: "Log View", checked: false }
                                    ],
                                    function(kind) { AppViewModel.addRenderer(kind) },
                                    false,
                                    132
                                )
                            }
                        }
                    }

                    // 统一渲染器列表：最左 Checkbox，最右展开箭头，无关闭叉（右键菜单折叠/展开与移除）
                    Column {
                        width: parent.width
                        spacing: Theme.spacingXs

                        Repeater {
                            model: AppViewModel.renderersModel

                            Rectangle {
                                id: rendererCard
                                required property var modelData
                                width: sidebarColumn.width
                                height: cardColumn.implicitHeight + 2
                                color: Theme.bgElevated
                                border.width: 1
                                border.color: Theme.borderSubtle
                                radius: Theme.radiusSm

                                Column {
                                    id: cardColumn
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 1

                                    // 渲染器标题行：除左侧 Checkbox 外整行左键单击折叠/展开，右键弹出上下文菜单；右侧三角仅为状态字符
                                    Rectangle {
                                        id: headerBar
                                        width: parent.width
                                        height: 26
                                        color: Theme.bgHeader

                                        // 整行交互热区（左键折叠/展开，右键弹出 Expand/Collapse、Duplicate、Remove）
                                        MouseArea {
                                            anchors.fill: parent
                                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: function(mouse) {
                                                const rid = modelData.id
                                                const isExp = Boolean(modelData.expanded)
                                                if (mouse.button === Qt.LeftButton) {
                                                    AppViewModel.setRendererExpanded(rid, !isExp)
                                                    return
                                                }
                                                const pt = headerBar.mapToItem(popupOverlay, mouse.x, mouse.y)
                                                const canUp = Boolean(modelData.canMoveUp)
                                                const canDown = Boolean(modelData.canMoveDown)
                                                mainWindow.openContextMenu(
                                                    "ctx_" + rid,
                                                    pt.x,
                                                    pt.y,
                                                    [
                                                        {
                                                            id: "toggle_expand",
                                                            label: isExp ? "Collapse" : "Expand",
                                                            checked: false
                                                        },
                                                        {
                                                            id: "move_up",
                                                            label: "Move Up",
                                                            checked: false,
                                                            enabled: canUp
                                                        },
                                                        {
                                                            id: "move_down",
                                                            label: "Move Down",
                                                            checked: false,
                                                            enabled: canDown
                                                        },
                                                        {
                                                            id: "duplicate",
                                                            label: "Duplicate",
                                                            checked: false
                                                        },
                                                        {
                                                            id: "remove",
                                                            label: "Remove",
                                                            checked: false
                                                        }
                                                    ],
                                                    function(action) {
                                                        if (action === "toggle_expand") {
                                                            AppViewModel.setRendererExpanded(rid, !isExp)
                                                        } else if (action === "move_up") {
                                                            AppViewModel.moveRenderer(rid, "up")
                                                        } else if (action === "move_down") {
                                                            AppViewModel.moveRenderer(rid, "down")
                                                        } else if (action === "duplicate") {
                                                            AppViewModel.duplicateRenderer(rid)
                                                        } else if (action === "remove") {
                                                            AppViewModel.removeRenderer(rid)
                                                        }
                                                    },
                                                    128
                                                )
                                            }
                                        }

                                        // 最左侧：渲染器启用复选框（置于整行热区之上，点击仅切换启用状态）
                                        Item {
                                            id: enableCheck
                                            anchors.left: parent.left
                                            anchors.leftMargin: 4
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 18
                                            height: 18

                                            Rectangle {
                                                width: 12
                                                height: 12
                                                radius: 1
                                                anchors.centerIn: parent
                                                color: Theme.bgBase
                                                border.width: 1
                                                border.color: modelData.enabled
                                                                  ? Theme.borderAccent
                                                                  : Theme.borderStrong

                                                Rectangle {
                                                    anchors.fill: parent
                                                    anchors.margins: 2
                                                    visible: Boolean(modelData.enabled)
                                                    color: Theme.accent
                                                }
                                            }

                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: AppViewModel.setRendererEnabled(
                                                    modelData.id, !modelData.enabled)
                                            }
                                        }

                                        // 中间：渲染器显示名称
                                        Text {
                                            anchors.left: enableCheck.right
                                            anchors.leftMargin: Theme.spacingXs
                                            anchors.right: foldIndicator.left
                                            anchors.rightMargin: Theme.spacingXs
                                            anchors.verticalCenter: parent.verticalCenter
                                            elide: Text.ElideRight
                                            text: modelData.name
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeSm
                                            color: modelData.enabled ? Theme.textPrimary : Theme.textMuted
                                        }

                                        // 最右侧：纯状态指示三角（无悬浮高亮与按下态，与 Camera 条目完全一致）
                                        Text {
                                            id: foldIndicator
                                            anchors.right: parent.right
                                            anchors.rightMargin: Theme.spacingSm
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: modelData.expanded ? "▾" : "▸"
                                            font.pixelSize: 10
                                            color: Theme.textSecondary
                                        }
                                    }

                                    // 展开后的可配置属性区
                                    Column {
                                        visible: Boolean(modelData.expanded)
                                        width: parent.width
                                        padding: Theme.spacingSm
                                        spacing: Theme.spacingXs

                                        readonly property int propRowWidth: parent.width - Theme.spacingSm * 2
                                        readonly property int labelColWidth: 78

                                        // 通用属性：Name
                                        Item {
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Name"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            Rectangle {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                height: Theme.controlHeight
                                                radius: Theme.radiusSm
                                                color: Theme.bgBase
                                                border.width: 1
                                                border.color: nameInput.activeFocus
                                                                  ? Theme.borderAccent
                                                                  : Theme.borderSubtle
                                                clip: true

                                                TextInput {
                                                    id: nameInput
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 6
                                                    anchors.rightMargin: 6
                                                    verticalAlignment: TextInput.AlignVCenter
                                                    text: modelData.name
                                                    font.family: Theme.fontFamily
                                                    font.pixelSize: Theme.fontSizeXs
                                                    color: Theme.textPrimary
                                                    selectByMouse: true
                                                    onEditingFinished: {
                                                        if (text.trim().length > 0 && text !== modelData.name) {
                                                            AppViewModel.setRendererName(modelData.id, text.trim())
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- Grid 专用属性 ----------
                                        Item {
                                            visible: modelData.kind === "grid"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Resolution"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: gridResDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.gridResolution.toString() + " m"
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("gres_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["0.25 m", "0.5 m", "1 m", "2 m"]
                                                    mainWindow.openPopup(
                                                        "gres_" + rid,
                                                        gridResDrop,
                                                        mainWindow.buildCheckItems(opts, gridResDrop.currentValue, false),
                                                        function(val) {
                                                            AppViewModel.setRendererGridResolution(rid, parseFloat(val))
                                                        },
                                                        false,
                                                        gridResDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "grid"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Subdivisions"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: gridSubDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.gridSubdivisions.toString()
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("gsub_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["2", "4", "5", "10"]
                                                    mainWindow.openPopup(
                                                        "gsub_" + rid,
                                                        gridSubDrop,
                                                        mainWindow.buildCheckItems(opts, gridSubDrop.currentValue, false),
                                                        function(val) {
                                                            AppViewModel.setRendererGridSubdivisions(rid, parseInt(val))
                                                        },
                                                        false,
                                                        gridSubDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "grid"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Major Cells"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: gridMajorDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.gridMajorCells.toString()
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("gmaj_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["4", "8", "12", "20"]
                                                    mainWindow.openPopup(
                                                        "gmaj_" + rid,
                                                        gridMajorDrop,
                                                        mainWindow.buildCheckItems(opts, gridMajorDrop.currentValue, false),
                                                        function(val) {
                                                            AppViewModel.setRendererGridMajorCells(rid, parseInt(val))
                                                        },
                                                        false,
                                                        gridMajorDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        // ---------- Axes 专用属性 ----------
                                        Item {
                                            visible: modelData.kind === "axes"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Style"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: axesStyleDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.axesStyle
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("astyle_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["rgb", "solid", "custom"]
                                                    mainWindow.openPopup(
                                                        "astyle_" + rid,
                                                        axesStyleDrop,
                                                        mainWindow.buildCheckItems(opts, modelData.axesStyle, false),
                                                        function(val) { AppViewModel.setRendererAxesStyle(rid, val) },
                                                        false,
                                                        axesStyleDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        // Axes 逐轴独立选色（仅 custom 风格显示）
                                        Item {
                                            visible: modelData.kind === "axes" && modelData.axesStyle === "custom"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "X Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: axisXDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.axisXColor
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("ax_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "ax_" + rid,
                                                        axisXDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colorPresets, modelData.axisXColor, false),
                                                        function(val) { AppViewModel.setRendererAxisColor(rid, "x", val) },
                                                        false,
                                                        axisXDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "axes" && modelData.axesStyle === "custom"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Y Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: axisYDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.axisYColor
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("ay_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "ay_" + rid,
                                                        axisYDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colorPresets, modelData.axisYColor, false),
                                                        function(val) { AppViewModel.setRendererAxisColor(rid, "y", val) },
                                                        false,
                                                        axisYDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "axes" && modelData.axesStyle === "custom"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Z Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: axisZDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.axisZColor
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("az_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "az_" + rid,
                                                        axisZDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colorPresets, modelData.axisZColor, false),
                                                        function(val) { AppViewModel.setRendererAxisColor(rid, "z", val) },
                                                        false,
                                                        axisZDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        // ---------- 数据绑定 Topic（动态刷新 + 末尾固定 Custom... 手动添加） ----------
                                        Item {
                                            visible: modelData.kind === "point_cloud" ||
                                                     modelData.kind === "pose" ||
                                                     modelData.kind === "log_view"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Topic"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: topicDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.topic
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("topic_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const curTopic = modelData.topic
                                                    mainWindow.openPopup(
                                                        "topic_" + rid,
                                                        topicDrop,
                                                        mainWindow.buildCheckItems(modelData.availableTopics, curTopic, true),
                                                        function(val) {
                                                            if (val === mainWindow.customSentinel) {
                                                                mainWindow.openCustomTopicPrompt(
                                                                    "Custom Topic",
                                                                    curTopic === "None" ? "" : curTopic,
                                                                    function(customVal) {
                                                                        AppViewModel.setRendererTopic(rid, customVal)
                                                                    }
                                                                )
                                                            } else {
                                                                AppViewModel.setRendererTopic(rid, val)
                                                            }
                                                        },
                                                        false,
                                                        topicDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        // ---------- 点云两级同步配置：1) 唯一 Pose Type（预定义表）；2) Pose Topic（动态 + Custom...） ----------
                                        Item {
                                            visible: modelData.kind === "point_cloud"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Pose Type"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: syncTypeDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.syncPoseType
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("stype_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "stype_" + rid,
                                                        syncTypeDrop,
                                                        mainWindow.buildCheckItems(
                                                            modelData.supportedSyncPoseTypes,
                                                            modelData.syncPoseType,
                                                            false
                                                        ),
                                                        function(val) { AppViewModel.setRendererSyncPoseType(rid, val) },
                                                        false,
                                                        syncTypeDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "point_cloud" &&
                                                     modelData.syncPoseType !== "None"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Pose Topic"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: syncTopicDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.syncPoseTopic
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("stopic_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const curPoseTopic = modelData.syncPoseTopic
                                                    mainWindow.openPopup(
                                                        "stopic_" + rid,
                                                        syncTopicDrop,
                                                        mainWindow.buildCheckItems(
                                                            modelData.availableSyncPoseTopics,
                                                            curPoseTopic,
                                                            true
                                                        ),
                                                        function(val) {
                                                            if (val === mainWindow.customSentinel) {
                                                                mainWindow.openCustomTopicPrompt(
                                                                    "Custom Sync Pose Topic",
                                                                    curPoseTopic === "None" ? "" : curPoseTopic,
                                                                    function(customVal) {
                                                                        AppViewModel.setRendererSyncPoseTopic(rid, customVal)
                                                                    }
                                                                )
                                                            } else {
                                                                AppViewModel.setRendererSyncPoseTopic(rid, val)
                                                            }
                                                        },
                                                        false,
                                                        syncTopicDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        // ---------- 通用颜色下拉（Grid / Axes(solid) / PointCloud / Pose） ----------
                                        Item {
                                            visible: modelData.kind === "grid" ||
                                                     (modelData.kind === "axes" && modelData.axesStyle === "solid") ||
                                                     modelData.kind === "point_cloud" ||
                                                     modelData.kind === "pose"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: colorDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.colorName
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("color_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "color_" + rid,
                                                        colorDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colorPresets, modelData.colorName, false),
                                                        function(val) { AppViewModel.setRendererColor(rid, val) },
                                                        false,
                                                        colorDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        // ---------- 尺寸/缩放/长度（PointCloud / Pose / Axes） ----------
                                        Item {
                                            visible: modelData.kind === "point_cloud" ||
                                                     modelData.kind === "pose" ||
                                                     modelData.kind === "axes"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: {
                                                    if (modelData.kind === "point_cloud") {
                                                        return "Point Size"
                                                    }
                                                    if (modelData.kind === "axes") {
                                                        return "Length"
                                                    }
                                                    return "Scale"
                                                }
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: sizeDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.kind === "point_cloud"
                                                                  ? Math.round(modelData.pointSize).toString()
                                                                  : modelData.pointSize.toFixed(1)
                                                externalPopup: true
                                                expanded: mainWindow.popupOpen &&
                                                          mainWindow.activePopupTag === ("size_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = modelData.kind === "point_cloud"
                                                                     ? ["2", "3", "4", "6"]
                                                                     : (modelData.kind === "axes"
                                                                            ? ["1.0", "2.5", "5.0", "8.0"]
                                                                            : ["0.8", "1.2", "1.8", "2.4"])
                                                    mainWindow.openPopup(
                                                        "size_" + rid,
                                                        sizeDrop,
                                                        mainWindow.buildCheckItems(opts, sizeDrop.currentValue, false),
                                                        function(val) {
                                                            AppViewModel.setRendererPointSize(rid, parseFloat(val))
                                                        },
                                                        false,
                                                        sizeDrop.width
                                                    )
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

        // 左侧边栏可拖拽调宽分隔线（视觉 1px 硬线 + 5px 拖拽热区）
        Rectangle {
            id: leftDivider
            visible: leftPanel.visible
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: leftPanel.right
            width: 1
            color: leftResizeMouse.containsMouse || leftResizeMouse.pressed
                       ? Theme.borderAccent
                       : Theme.borderSubtle

            MouseArea {
                id: leftResizeMouse
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                width: 6
                hoverEnabled: true
                cursorShape: Qt.SplitHCursor

                property real pressGlobalX: 0
                property int startWidth: 272

                onPressed: function(mouse) {
                    pressGlobalX = mapToItem(workspaceArea, mouse.x, 0).x
                    startWidth = mainWindow.leftPanelWidth
                }

                onPositionChanged: function(mouse) {
                    if (!pressed) {
                        return
                    }
                    const curX = mapToItem(workspaceArea, mouse.x, 0).x
                    const nextW = Math.round(startWidth + (curX - pressGlobalX))
                    mainWindow.leftPanelWidth = Math.max(210, Math.min(480, nextW))
                }

                onReleased: {
                    AppViewModel.setPanelWidths(mainWindow.leftPanelWidth, mainWindow.rightPanelWidth)
                }
            }
        }

        // 中央独立 OpenGL 3.3 Core 视口
        Item {
            id: viewportContainer
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: leftPanel.visible ? leftDivider.right : parent.left
            anchors.right: rightDockArea.visible ? rightDivider.left : parent.right
            clip: true

            GlViewport {
                id: glViewport
                anchors.fill: parent

                showGrid: AppViewModel.showGrid
                showAxes: AppViewModel.showAxes
                lightTheme: AppViewModel.isLightTheme
                sceneRevision: AppViewModel.sceneRevision
                yawDeg: AppViewModel.cameraYawDeg
                pitchDeg: AppViewModel.cameraPitchDeg
                distance: AppViewModel.cameraDistance
                targetX: AppViewModel.cameraTargetX
                targetY: AppViewModel.cameraTargetY
                targetZ: AppViewModel.cameraTargetZ

                onCameraInteractionRequested: function(yaw, pitch, dist, tx, ty, tz) {
                    AppViewModel.setCamera(yaw, pitch, dist, tx, ty, tz)
                }
            }

            // 3D 可视窗口左上角高亮绿色当前时间戳 HUD
            Text {
                id: timestampHud
                objectName: "timestampHud"
                visible: AppViewModel.currentTimestampHudText.length > 0
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.margins: Theme.spacingMd
                text: AppViewModel.currentTimestampHudText
                font.family: Theme.monoFontFamily
                font.pixelSize: Theme.fontSizeLg
                font.weight: Font.Bold
                color: Theme.isLight ? "#0E8F4B" : "#39E58C"
            }

            // 仅当视角偏离当前工作区默认视角时在右上角同时显示 Save View 与 Reset View；点击任一按钮后均回到默认态并双双隐藏
            Row {
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: Theme.spacingSm
                spacing: Theme.spacingXs
                visible: AppViewModel.isCameraModified

                AppButton {
                    id: saveViewButton
                    objectName: "saveViewButton"
                    text: "Save View"
                    onClicked: AppViewModel.saveDefaultCamera()
                }

                AppButton {
                    id: resetViewButton
                    objectName: "resetViewButton"
                    text: "Reset View"
                    onClicked: AppViewModel.resetCamera()
                }
            }
        }

        // 右侧停靠栏可拖拽调宽分隔线（视觉 1px 硬线 + 6px 拖拽热区）
        Rectangle {
            id: rightDivider
            visible: rightDockArea.visible
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: rightDockArea.left
            width: 1
            color: rightResizeMouse.containsMouse || rightResizeMouse.pressed
                       ? Theme.borderAccent
                       : Theme.borderSubtle

            MouseArea {
                id: rightResizeMouse
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                width: 6
                hoverEnabled: true
                cursorShape: Qt.SplitHCursor

                property real pressGlobalX: 0
                property int startWidth: 360

                onPressed: function(mouse) {
                    pressGlobalX = mapToItem(workspaceArea, mouse.x, 0).x
                    startWidth = mainWindow.rightPanelWidth
                }

                onPositionChanged: function(mouse) {
                    if (!pressed) {
                        return
                    }
                    const curX = mapToItem(workspaceArea, mouse.x, 0).x
                    const nextW = Math.round(startWidth - (curX - pressGlobalX))
                    mainWindow.rightPanelWidth = Math.max(240, Math.min(640, nextW))
                }

                onReleased: {
                    AppViewModel.setPanelWidths(mainWindow.leftPanelWidth, mainWindow.rightPanelWidth)
                }
            }
        }

        // 右侧多停靠容器（LOGS 与 DEBUG & PROBE 可独立打开，同时打开时上下平分）
        Item {
            id: rightDockArea
            visible: AppViewModel.logPanelVisible || AppViewModel.debugPanelVisible
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            width: mainWindow.rightPanelWidth

            readonly property bool bothOpen: AppViewModel.logPanelVisible && AppViewModel.debugPanelVisible

            AppPanel {
                id: logPanel
                objectName: "logPanel"
                visible: AppViewModel.logPanelVisible
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: rightDockArea.bothOpen
                            ? Math.floor((parent.height - 1) * 0.5)
                            : parent.height
                title: "LOGS"
                onCloseRequested: AppViewModel.closeLogPanel()

                ListView {
                    id: logListView
                    anchors.fill: parent
                    anchors.margins: Theme.spacingXs
                    clip: true
                    spacing: 2
                    model: AppViewModel.visibleLogsModel
                    onCountChanged: {
                        if (count > 0) {
                            positionViewAtEnd()
                        }
                    }

                    delegate: Rectangle {
                        required property var modelData
                        width: logListView.width
                        height: logRowText.implicitHeight + 4
                        color: "transparent"

                        Text {
                            id: logRowText
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            wrapMode: Text.WrapAnywhere
                            font.family: Theme.monoFontFamily
                            font.pixelSize: 10
                            color: {
                                if (modelData.level === "ERROR") {
                                    return Theme.statusError
                                }
                                if (modelData.level === "WARN") {
                                    return Theme.statusWarn
                                }
                                if (modelData.level === "DISPATCH") {
                                    return Theme.accent
                                }
                                if (modelData.level === "INFO") {
                                    return Theme.statusInfo
                                }
                                return Theme.textSecondary
                            }
                            text: "[+" + Math.round(modelData.relMs) + "ms] ["
                                + modelData.level + "] " + modelData.message
                        }
                    }
                }
            }

            Rectangle {
                id: rightMidDivider
                visible: rightDockArea.bothOpen
                anchors.top: logPanel.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderSubtle
            }

            AppPanel {
                id: probeDrawer
                objectName: "debugPanel"
                visible: AppViewModel.debugPanelVisible
                anchors.top: rightDockArea.bothOpen ? rightMidDivider.bottom : parent.top
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                title: "DEBUG & PROBE"
                onCloseRequested: AppViewModel.setDebugPanelVisible(false)

                Column {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingSm
                    spacing: Theme.spacingSm

                    Item {
                        width: parent.width
                        height: Theme.controlHeight

                        Row {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 3

                            AppButton {
                                text: "State"
                                implicitWidth: 46
                                horizontalPadding: 6
                                active: mainWindow.activeInspectorTab === "state"
                                onClicked: mainWindow.activeInspectorTab = "state"
                            }

                            AppButton {
                                text: "Snap"
                                implicitWidth: 46
                                horizontalPadding: 6
                                active: mainWindow.activeInspectorTab === "snapshot"
                                onClicked: mainWindow.activeInspectorTab = "snapshot"
                            }

                            AppButton {
                                text: "Buf"
                                implicitWidth: 40
                                horizontalPadding: 6
                                active: mainWindow.activeInspectorTab === "buffer"
                                onClicked: mainWindow.activeInspectorTab = "buffer"
                            }

                            AppButton {
                                text: "Trace"
                                implicitWidth: 48
                                horizontalPadding: 6
                                active: mainWindow.activeInspectorTab === "trace"
                                onClicked: mainWindow.activeInspectorTab = "trace"
                            }

                            AppButton {
                                text: "API"
                                implicitWidth: 40
                                horizontalPadding: 6
                                active: mainWindow.activeInspectorTab === "api"
                                onClicked: mainWindow.activeInspectorTab = "api"
                            }
                        }

                        AppButton {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            visible: mainWindow.activeInspectorTab === "trace"
                            text: "Clear"
                            implicitWidth: 48
                            horizontalPadding: 6
                            onClicked: AppViewModel.clearTrace()
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Theme.borderSubtle
                    }

                    Flickable {
                        width: parent.width
                        height: parent.height - Theme.controlHeight - Theme.spacingSm * 2 - 1
                        contentWidth: width
                        contentHeight: probeOutput.implicitHeight
                        clip: true

                        Text {
                            id: probeOutput
                            width: parent.width
                            wrapMode: Text.WrapAnywhere
                            font.family: Theme.monoFontFamily
                            font.pixelSize: Theme.fontSizeXs
                            color: Theme.textSecondary
                            text: {
                                if (mainWindow.activeInspectorTab === "snapshot") {
                                    return AppViewModel.snapshotProbeJson
                                }
                                if (mainWindow.activeInspectorTab === "buffer") {
                                    return AppViewModel.bufferStatsJson
                                }
                                if (mainWindow.activeInspectorTab === "trace") {
                                    return AppViewModel.traceEventsJson
                                }
                                if (mainWindow.activeInspectorTab === "api") {
                                    return AppViewModel.capabilitiesJson
                                }
                                return AppViewModel.probeStateJson
                            }
                        }
                    }
                }
            }
        }
    }

    // -------------------- 底部时间轴 + 播放控制与速度控制面板 --------------------
    Rectangle {
        id: playbackBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: statusStrip.visible ? statusStrip.top : parent.bottom
        height: 92
        color: Theme.bgSurface

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.borderSubtle
        }

        Column {
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingMd
            anchors.rightMargin: Theme.spacingMd
            anchors.topMargin: Theme.spacingSm
            anchors.bottomMargin: Theme.spacingXs
            spacing: Theme.spacingXs

            AppTimelineSlider {
                id: timelineSlider
                width: parent.width
                hasData: AppViewModel.hasPlaybackData
                startTsMs: AppViewModel.startTsMs
                currentTsMs: AppViewModel.currentTsMs
                maxPlayedTsMs: AppViewModel.maxPlayedTsMs
                loadedEndTsMs: AppViewModel.loadedEndTsMs
                onSeekRequested: function(tsMs) {
                    AppViewModel.seekTo(tsMs)
                }
            }

            Item {
                width: parent.width
                height: 40

                Row {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacingXs

                    AppButton {
                        text: AppViewModel.isPlaying ? "Pause" : "Play"
                        primary: AppViewModel.isPlaying
                        implicitWidth: 58
                        enabledState: AppViewModel.logDirectory.length > 0
                        onClicked: AppViewModel.togglePlayPause()
                    }

                    AppButton {
                        text: "Stop"
                        implicitWidth: 54
                        enabledState: AppViewModel.playbackStatus !== "stopped"
                        onClicked: AppViewModel.stopPlayback()
                    }

                    Rectangle {
                        width: 1
                        height: 18
                        anchors.verticalCenter: parent.verticalCenter
                        color: Theme.borderSubtle
                    }

                    AppButton {
                        text: "Prev"
                        implicitWidth: 50
                        enabledState: AppViewModel.hasPlaybackData
                        onClicked: AppViewModel.stepPrev()
                    }

                    AppButton {
                        text: "Next"
                        implicitWidth: 50
                        enabledState: AppViewModel.hasPlaybackData
                        onClicked: AppViewModel.stepNext()
                    }

                    Item {
                        width: Theme.spacingXs
                        height: 1
                    }

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Step"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        color: Theme.textSecondary
                    }

                    AppDropdown {
                        id: stepFilterDropdown
                        implicitWidth: 164
                        currentValue: AppViewModel.stepFilter
                        externalPopup: true
                        expanded: mainWindow.popupOpen && mainWindow.activePopupTag === "step_filter"
                        onToggleRequested: {
                            mainWindow.openPopup(
                                "step_filter",
                                stepFilterDropdown,
                                mainWindow.buildCheckItems(AppViewModel.stepOptions, AppViewModel.stepFilter, false),
                                function(val) { AppViewModel.setStepFilter(val) },
                                false,
                                stepFilterDropdown.width
                            )
                        }
                    }
                }

                // 独立自洽的播放速度控制器（自动绑定持久化的常规恢复档位）
                AppSpeedController {
                    objectName: "speedController"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    targetSpeed: AppViewModel.targetSpeed
                    previousSpeedBeforeMax: AppViewModel.lastNormalSpeed
                    actualSpeedText: AppViewModel.actualSpeedText
                    onSpeedChanged: function(nextSpeed) {
                        AppViewModel.setTargetSpeed(nextSpeed)
                    }
                }
            }
        }
    }

    // -------------------- 最底部工业风状态条 --------------------
    AppStatusStrip {
        id: statusStrip
        visible: AppViewModel.statusBarVisible
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        message: AppViewModel.statusMessage
        level: AppViewModel.statusLevel
        rightInfo: AppViewModel.statusRightInfo
    }
}
