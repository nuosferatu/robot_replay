import QtQuick
import QtQuick.Window
import QtQml
import RobotReplay
import RobotReplay.App 1.0
import RobotReplay.Render 1.0

// 主窗口视图：
// - 全平台统一无边框直角窗口 + 1px 外框 + 自绘标题/菜单二合一顶栏（AppWindowFrame + AppTitleBar）；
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
    flags: Qt.Window | Qt.FramelessWindowHint

    readonly property alias appMenuBar: mainWindowFrame.menuBarItem
    readonly property alias mainTitleBar: mainWindowFrame.titleBarItem

    // 停靠边栏可调宽度（随工作区自动同步并在拖拽结束时写回）
    property int leftPanelWidth: 272
    property int rightPanelWidth: 360
    property string activeInspectorTab: "state"

    // 统一顶层弹窗托管状态（所有下拉与右键菜单共用，自动互斥、永不被裁切）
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
    property var activePopupHostWindow: null
    readonly property bool anyPopupOpen: popupOpen ||
                                         (activePopupHostWindow ? activePopupHostWindow.popupOpen : false)
    readonly property string anyActivePopupTag: popupOpen
                                                    ? activePopupTag
                                                    : (activePopupHostWindow ? activePopupHostWindow.activePopupTag : "")

    // 手动输入自定义 Topic 弹窗状态
    property bool customTopicModalOpen: false
    property string customTopicTitle: "Add Custom Topic"
    property string customTopicValue: ""
    property var customTopicCallback: null
    onCustomTopicModalOpenChanged: {
        if (AppViewModel.debugPanelVisible) {
            Qt.callLater(refreshUiDebugFrames)
        }
    }

    // 未保存工作区变更确认弹窗状态（仅在 Preferences 开启 Unsaved Prompt 时触发）
    property bool unsavedModalOpen: false
    property string pendingUnsavedAction: ""
    property string pendingWorkspaceTarget: ""
    property bool allowCloseNow: false

    // “关于”与自建日志目录选择器独立模态窗口开关状态
    property bool aboutWindowOpen: false
    property bool directoryPickerOpen: false

    // UI 布局调试器状态（Debug 面板 UI 标签页：列出所有 UI 元素并可勾选绘制实时 Frame 边框）
    // - 使用持久化 ListModel 原地更新属性，避免勾选/全选/定时刷新导致 ListView 滚回顶部；
    // - 使用有序数组 uiDebugSelectionOrder 严格记录勾选先后顺序，确保后打开的标签始终叠加在最上层。
    property var uiDebugSelectionOrder: []
    property var uiDebugFrames: []
    property bool uiDebugShowLabels: true
    readonly property bool uiDebugSecondaryActive: AppViewModel.debugPanelVisible &&
                                                   uiDebugSelectionOrder.length > 0
    readonly property var uiDebugPalette: [
        "#FF4D6D", "#00C8FF", "#FFB703", "#39E58C", "#B565FF", "#FF7B00"
    ]

    ListModel {
        id: uiDebugListModel
    }

    // 持久化多 LogView 列表模型：原地增量同步各 LogView 渲染器，确保切换焦点、改名或回放刷新时不重建独立窗口与滚动位置
    ListModel {
        id: logViewsListModel
    }
    property var logViewAvailableTagsMap: ({})
    property int logPanelLayoutRevision: 0

    // 当前打开的独立窗口列表模型（供顶部 Window 菜单动态列出并支持点击置前与对勾高亮）
    ListModel {
        id: openDetachedWindowsModel
    }
    property var detachedWindowRefMap: ({})

    // 统一自绘 QML 顶栏菜单与各窗口独立布局状态（与是否勾选显示完全正交：Dock / Float Window）
    property string displaysPosition: "dock"
    property string selectionPosition: "dock"
    property string detailsPosition: "dock"
    property string imagesPosition: "dock"
    property string debugPosition: "dock"
    property var logViewPositions: ({})
    property int customMenuRevision: 0

    // 仅在回放完全停止（stopped）时允许切换日志目录、切换工作区及打开参数配置窗口
    readonly property bool playbackStopped: AppViewModel.playbackStatus === "stopped"
    onPlaybackStoppedChanged: {
        if (!playbackStopped) {
            if (popupOpen && (activePopupTag === "log_history" || activePopupTag === "workspace")) {
                closePopup()
            }
            if (unsavedModalOpen && pendingUnsavedAction === "switch_workspace") {
                unsavedModalOpen = false
                pendingUnsavedAction = ""
                pendingWorkspaceTarget = ""
            }
        }
        customMenuRevision++
    }

    readonly property var colorPresets: ["gray", "cyan", "green", "amber", "red", "blue", "white"]
    readonly property var colormapPresets: ["jet", "turbo", "viridis", "plasma", "rainbow", "grayscale"]
    readonly property string customSentinel: "__custom_topic__"

    function fmtNum(val) {
        const n = Number(val)
        if (isNaN(n)) {
            return "0"
        }
        return Number(n.toFixed(4)).toString()
    }

    function resolveDetachedHost(item) {
        let cur = item
        while (cur) {
            if (cur.hostedWindowRef) {
                return cur.hostedWindowRef
            }
            cur = cur.parent
        }
        return null
    }

    function isPopupActive(tag) {
        return anyPopupOpen && anyActivePopupTag === tag
    }

    function findLogPanelView(rendererId) {
        for (let i = 0; i < logPanelsRepeater.count; ++i) {
            const item = logPanelsRepeater.itemAt(i)
            if (item && item.rendererId === rendererId) {
                return item
            }
        }
        return null
    }

    function isLogViewDetached(rendererId) {
        void logPanelLayoutRevision
        const item = findLogPanelView(rendererId)
        return item ? Boolean(item.detached) : false
    }

    function isLogViewStatusBarVisible(rendererId) {
        void logPanelLayoutRevision
        const item = findLogPanelView(rendererId)
        return item ? Boolean(item.statusBarVisible) : true
    }

    function getLogViewPosition(rendererId) {
        return (logViewPositions && logViewPositions[rendererId] === "float") ? "float" : "dock"
    }

    function updateLogViewPositionStore(rendererId, pos) {
        if (!rendererId || rendererId.length === 0) {
            return
        }
        const normalized = (pos === "float") ? "float" : "dock"
        if (getLogViewPosition(rendererId) === normalized) {
            return
        }
        let next = {}
        for (let k in logViewPositions) {
            next[k] = logViewPositions[k]
        }
        next[rendererId] = normalized
        logViewPositions = next
        customMenuRevision++
    }

    function setDisplaysPosition(pos) {
        const normalized = (pos === "float") ? "float" : "dock"
        displaysPosition = normalized
        if (AppViewModel.leftPanelVisible) {
            if (normalized === "float") {
                leftPanel.floatToWindow()
            } else {
                leftPanel.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleDisplaysVisibility() {
        if (AppViewModel.leftPanelVisible) {
            AppViewModel.setLeftPanelVisible(false)
        } else {
            AppViewModel.setLeftPanelVisible(true)
            if (displaysPosition === "float") {
                leftPanel.floatToWindow()
            } else {
                leftPanel.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function setSelectionPosition(pos) {
        const normalized = (pos === "float") ? "float" : "dock"
        selectionPosition = normalized
        if (AppViewModel.selectionPanelVisible) {
            if (normalized === "float") {
                selectionPanel.floatToWindow()
            } else {
                selectionPanel.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleSelectionVisibility() {
        if (AppViewModel.selectionPanelVisible) {
            AppViewModel.setSelectionPanelVisible(false)
        } else {
            AppViewModel.setSelectionPanelVisible(true)
            if (selectionPosition === "float") {
                selectionPanel.floatToWindow()
            } else {
                selectionPanel.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function setDebugPosition(pos) {
        const normalized = (pos === "float") ? "float" : "dock"
        debugPosition = normalized
        if (AppViewModel.debugPanelVisible) {
            if (normalized === "float") {
                probeDrawer.floatToWindow()
            } else {
                probeDrawer.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function setDetailsPosition(pos) {
        const normalized = (pos === "float") ? "float" : "dock"
        detailsPosition = normalized
        if (AppViewModel.detailsPanelVisible) {
            if (normalized === "float") {
                detailsPanel.floatToWindow()
            } else {
                detailsPanel.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleDetailsVisibility() {
        if (AppViewModel.detailsPanelVisible) {
            AppViewModel.setDetailsPanelVisible(false)
        } else {
            AppViewModel.setDetailsPanelVisible(true)
            if (detailsPosition === "float") {
                detailsPanel.floatToWindow()
            } else {
                detailsPanel.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function setImagesPosition(pos) {
        const normalized = (pos === "float") ? "float" : "dock"
        imagesPosition = normalized
        if (AppViewModel.imagesPanelVisible) {
            if (normalized === "float") {
                imagesPanel.floatToWindow()
            } else {
                imagesPanel.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleImagesVisibility() {
        if (AppViewModel.imagesPanelVisible) {
            AppViewModel.setImagesPanelVisible(false)
        } else {
            AppViewModel.setImagesPanelVisible(true)
            if (imagesPosition === "float") {
                imagesPanel.floatToWindow()
            } else {
                imagesPanel.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleDebugVisibility() {
        if (AppViewModel.debugPanelVisible) {
            AppViewModel.setDebugPanelVisible(false)
        } else {
            AppViewModel.setDebugPanelVisible(true)
            if (debugPosition === "float") {
                probeDrawer.floatToWindow()
            } else {
                probeDrawer.dockToSidebar()
            }
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function setLogViewPosition(rendererId, pos) {
        const normalized = (pos === "float") ? "float" : "dock"
        updateLogViewPositionStore(rendererId, normalized)
        const view = findLogPanelView(rendererId)
        if (view && view.panelEnabled) {
            if (normalized === "float") {
                view.floatToWindow()
            } else {
                view.dockToSidebar()
            }
        }
        logPanelLayoutRevision++
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleLogViewVisibility(rendererId) {
        const view = findLogPanelView(rendererId)
        const currentlyEnabled = view ? Boolean(view.panelEnabled) : false
        if (currentlyEnabled) {
            AppViewModel.setRendererEnabled(rendererId, false)
        } else {
            AppViewModel.setRendererEnabled(rendererId, true)
            const targetView = findLogPanelView(rendererId)
            if (targetView) {
                if (getLogViewPosition(rendererId) === "float") {
                    targetView.floatToWindow()
                } else {
                    targetView.dockToSidebar()
                }
            }
        }
        logPanelLayoutRevision++
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function buildCustomMenuBarModel(rev, wsModified, leftVis, selVis, detailsVis, imagesVis, debugVis, statusVis, dispPos, selPos, detPos, imgPos, dbgPos, dispStatusVis, selStatusVis, detStatusVis, imgStatusVis, dbgStatusVis, actWin, isStopped) {
        void rev
        void actWin

        // 1. View 第一组：Layout（各窗口与主状态栏的显示/隐藏勾选开关）
        let viewItems = [
            { type: "section", id: "view_layout", label: "Layout" },
            {
                id: "view_toggle_displays",
                label: "Displays Panel",
                checkable: true,
                checked: Boolean(leftVis)
            },
            {
                id: "view_toggle_selection",
                label: "Selection Panel",
                checkable: true,
                checked: Boolean(selVis)
            },
            {
                id: "view_toggle_details",
                label: "Details Panel",
                checkable: true,
                checked: Boolean(detailsVis)
            },
            {
                id: "view_toggle_images",
                label: "Images Panel",
                checkable: true,
                checked: Boolean(imagesVis)
            }
        ]
        for (let i = 0; i < logViewsListModel.count; ++i) {
            const entry = logViewsListModel.get(i)
            viewItems.push({
                id: "view_toggle_log_" + entry.rendererId,
                label: "Logs Panel - " + entry.logName,
                checkable: true,
                checked: Boolean(entry.logEnabled)
            })
        }
        viewItems.push(
            {
                id: "view_toggle_debug",
                label: "Debug Panel",
                checkable: true,
                checked: Boolean(debugVis)
            },
            {
                id: "view_toggle_main_status_bar",
                label: "Main Status Bar",
                checkable: true,
                checked: Boolean(statusVis)
            },
            { type: "separator" },
            { type: "section", id: "view_options", label: "Options" },
            // 2. View 第二组：各窗口选项（Dock Window / Float Window）与仅浮动态可用的 Status Bar
            {
                id: "view_pos_displays",
                label: "Displays Panel",
                submenu: [
                    {
                        id: "view_pos_displays_dock",
                        label: "Dock Window",
                        checkable: true,
                        checked: dispPos !== "float"
                    },
                    {
                        id: "view_pos_displays_float",
                        label: "Float Window",
                        checkable: true,
                        checked: dispPos === "float"
                    },
                    { type: "separator" },
                    {
                        id: "view_pos_displays_status_bar",
                        label: "Status Bar",
                        checkable: true,
                        checked: Boolean(dispStatusVis),
                        enabled: dispPos === "float"
                    }
                ]
            },
            {
                id: "view_pos_selection",
                label: "Selection Panel",
                submenu: [
                    {
                        id: "view_pos_selection_dock",
                        label: "Dock Window",
                        checkable: true,
                        checked: selPos !== "float"
                    },
                    {
                        id: "view_pos_selection_float",
                        label: "Float Window",
                        checkable: true,
                        checked: selPos === "float"
                    },
                    { type: "separator" },
                    {
                        id: "view_pos_selection_status_bar",
                        label: "Status Bar",
                        checkable: true,
                        checked: Boolean(selStatusVis),
                        enabled: selPos === "float"
                    }
                ]
            },
            {
                id: "view_pos_details",
                label: "Details Panel",
                submenu: [
                    {
                        id: "view_pos_details_dock",
                        label: "Dock Window",
                        checkable: true,
                        checked: detPos !== "float"
                    },
                    {
                        id: "view_pos_details_float",
                        label: "Float Window",
                        checkable: true,
                        checked: detPos === "float"
                    },
                    { type: "separator" },
                    {
                        id: "view_pos_details_status_bar",
                        label: "Status Bar",
                        checkable: true,
                        checked: Boolean(detStatusVis),
                        enabled: detPos === "float"
                    }
                ]
            },
            {
                id: "view_pos_images",
                label: "Images Panel",
                submenu: [
                    {
                        id: "view_pos_images_dock",
                        label: "Dock Window",
                        checkable: true,
                        checked: imgPos !== "float"
                    },
                    {
                        id: "view_pos_images_float",
                        label: "Float Window",
                        checkable: true,
                        checked: imgPos === "float"
                    },
                    { type: "separator" },
                    {
                        id: "view_pos_images_status_bar",
                        label: "Status Bar",
                        checkable: true,
                        checked: Boolean(imgStatusVis),
                        enabled: imgPos === "float"
                    }
                ]
            }
        )
        for (let i = 0; i < logViewsListModel.count; ++i) {
            const entry = logViewsListModel.get(i)
            const logPos = getLogViewPosition(entry.rendererId)
            viewItems.push({
                id: "view_pos_log_" + entry.rendererId,
                label: "Logs Panel - " + entry.logName,
                submenu: [
                    {
                        id: "view_pos_log_" + entry.rendererId + "_dock",
                        label: "Dock Window",
                        checkable: true,
                        checked: logPos !== "float"
                    },
                    {
                        id: "view_pos_log_" + entry.rendererId + "_float",
                        label: "Float Window",
                        checkable: true,
                        checked: logPos === "float"
                    },
                    { type: "separator" },
                    {
                        id: "view_pos_log_" + entry.rendererId + "_status_bar",
                        label: "Status Bar",
                        checkable: true,
                        checked: isLogViewStatusBarVisible(entry.rendererId),
                        enabled: logPos === "float"
                    }
                ]
            })
        }
        viewItems.push({
            id: "view_pos_debug",
            label: "Debug Panel",
            submenu: [
                {
                    id: "view_pos_debug_dock",
                    label: "Dock Window",
                    checkable: true,
                    checked: dbgPos !== "float"
                },
                {
                    id: "view_pos_debug_float",
                    label: "Float Window",
                    checkable: true,
                    checked: dbgPos === "float"
                },
                { type: "separator" },
                {
                    id: "view_pos_debug_status_bar",
                    label: "Status Bar",
                    checkable: true,
                    checked: Boolean(dbgStatusVis),
                    enabled: dbgPos === "float"
                }
            ]
        })

        // 3. Window 菜单：仅列出当前所有已打开窗口名称，点击置前
        let windowItems = [
            {
                id: "window_activate_main",
                label: mainWindow.title,
                checkable: true,
                checked: mainWindow.isWindowActive(mainWindow)
            }
        ]
        for (let i = 0; i < openDetachedWindowsModel.count; ++i) {
            const winEntry = openDetachedWindowsModel.get(i)
            const winRef = mainWindow.detachedWindowRefMap[winEntry.winKey]
            windowItems.push({
                id: "window_activate_" + winEntry.winKey,
                label: winEntry.winTitle,
                checkable: true,
                checked: mainWindow.isWindowActive(winRef)
            })
        }

        return [
            {
                id: "app",
                iconSource: "qrc:/ui_icons/robot-replay.png",
                iconSize: 17,
                items: [
                    { id: "app_about", label: "About" },
                    { type: "separator" },
                    { id: "app_preferences", label: "Preferences..." },
                    { type: "separator" },
                    { id: "app_quit", label: "Quit" }
                ]
            },
            {
                id: "file",
                title: "File",
                items: [
                    { id: "file_open_log_dir", label: "Open Log Directory...", enabled: Boolean(isStopped) },
                    { type: "separator" },
                    { id: "file_save_layout", label: "Save Layout", enabled: Boolean(wsModified) },
                    { id: "file_revert_layout", label: "Revert Layout Changes", enabled: Boolean(wsModified) }
                ]
            },
            {
                id: "view",
                title: "View",
                items: viewItems
            },
            {
                id: "window",
                title: "Window",
                items: windowItems
            }
        ]
    }

    function handleCustomMenuItemTriggered(itemId) {
        if (itemId === "app_about") {
            mainWindow.aboutWindowOpen = true
        } else if (itemId === "app_preferences") {
            AppViewModel.setSettingsWindowOpen(true)
        } else if (itemId === "app_quit") {
            mainWindow.requestApplicationQuit()
        } else if (itemId === "file_open_log_dir") {
            if (mainWindow.playbackStopped) {
                mainWindow.openDirectoryPicker()
            }
        } else if (itemId === "file_save_layout") {
            AppViewModel.saveWorkspaceLayout()
        } else if (itemId === "file_revert_layout") {
            AppViewModel.revertWorkspaceLayout()
        } else if (itemId === "view_toggle_displays") {
            toggleDisplaysVisibility()
        } else if (itemId === "view_toggle_selection") {
            toggleSelectionVisibility()
        } else if (itemId === "view_toggle_details") {
            toggleDetailsVisibility()
        } else if (itemId === "view_toggle_images") {
            toggleImagesVisibility()
        } else if (itemId === "view_toggle_debug") {
            toggleDebugVisibility()
        } else if (itemId === "view_toggle_main_status_bar") {
            AppViewModel.setStatusBarVisible(!AppViewModel.statusBarVisible)
        } else if (itemId === "view_pos_displays_dock") {
            setDisplaysPosition("dock")
        } else if (itemId === "view_pos_displays_float") {
            setDisplaysPosition("float")
        } else if (itemId === "view_pos_displays_status_bar") {
            leftPanel.statusBarVisible = !leftPanel.statusBarVisible
            customMenuRevision++
        } else if (itemId === "view_pos_selection_dock") {
            setSelectionPosition("dock")
        } else if (itemId === "view_pos_selection_float") {
            setSelectionPosition("float")
        } else if (itemId === "view_pos_selection_status_bar") {
            selectionPanel.statusBarVisible = !selectionPanel.statusBarVisible
            customMenuRevision++
        } else if (itemId === "view_pos_details_dock") {
            setDetailsPosition("dock")
        } else if (itemId === "view_pos_details_float") {
            setDetailsPosition("float")
        } else if (itemId === "view_pos_details_status_bar") {
            detailsPanel.statusBarVisible = !detailsPanel.statusBarVisible
            customMenuRevision++
        } else if (itemId === "view_pos_images_dock") {
            setImagesPosition("dock")
        } else if (itemId === "view_pos_images_float") {
            setImagesPosition("float")
        } else if (itemId === "view_pos_images_status_bar") {
            imagesPanel.statusBarVisible = !imagesPanel.statusBarVisible
            customMenuRevision++
        } else if (itemId === "view_pos_debug_dock") {
            setDebugPosition("dock")
        } else if (itemId === "view_pos_debug_float") {
            setDebugPosition("float")
        } else if (itemId === "view_pos_debug_status_bar") {
            probeDrawer.statusBarVisible = !probeDrawer.statusBarVisible
            customMenuRevision++
        } else if (itemId.indexOf("view_toggle_log_") === 0) {
            toggleLogViewVisibility(itemId.slice("view_toggle_log_".length))
        } else if (itemId.indexOf("view_pos_log_") === 0) {
            const suffixDock = "_dock"
            const suffixFloat = "_float"
            const suffixStatus = "_status_bar"
            if (itemId.endsWith(suffixDock)) {
                const rid = itemId.slice("view_pos_log_".length, itemId.length - suffixDock.length)
                setLogViewPosition(rid, "dock")
            } else if (itemId.endsWith(suffixFloat)) {
                const rid = itemId.slice("view_pos_log_".length, itemId.length - suffixFloat.length)
                setLogViewPosition(rid, "float")
            } else if (itemId.endsWith(suffixStatus)) {
                const rid = itemId.slice("view_pos_log_".length, itemId.length - suffixStatus.length)
                toggleLogViewStatusBar(rid)
                customMenuRevision++
            }
        } else if (itemId === "window_activate_main") {
            AppViewModel.activateWindow(mainWindow)
        } else if (itemId.indexOf("window_activate_") === 0) {
            const winKey = itemId.slice("window_activate_".length)
            const win = mainWindow.detachedWindowRefMap[winKey]
            if (win) {
                AppViewModel.activateWindow(win)
            }
        }
    }

    function toggleLogViewStatusBar(rendererId) {
        const view = findLogPanelView(rendererId)
        if (view) {
            view.statusBarVisible = !view.statusBarVisible
            logPanelLayoutRevision++
            customMenuRevision++
        }
    }

    function isWindowActive(win) {
        if (!win) {
            return false
        }
        const act = AppViewModel.activeAppWindow
        if (act) {
            return act === win
        }
        return win === mainWindow
    }

    function syncLogViewsModel() {
        const src = AppViewModel.logViewsModel || []
        let tagsMap = {}
        let srcIdSet = {}
        for (let i = 0; i < src.length; ++i) {
            const entry = src[i]
            tagsMap[entry.rendererId] = entry.availableTags || ["All", "Tagged"]
            srcIdSet[entry.rendererId] = true
        }
        logViewAvailableTagsMap = tagsMap

        // 1. 删除已移除的 LogView 渲染器条目
        for (let i = logViewsListModel.count - 1; i >= 0; --i) {
            const rid = logViewsListModel.get(i).rendererId
            if (!srcIdSet[rid]) {
                logViewsListModel.remove(i)
            }
        }

        // 2. 按源顺序原地新增、重排或更新属性（绝不销毁未删除的独立窗口实例）
        for (let i = 0; i < src.length; ++i) {
            const entry = src[i]
            let foundIdx = -1
            for (let j = i; j < logViewsListModel.count; ++j) {
                if (logViewsListModel.get(j).rendererId === entry.rendererId) {
                    foundIdx = j
                    break
                }
            }
            if (foundIdx < 0) {
                logViewsListModel.insert(i, {
                    rendererId: entry.rendererId,
                    logName: entry.name,
                    windowTitle: entry.windowTitle,
                    logEnabled: Boolean(entry.enabled),
                    tagFilter: entry.tagFilter,
                    rainbowColors: Boolean(entry.rainbowColors),
                    showTag: Boolean(entry.showTag),
                    follow: Boolean(entry.follow)
                })
            } else {
                if (foundIdx !== i) {
                    logViewsListModel.move(foundIdx, i, 1)
                }
                const cur = logViewsListModel.get(i)
                if (cur.logName !== entry.name) logViewsListModel.setProperty(i, "logName", entry.name)
                if (cur.windowTitle !== entry.windowTitle) logViewsListModel.setProperty(i, "windowTitle", entry.windowTitle)
                if (cur.logEnabled !== Boolean(entry.enabled)) logViewsListModel.setProperty(i, "logEnabled", Boolean(entry.enabled))
                if (cur.tagFilter !== entry.tagFilter) logViewsListModel.setProperty(i, "tagFilter", entry.tagFilter)
                if (cur.rainbowColors !== Boolean(entry.rainbowColors)) logViewsListModel.setProperty(i, "rainbowColors", Boolean(entry.rainbowColors))
                if (cur.showTag !== Boolean(entry.showTag)) logViewsListModel.setProperty(i, "showTag", Boolean(entry.showTag))
                if (cur.follow !== Boolean(entry.follow)) logViewsListModel.setProperty(i, "follow", Boolean(entry.follow))
            }
        }

        logPanelLayoutRevision++
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function syncOpenDetachedWindowsModel() {
        let desired = []
        let refMap = {}

        if (leftPanel && leftPanel.panelVisible && leftPanel.detached && leftPanel.detachedWindowItem) {
            desired.push({ winKey: "displays", winTitle: leftPanel.windowTitle })
            refMap["displays"] = leftPanel.detachedWindowItem
        }

        if (selectionPanel && selectionPanel.panelVisible && selectionPanel.detached && selectionPanel.detachedWindowItem) {
            desired.push({ winKey: "selection", winTitle: selectionPanel.windowTitle })
            refMap["selection"] = selectionPanel.detachedWindowItem
        }

        if (detailsPanel && detailsPanel.panelVisible && detailsPanel.detached && detailsPanel.detachedWindowItem) {
            desired.push({ winKey: "details", winTitle: detailsPanel.windowTitle })
            refMap["details"] = detailsPanel.detachedWindowItem
        }

        if (imagesPanel && imagesPanel.panelVisible && imagesPanel.detached && imagesPanel.detachedWindowItem) {
            desired.push({ winKey: "images", winTitle: imagesPanel.windowTitle })
            refMap["images"] = imagesPanel.detachedWindowItem
        }

        for (let i = 0; i < logPanelsRepeater.count; ++i) {
            const view = logPanelsRepeater.itemAt(i)
            if (view && view.panelEnabled && view.detached && view.detachedWindowItem) {
                const k = "log_" + view.rendererId
                desired.push({ winKey: k, winTitle: view.windowTitle })
                refMap[k] = view.detachedWindowItem
            }
        }

        if (probeDrawer && probeDrawer.panelVisible && probeDrawer.detached && probeDrawer.detachedWindowItem) {
            desired.push({ winKey: "debug", winTitle: probeDrawer.windowTitle })
            refMap["debug"] = probeDrawer.detachedWindowItem
        }

        if (settingsWindow && settingsWindow.visible) {
            desired.push({ winKey: "preferences", winTitle: settingsWindow.title })
            refMap["preferences"] = settingsWindow
        }

        if (configWindow && configWindow.visible) {
            desired.push({ winKey: "configuration", winTitle: configWindow.title })
            refMap["configuration"] = configWindow
        }

        if (tracksWindow && tracksWindow.visible) {
            desired.push({ winKey: "tracks", winTitle: tracksWindow.title })
            refMap["tracks"] = tracksWindow
        }

        detachedWindowRefMap = refMap

        let same = (openDetachedWindowsModel.count === desired.length)
        if (same) {
            for (let i = 0; i < desired.length; ++i) {
                const cur = openDetachedWindowsModel.get(i)
                if (cur.winKey !== desired[i].winKey || cur.winTitle !== desired[i].winTitle) {
                    same = false
                    break
                }
            }
        }
        if (same) {
            return
        }

        openDetachedWindowsModel.clear()
        for (let i = 0; i < desired.length; ++i) {
            openDetachedWindowsModel.append(desired[i])
        }
        customMenuRevision++
    }

    Component.onCompleted: {
        leftPanelWidth = AppViewModel.leftPanelWidth
        rightPanelWidth = AppViewModel.rightPanelWidth
        AppViewModel.registerMainWindowTitlebarMenu(mainWindow)
        syncLogViewsModel()
        refreshUiDebugFrames()
    }

    Component.onDestruction: {
        AppViewModel.unregisterWindowTitlebarMenu(mainWindow)
    }

    function closeOwnedChildWindows() {
        aboutWindowOpen = false
        unsavedModalOpen = false
        AppViewModel.setSettingsWindowOpen(false)
        AppViewModel.setConfigWindowOpen(false)
        AppViewModel.setTracksWindowOpen(false)
        leftPanel.detached = false
        selectionPanel.detached = false
        detailsPanel.detached = false
        imagesPanel.detached = false
        for (let i = 0; i < logPanelsRepeater.count; ++i) {
            const v = logPanelsRepeater.itemAt(i)
            if (v) {
                v.detached = false
            }
        }
        probeDrawer.detached = false
    }

    // 关闭主窗口时检查未保存提示；确认关闭后一并关闭归属于主窗口的子窗口与浮动面板窗
    onClosing: function(closeEvent) {
        if (!mainWindow.visible) {
            return
        }
        if (!allowCloseNow && AppViewModel.workspaceModified && AppViewModel.confirmUnsavedWorkspace) {
            closeEvent.accepted = false
            pendingUnsavedAction = "close"
            pendingWorkspaceTarget = ""
            unsavedModalOpen = true
            return
        }
        closeOwnedChildWindows()
    }

    // 正常退出应用入口（供菜单 Quit 与 Cmd/Ctrl+Q 调用）
    function requestApplicationQuit() {
        if (!allowCloseNow && AppViewModel.workspaceModified && AppViewModel.confirmUnsavedWorkspace) {
            pendingUnsavedAction = "quit"
            pendingWorkspaceTarget = ""
            unsavedModalOpen = true
            return
        }
        allowCloseNow = true
        closeOwnedChildWindows()
        Qt.quit()
    }

    function requestWorkspaceSwitch(targetName) {
        if (!mainWindow.playbackStopped) {
            return
        }
        if (targetName === AppViewModel.activeWorkspace) {
            return
        }
        if (AppViewModel.workspaceModified && AppViewModel.confirmUnsavedWorkspace) {
            pendingUnsavedAction = "switch_workspace"
            pendingWorkspaceTarget = targetName
            unsavedModalOpen = true
            return
        }
        AppViewModel.selectWorkspace(targetName)
    }

    function executePendingUnsavedAction(shouldSave) {
        const action = pendingUnsavedAction
        const target = pendingWorkspaceTarget
        unsavedModalOpen = false
        pendingUnsavedAction = ""
        pendingWorkspaceTarget = ""

        if (shouldSave) {
            AppViewModel.saveWorkspaceLayout()
        }

        if (action === "switch_workspace" && target.length > 0) {
            if (mainWindow.playbackStopped) {
                AppViewModel.selectWorkspace(target)
            }
        } else if (action === "close") {
            allowCloseNow = true
            mainWindow.close()
        } else if (action === "quit") {
            allowCloseNow = true
            closeOwnedChildWindows()
            Qt.quit()
        }
    }

    function buildWorkspacePopupItems() {
        const names = AppViewModel.availableWorkspaces
        let list = []
        for (let i = 0; i < names.length; ++i) {
            const ws = names[i]
            const isCurrent = (ws === AppViewModel.activeWorkspace)
            const displayLabel = (isCurrent && AppViewModel.workspaceModified) ? ("*" + ws) : ws
            list.push({ id: ws, label: displayLabel, checked: isCurrent })
        }
        return list
    }

    // 检查某 UI 元素及其祖先链路是否均处于可见状态
    function isEffectivelyVisible(item) {
        let cur = item
        while (cur) {
            if (!cur.visible) {
                return false
            }
            cur = cur.parent
        }
        return true
    }

    // 收集当前主窗口中所有关键布局容器与控件（包含动态增删的渲染器卡片）
    function collectRawUiDebugSpecs() {
        let specs = [
            { id: "appMenuBar", label: "Menu Bar", item: appMenuBar },
            { id: "directoryBar", label: "Top Bar", item: directoryBar },
            { id: "logDirDropdown", label: "Log Directory Dropdown", item: logDirDropdown },
            { id: "browseButton", label: "Browse Button", item: browseButton },
            { id: "workspaceDropdown", label: "Workspace Dropdown", item: workspaceDropdown },
            { id: "workspaceConfigButton", label: "Workspace Config Button", item: workspaceConfigButton },
            { id: "leftPanel", label: "Displays Panel", item: leftPanel },
            { id: "selectionPanel", label: "Selection Panel", item: selectionPanel.panelItem },
            { id: "frameRow", label: "Frame Row", item: frameRow },
            { id: "frameDropdown", label: "Frame Dropdown", item: frameDropdown },
            { id: "cameraCard", label: "Camera Card", item: cameraCard },
            { id: "renderersHeader", label: "Renderers Header", item: renderersHeader },
            { id: "addRendererBtn", label: "Add Renderer Button", item: addRendererBtn },
            { id: "renderersColumn", label: "Renderers List", item: renderersColumn }
        ]

        // 动态加入每个当前渲染器卡片
        for (let i = 0; i < renderersColumn.children.length; ++i) {
            const child = renderersColumn.children[i]
            if (child && child.objectName === "rendererCardItem" && child.modelData) {
                specs.push({
                    id: "renderer_card_" + child.modelData.id,
                    label: "Card: " + child.modelData.name,
                    item: child
                })
            }
        }

        specs.push(
            { id: "viewportContainer", label: "Viewport Container", item: viewportContainer },
            { id: "timestampHud", label: "Timestamp HUD", item: timestampHud },
            { id: "viewButtonsRow", label: "View Mode Buttons", item: viewButtonsColumn },
            { id: "playModeButton", label: "Viewport Play Button", item: playModeButton },
            { id: "selectToolButton", label: "Viewport Select Button", item: selectToolButton },
            { id: "resetViewButton", label: "Reset View Button", item: resetViewButton }
        )

        specs.push(
            { id: "detailsPanel", label: "Details Panel", item: detailsPanel.panelItem },
            { id: "imagesPanel", label: "Images Panel", item: imagesPanel.panelItem }
        )

        for (let i = 0; i < logPanelsRepeater.count; ++i) {
            const lv = logPanelsRepeater.itemAt(i)
            if (lv) {
                specs.push({
                    id: "logPanel_" + lv.rendererId,
                    label: "Logs: " + lv.rendererName,
                    item: lv.panelItem
                })
            }
        }

        specs.push(
            { id: "playbackBar", label: "Playback Bar", item: playbackBar },
            { id: "timelineSlider", label: "Timeline Slider", item: timelineSlider },
            { id: "playbackControlRow", label: "Playback Controls Row", item: playbackControlRow },
            { id: "playPauseBtn", label: "Play / Pause Button", item: playPauseBtn },
            { id: "stopBtn", label: "Stop Button", item: stopBtn },
            { id: "stepPrevBtn", label: "Prev Frame Button", item: stepPrevBtn },
            { id: "stepNextBtn", label: "Next Frame Button", item: stepNextBtn },
            { id: "stepFilterDropdown", label: "Step Filter Dropdown", item: stepFilterDropdown },
            { id: "tracksBtn", label: "Tracks Button", item: tracksBtn },
            { id: "speedControllerItem", label: "Speed Controller", item: speedControllerItem },
            { id: "speedDecBtn", label: "Speed Minus Button", item: speedControllerItem.decButtonItem },
            { id: "speedValueField", label: "Speed Value Field", item: speedControllerItem.speedFieldItem },
            { id: "speedIncBtn", label: "Speed Plus Button", item: speedControllerItem.incButtonItem },
            { id: "speedMaxBtn", label: "Max Speed Button", item: speedControllerItem.maxButtonItem },
            { id: "speedActualText", label: "Actual Speed Label", item: speedControllerItem.actualTextItem },
            { id: "statusStrip", label: "Status Strip", item: statusStrip },
            { id: "sharedPopupMenu", label: "Popup / Dropdown Menu", item: sharedPopupMenu },
            { id: "customTopicDialog", label: "Custom Topic Dialog", item: customTopicDialog }
        )
        return specs
    }

    function refreshUiDebugFrames() {
        const specs = collectRawUiDebugSpecs()
        let selectedSet = {}
        for (let s = 0; s < uiDebugSelectionOrder.length; ++s) {
            selectedSet[uiDebugSelectionOrder[s]] = true
        }

        let specById = {}
        let entries = []

        for (let i = 0; i < specs.length; ++i) {
            const sp = specs[i]
            if (!sp.item) {
                continue
            }
            const clr = uiDebugPalette[i % uiDebugPalette.length]
            const checked = Boolean(selectedSet[sp.id])
            const vis = isEffectivelyVisible(sp.item) && sp.item.width > 0 && sp.item.height > 0
            const w = Math.round(sp.item.width)
            const h = Math.round(sp.item.height)

            const entry = {
                elemId: sp.id,
                label: sp.label,
                accentColor: clr,
                checked: checked,
                dimText: vis ? (w + "×" + h) : "hidden"
            }
            entries.push(entry)
            specById[sp.id] = { sp: sp, color: clr, vis: vis, w: w, h: h }
        }

        // 原地更新持久化 ListModel：结构一致时仅更新变化字段，完全保持 ListView 滚动位置不跳动
        let structureSame = (uiDebugListModel.count === entries.length)
        if (structureSame) {
            for (let i = 0; i < entries.length; ++i) {
                if (uiDebugListModel.get(i).elemId !== entries[i].elemId) {
                    structureSame = false
                    break
                }
            }
        }

        if (structureSame) {
            for (let i = 0; i < entries.length; ++i) {
                const cur = uiDebugListModel.get(i)
                const next = entries[i]
                if (cur.label !== next.label) {
                    uiDebugListModel.setProperty(i, "label", next.label)
                }
                if (cur.accentColor !== next.accentColor) {
                    uiDebugListModel.setProperty(i, "accentColor", next.accentColor)
                }
                if (cur.checked !== next.checked) {
                    uiDebugListModel.setProperty(i, "checked", next.checked)
                }
                if (cur.dimText !== next.dimText) {
                    uiDebugListModel.setProperty(i, "dimText", next.dimText)
                }
            }
        } else {
            const savedY = uiDebugListView ? uiDebugListView.contentY : 0
            uiDebugListModel.clear()
            for (let i = 0; i < entries.length; ++i) {
                uiDebugListModel.append(entries[i])
            }
            if (uiDebugListView) {
                const maxY = Math.max(0, uiDebugListView.contentHeight - uiDebugListView.height)
                uiDebugListView.contentY = Math.min(savedY, maxY)
            }
        }

        // 严格按勾选时间先后顺序构建叠加帧数组：后打开的元素排在数组末尾、z 层级最高
        let frames = []
        for (let k = 0; k < uiDebugSelectionOrder.length; ++k) {
            const eid = uiDebugSelectionOrder[k]
            const info = specById[eid]
            if (!info || !info.vis) {
                continue
            }
            const pt = info.sp.item.mapToItem(uiDebugOverlay, 0, 0)
            frames.push({
                elemId: eid,
                label: info.sp.label,
                color: info.color,
                x: Math.round(pt.x),
                y: Math.round(pt.y),
                w: info.w,
                h: info.h
            })

            // 展开任何下拉列表、+ 添加渲染器菜单或右键上下文菜单时，一并框出菜单内所有可见条目及删除按钮
            if (eid === "sharedPopupMenu" && sharedPopupMenu.menuColumnItem) {
                const rows = sharedPopupMenu.menuColumnItem.children
                let rowIdx = 0
                for (let r = 0; r < rows.length; ++r) {
                    const row = rows[r]
                    if (!row || row.objectName !== "popupMenuItemRow" ||
                        !isEffectivelyVisible(row) || row.width <= 0 || row.height <= 0) {
                        continue
                    }
                    const rowPt = row.mapToItem(uiDebugOverlay, 0, 0)
                    const rawLbl = row.itemLabel || ""
                    const shortLbl = rawLbl.length > 18 ? (rawLbl.slice(0, 16) + "..") : rawLbl
                    frames.push({
                        elemId: "popup_row_" + rowIdx,
                        label: "Item: " + shortLbl,
                        color: uiDebugPalette[(k + rowIdx + 1) % uiDebugPalette.length],
                        x: Math.round(rowPt.x),
                        y: Math.round(rowPt.y),
                        w: Math.round(row.width),
                        h: Math.round(row.height)
                    })
                    if (row.deleteButtonItem && isEffectivelyVisible(row.deleteButtonItem) &&
                        row.deleteButtonItem.width > 0 && row.deleteButtonItem.height > 0) {
                        const delPt = row.deleteButtonItem.mapToItem(uiDebugOverlay, 0, 0)
                        frames.push({
                            elemId: "popup_del_" + rowIdx,
                            label: "Delete Btn",
                            color: uiDebugPalette[(k + rowIdx + 2) % uiDebugPalette.length],
                            x: Math.round(delPt.x),
                            y: Math.round(delPt.y),
                            w: Math.round(row.deleteButtonItem.width),
                            h: Math.round(row.deleteButtonItem.height)
                        })
                    }
                    rowIdx++
                }
            } else if (eid === "customTopicDialog") {
                const dialogChildren = [
                    { id: "customTopicInputBox", label: "Topic Input", item: customTopicInputBox },
                    { id: "customTopicCancelBtn", label: "Btn: Cancel", item: customTopicCancelBtn },
                    { id: "customTopicApplyBtn", label: "Btn: Apply", item: customTopicApplyBtn }
                ]
                for (let c = 0; c < dialogChildren.length; ++c) {
                    const dc = dialogChildren[c]
                    if (dc.item && isEffectivelyVisible(dc.item) && dc.item.width > 0 && dc.item.height > 0) {
                        const cPt = dc.item.mapToItem(uiDebugOverlay, 0, 0)
                        frames.push({
                            elemId: dc.id,
                            label: dc.label,
                            color: uiDebugPalette[(k + c + 1) % uiDebugPalette.length],
                            x: Math.round(cPt.x),
                            y: Math.round(cPt.y),
                            w: Math.round(dc.item.width),
                            h: Math.round(dc.item.height)
                        })
                    }
                }
            }
        }
        uiDebugFrames = frames
    }

    function toggleUiDebugElement(elemId) {
        let next = uiDebugSelectionOrder.slice()
        const idx = next.indexOf(elemId)
        if (idx >= 0) {
            next.splice(idx, 1)
        } else {
            // 新勾选的条目追加到末尾，保证后打开的标签始终显示在最顶层
            next.push(elemId)
        }
        uiDebugSelectionOrder = next
        refreshUiDebugFrames()
    }

    function selectAllUiDebugElements() {
        const specs = collectRawUiDebugSpecs()
        let next = uiDebugSelectionOrder.slice()
        for (let i = 0; i < specs.length; ++i) {
            const eid = specs[i].id
            if (next.indexOf(eid) < 0) {
                next.push(eid)
            }
        }
        uiDebugSelectionOrder = next
        refreshUiDebugFrames()
    }

    function deselectAllUiDebugElements() {
        uiDebugSelectionOrder = []
        refreshUiDebugFrames()
    }

    // 仅在打开 Debug 面板并查看 UI 标签页或有勾选框时低频实时刷新布局坐标，常态零开销
    Timer {
        id: uiDebugRefreshTimer
        interval: 120
        repeat: true
        running: AppViewModel.debugPanelVisible &&
                 (mainWindow.activeInspectorTab === "ui" || mainWindow.uiDebugSelectionOrder.length > 0)
        onTriggered: mainWindow.refreshUiDebugFrames()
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
            mainWindow.syncLogViewsModel()
        }
        function onActiveAppWindowChanged() {
            mainWindow.customMenuRevision++
        }
    }

    // 按锚点控件打开左对齐下拉菜单（自动路由至主窗口或独立弹出面板窗口，下方空间不足时自动向上展开）
    function openPopup(tag, anchorItem, items, callback, multiSelect, minWidth, deletable, deleteCallback) {
        if (mainWindowFrame) {
            mainWindowFrame.closeAllChromeMenus()
        }
        const hostWin = resolveDetachedHost(anchorItem)
        if (hostWin) {
            if (popupOpen) {
                popupOpen = false
                activePopupTag = ""
            }
            if (activePopupHostWindow && activePopupHostWindow !== hostWin) {
                activePopupHostWindow.closeHostedPopup()
            }
            activePopupHostWindow = hostWin
            hostWin.openHostedPopup(tag, anchorItem, items, callback, multiSelect, minWidth, deletable, deleteCallback)
            return
        }

        if (activePopupHostWindow) {
            activePopupHostWindow.closeHostedPopup()
            activePopupHostWindow = null
        }

        if (popupOpen && activePopupTag === tag) {
            closePopup()
            return
        }

        const w = Math.max(minWidth || 0, Math.round(anchorItem.width))
        // AppPopupMenu 实际高度：条目间零间隙（spacing: 0），N * 24 + 上下 4px 内边距
        const actualHeight = items.length > 0 ? (items.length * 24 + 4) : 4
        const bottomPt = anchorItem.mapToItem(popupOverlay, 0, anchorItem.height)
        const topPt = anchorItem.mapToItem(popupOverlay, 0, 0)

        popupX = Math.max(2, Math.min(popupOverlay.width - w - 2, bottomPt.x))
        popupAnchorTopY = topPt.y
        if (bottomPt.y + 1 + actualHeight <= popupOverlay.height - 4) {
            popupOpenUpward = false
            popupY = bottomPt.y + 1
        } else {
            // 向上展开时在 sharedPopupMenu 中直接按实时 height 定位，确保上下展开间距严格同为 1px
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
        if (AppViewModel.debugPanelVisible) {
            Qt.callLater(refreshUiDebugFrames)
        }
    }

    // 在指定锚点控件局部坐标处打开右键上下文菜单（自动路由至主窗口或独立弹出面板窗口）
    function openContextMenu(tag, anchorItem, localX, localY, items, callback, menuWidth) {
        if (mainWindowFrame) {
            mainWindowFrame.closeAllChromeMenus()
        }
        const hostWin = resolveDetachedHost(anchorItem)
        if (hostWin) {
            if (popupOpen) {
                popupOpen = false
                activePopupTag = ""
            }
            if (activePopupHostWindow && activePopupHostWindow !== hostWin) {
                activePopupHostWindow.closeHostedPopup()
            }
            activePopupHostWindow = hostWin
            hostWin.openHostedContextMenu(tag, anchorItem, localX, localY, items, callback, menuWidth)
            return
        }

        if (activePopupHostWindow) {
            activePopupHostWindow.closeHostedPopup()
            activePopupHostWindow = null
        }

        const pt = anchorItem.mapToItem(popupOverlay, localX, localY)
        const w = menuWidth || 136
        const actualHeight = items.length > 0 ? (items.length * 24 + 4) : 4
        popupX = Math.max(2, Math.min(popupOverlay.width - w - 2, pt.x))
        popupOpenUpward = false
        popupY = Math.max(2, Math.min(popupOverlay.height - actualHeight - 2, pt.y))
        popupWidth = w
        popupMultiSelect = false
        popupDeletable = false
        popupItems = items
        popupSelectCallback = callback
        popupDeleteCallback = null
        activePopupTag = tag
        popupOpen = true
        if (AppViewModel.debugPanelVisible) {
            Qt.callLater(refreshUiDebugFrames)
        }
    }

    function closePopup() {
        popupOpen = false
        activePopupTag = ""
        popupDeletable = false
        popupSelectCallback = null
        popupDeleteCallback = null
        if (activePopupHostWindow) {
            activePopupHostWindow.closeHostedPopup()
            activePopupHostWindow = null
        }
        if (AppViewModel.debugPanelVisible) {
            Qt.callLater(refreshUiDebugFrames)
        }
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

    // 将外部配置文件（tooltips.json）加载的提示词典注入全局 TooltipBus 单例
    Binding {
        target: TooltipBus
        property: "catalog"
        value: AppViewModel.tooltipsCatalog
    }

    // 全局常用快捷键（跨平台统一绑定，替代原生 MenuBar 快捷键）
    Shortcut {
        sequences: [StandardKey.Preferences]
        context: Qt.ApplicationShortcut
        onActivated: AppViewModel.setSettingsWindowOpen(true)
    }
    Shortcut {
        sequences: [StandardKey.Open]
        context: Qt.ApplicationShortcut
        enabled: mainWindow.playbackStopped
        onActivated: {
            if (mainWindow.playbackStopped) {
                mainWindow.openDirectoryPicker()
            }
        }
    }
    Shortcut {
        sequences: [StandardKey.Save]
        context: Qt.ApplicationShortcut
        enabled: AppViewModel.workspaceModified
        onActivated: AppViewModel.saveWorkspaceLayout()
    }
    Shortcut {
        sequences: [StandardKey.Quit]
        context: Qt.ApplicationShortcut
        onActivated: mainWindow.requestApplicationQuit()
    }
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        enabled: AppViewModel.selectionToolActive || AppViewModel.hasSelection
        onActivated: {
            if (AppViewModel.selectionToolActive) {
                AppViewModel.setSelectionToolActive(false)
            } else if (AppViewModel.hasSelection) {
                AppViewModel.clearSelection()
            }
        }
    }

    function openDirectoryPicker() {
        closePopup()
        directoryPickerWindow.openWithInitialPath(AppViewModel.logDirectory)
        mainWindow.directoryPickerOpen = true
    }

    // 全平台统一自建 QML 模态日志目录选择器（选定目录后只显示路径，绝不在点击 Play 前预加载）
    DirectoryPickerWindow {
        id: directoryPickerWindow
        transientParent: mainWindow
        visible: mainWindow.directoryPickerOpen
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        onDirectorySelected: function(selectedPath) {
            mainWindow.directoryPickerOpen = false
            AppViewModel.setLogDirectory(selectedPath)
        }
        onCancelRequested: mainWindow.directoryPickerOpen = false
    }

    AboutWindow {
        id: aboutWindow
        transientParent: mainWindow
        visible: mainWindow.aboutWindowOpen
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        onCloseRequested: mainWindow.aboutWindowOpen = false
    }

    SettingsWindow {
        id: settingsWindow
        transientParent: mainWindow
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        onVisibleChanged: mainWindow.syncOpenDetachedWindowsModel()
    }

    ConfigurationWindow {
        id: configWindow
        transientParent: mainWindow
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        onVisibleChanged: mainWindow.syncOpenDetachedWindowsModel()
    }

    TracksWindow {
        id: tracksWindow
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        onVisibleChanged: mainWindow.syncOpenDetachedWindowsModel()
    }

    UnsavedChangesWindow {
        id: unsavedChangesWindow
        transientParent: mainWindow
        visible: mainWindow.unsavedModalOpen
        workspaceName: AppViewModel.activeWorkspace
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        onDiscardRequested: mainWindow.executePendingUnsavedAction(false)
        onSaveRequested: mainWindow.executePendingUnsavedAction(true)
        onCancelRequested: {
            mainWindow.unsavedModalOpen = false
            mainWindow.pendingUnsavedAction = ""
            mainWindow.pendingWorkspaceTarget = ""
        }
    }

    // 主窗口独立点击穿透悬浮提示层（位于弹窗之上、UI Debug 框线之下）
    AppTooltipLayer {
        anchors.fill: parent
    }

    // UI 布局调试 Frame 叠加层（严格点击穿透、置顶渲染于所有弹出菜单和弹窗之上，绝不干扰交互）
    Item {
        id: uiDebugOverlay
        objectName: "uiDebugOverlay"
        anchors.fill: parent
        enabled: false
        visible: AppViewModel.debugPanelVisible && mainWindow.uiDebugFrames.length > 0
        z: 999

        Repeater {
            model: mainWindow.uiDebugFrames

            Item {
                required property var modelData
                required property int index
                x: modelData.x
                y: modelData.y
                width: modelData.w
                height: modelData.h
                // 严格按后打开顺序递增 z，保证最新勾选元素的框线与角标始终位于最顶层
                z: index + 1

                // 半透明着色底板 + 1px 高对比度外框
                Rectangle {
                    anchors.fill: parent
                    color: modelData.color
                    opacity: 0.08
                }

                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: 1
                    border.color: modelData.color
                }

                // 紧凑尺寸标签：严格钳位在主窗口边界 [0, overlaySize - tagSize] 内，靠边组件也完整可见
                Rectangle {
                    id: tagBadge
                    objectName: "uiDebugTagBadge"
                    visible: mainWindow.uiDebugShowLabels
                    width: Math.min(uiDebugOverlay.width, tagText.implicitWidth + 6)
                    height: 13
                    readonly property real desiredGlobalX: modelData.x
                    readonly property real clampedGlobalX: Math.max(
                        0, Math.min(uiDebugOverlay.width - width, desiredGlobalX)
                    )
                    readonly property real desiredGlobalY: (modelData.y >= height)
                                                               ? (modelData.y - height)
                                                               : modelData.y
                    readonly property real clampedGlobalY: Math.max(
                        0, Math.min(uiDebugOverlay.height - height, desiredGlobalY)
                    )
                    x: clampedGlobalX - modelData.x
                    y: clampedGlobalY - modelData.y
                    color: modelData.color
                    opacity: 0.92

                    Text {
                        id: tagText
                        anchors.centerIn: parent
                        text: modelData.label + " " + modelData.w + "×" + modelData.h
                        font.family: Theme.monoFontFamily
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                        color: "#111317"
                    }
                }
            }
        }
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
            y: mainWindow.popupOpenUpward
                   ? Math.max(2, mainWindow.popupAnchorTopY - height - 1)
                   : mainWindow.popupY
            menuWidth: mainWindow.popupWidth
            multiSelect: mainWindow.popupMultiSelect
            deletable: mainWindow.popupDeletable
            multiline: mainWindow.popupDeletable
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
            id: customTopicDialog
            objectName: "customTopicDialog"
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
                    id: customTopicInputBox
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
                            id: customTopicCancelBtn
                            text: "Cancel"
                            implicitWidth: 64
                            tooltipText: TooltipBus.text("dialog.custom_topic_cancel")
                            onClicked: mainWindow.customTopicModalOpen = false
                        }

                        AppButton {
                            id: customTopicApplyBtn
                            text: "Apply"
                            primary: true
                            implicitWidth: 64
                            tooltipText: TooltipBus.text("dialog.custom_topic_apply")
                            onClicked: mainWindow.confirmCustomTopic()
                        }
                    }
                }
            }
        }
    }

    // -------------------- 全平台统一无边框窗口外壳与标题/菜单二合一顶栏 --------------------
    AppWindowFrame {
        id: mainWindowFrame
        objectName: "mainWindowFrame"
        anchors.fill: parent
        targetWindow: mainWindow
        title: mainWindow.title
        backgroundColor: Theme.bgBase
        resizable: true
        showMinimize: true
        showMaximize: true
        showClose: true
        menus: mainWindow.buildCustomMenuBarModel(
                   mainWindow.customMenuRevision,
                   AppViewModel.workspaceModified,
                   AppViewModel.leftPanelVisible,
                   AppViewModel.selectionPanelVisible,
                   AppViewModel.detailsPanelVisible,
                   AppViewModel.imagesPanelVisible,
                   AppViewModel.debugPanelVisible,
                   AppViewModel.statusBarVisible,
                   mainWindow.displaysPosition,
                   mainWindow.selectionPosition,
                   mainWindow.detailsPosition,
                   mainWindow.imagesPosition,
                   mainWindow.debugPosition,
                   leftPanel.statusBarVisible,
                   selectionPanel.statusBarVisible,
                   detailsPanel.statusBarVisible,
                   imagesPanel.statusBarVisible,
                   probeDrawer.statusBarVisible,
                   AppViewModel.activeAppWindow,
                   mainWindow.playbackStopped
               )
        titleBarContextMenuItems: [
            { id: "toggle_status_bar", label: "Main Status Bar", checked: AppViewModel.statusBarVisible },
            { type: "separator" },
            { id: "minimize", label: "Minimize" },
            { id: "maximize", label: mainWindowFrame.isMaximized ? "Restore" : "Maximize" },
            { id: "close", label: "Close" }
        ]
        onMenuAboutToOpen: mainWindow.closePopup()
        onTitleBarContextMenuAboutToOpen: mainWindow.closePopup()
        onMenuItemTriggered: function(itemId) {
            mainWindow.handleCustomMenuItemTriggered(itemId)
        }
        onMinimizeRequested: AppViewModel.minimizeWindow(mainWindow)
        onMaximizeRequested: AppViewModel.zoomWindow(mainWindow)
        onCloseRequested: mainWindow.close()
        onContextMenuActionTriggered: function(actionId) {
            if (actionId === "toggle_status_bar") {
                AppViewModel.setStatusBarVisible(!AppViewModel.statusBarVisible)
            } else if (actionId === "minimize") {
                AppViewModel.minimizeWindow(mainWindow)
            } else if (actionId === "maximize") {
                AppViewModel.zoomWindow(mainWindow)
            } else if (actionId === "close") {
                mainWindow.close()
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

            AppTooltipArea {
                tooltipText: TooltipBus.text("topbar.log_directory_label")
            }
        }

        // 右侧操作组：Browse... 按钮 + 工作区切换下拉
        Row {
            id: topBarRightRow
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingSm

            AppButton {
                id: browseButton
                objectName: "browseButton"
                anchors.verticalCenter: parent.verticalCenter
                text: "Browse..."
                implicitWidth: 74
                enabledState: mainWindow.playbackStopped
                tooltipText: TooltipBus.text("topbar.browse_button")
                statusHint: TooltipBus.text("status.browse_button")
                onClicked: {
                    if (mainWindow.playbackStopped) {
                        mainWindow.openDirectoryPicker()
                    }
                }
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

                AppTooltipArea {
                    tooltipText: TooltipBus.text("topbar.workspace_label")
                }
            }

            AppDropdown {
                id: workspaceDropdown
                objectName: "workspaceDropdown"
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 112
                enabledState: mainWindow.playbackStopped
                currentValue: (AppViewModel.workspaceModified ? "*" : "") + AppViewModel.activeWorkspace
                boldText: AppViewModel.workspaceModified
                statusHint: TooltipBus.text("status.workspace_dropdown")
                externalPopup: true
                expanded: mainWindow.popupOpen && mainWindow.activePopupTag === "workspace"
                onToggleRequested: {
                    if (!mainWindow.playbackStopped) {
                        return
                    }
                    mainWindow.openPopup(
                        "workspace",
                        workspaceDropdown,
                        mainWindow.buildWorkspacePopupItems(),
                        function(val) { mainWindow.requestWorkspaceSwitch(val) },
                        false,
                        workspaceDropdown.width
                    )
                }
            }

            // 当前工作区参数配置按钮（打开与 Workspace 绑定的模态 Configuration 窗口）
            AppButton {
                id: workspaceConfigButton
                objectName: "workspaceConfigButton"
                anchors.verticalCenter: parent.verticalCenter
                iconSource: ":/ui_icons/configuration.png"
                iconSize: 16
                borderless: true
                enabledState: mainWindow.playbackStopped
                tooltipText: TooltipBus.text("topbar.workspace_config_button")
                statusHint: TooltipBus.text("status.workspace_config_button")
                onClicked: {
                    if (mainWindow.playbackStopped) {
                        AppViewModel.setConfigWindowOpen(true)
                    }
                }
            }
        }

        // 中间：可点击展开历史路径的可删除下拉框
        // 悬浮提示分区：右侧下拉按钮热区提示功能，左侧路径文本区提示完整长路径内容
        Rectangle {
            id: logDirDropdown
            objectName: "logDirDropdown"
            readonly property bool enabledState: mainWindow.playbackStopped
            readonly property bool canExpand: enabledState && AppViewModel.recentLogDirectories.length > 0
            readonly property bool isExpanded: enabledState &&
                                               mainWindow.popupOpen &&
                                               mainWindow.activePopupTag === "log_history"
            anchors.left: logDirLabel.right
            anchors.leftMargin: Theme.spacingSm
            anchors.right: topBarRightRow.left
            anchors.rightMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            height: Theme.controlHeight
            radius: Theme.radiusSm
            color: !enabledState
                       ? Theme.bgSurface
                       : (dirMouse.pressed
                              ? Theme.bgPressed
                              : (dirMouse.containsMouse ? Theme.bgSurface : Theme.bgBase))
            border.width: 1
            border.color: isExpanded
                              ? Theme.borderAccent
                              : ((enabledState && dirMouse.containsMouse) ? Theme.borderStrong : Theme.borderSubtle)
            clip: true

            Text {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingSm
                anchors.right: dirArrowZone.left
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideMiddle
                text: AppViewModel.logDirectory.length > 0
                          ? AppViewModel.logDirectory
                          : "No log directory selected"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                color: (logDirDropdown.enabledState && AppViewModel.logDirectory.length > 0)
                           ? Theme.textPrimary
                           : Theme.textMuted
            }

            // 最右侧下拉箭头功能热区（宽度 26px，独立作为功能性 Tooltip 锚点）
            Item {
                id: dirArrowZone
                objectName: "logDirArrowZone"
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: 26

                AppIcon {
                    id: dirArrow
                    anchors.centerIn: parent
                    width: 11
                    height: 11
                    source: logDirDropdown.isExpanded
                                ? ":/ui_icons/dropdown_on.png"
                                : ":/ui_icons/dropdown_off.png"
                    color: logDirDropdown.canExpand
                               ? Theme.iconDefault
                               : Theme.iconDisabled
                    overlayColor: {
                        if (!logDirDropdown.canExpand) {
                            return "transparent"
                        }
                        if (dirMouse.pressed) {
                            return Theme.iconPressedOverlay
                        }
                        if (dirMouse.containsMouse) {
                            return Theme.iconHoverOverlay
                        }
                        return "transparent"
                    }
                }
            }

            MouseArea {
                id: dirMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: logDirDropdown.canExpand
                                 ? Qt.PointingHandCursor
                                 : Qt.ArrowCursor

                function updateZoneHints(inside, localX) {
                    if (!inside || logDirDropdown.isExpanded) {
                        TooltipBus.hideFor(logDirDropdown)
                        TooltipBus.hideFor(dirArrowZone)
                        TooltipBus.clearStatusHintFor(logDirDropdown)
                        return
                    }
                    const inArrow = (localX >= logDirDropdown.width - dirArrowZone.width)
                    if (inArrow) {
                        TooltipBus.hideFor(logDirDropdown)
                        TooltipBus.handleHover(dirArrowZone, true, TooltipBus.text("topbar.log_directory_arrow"))
                        TooltipBus.setStatusHint(logDirDropdown, true, TooltipBus.text("status.log_directory_arrow"))
                    } else {
                        TooltipBus.hideFor(dirArrowZone)
                        if (AppViewModel.logDirectory.length > 0) {
                            TooltipBus.handleHover(
                                logDirDropdown,
                                true,
                                AppViewModel.logDirectory,
                                { monospace: false, maxWidth: 520 }
                            )
                        } else {
                            TooltipBus.hideFor(logDirDropdown)
                        }
                        TooltipBus.setStatusHint(logDirDropdown, true, TooltipBus.text("status.log_directory_dropdown"))
                    }
                }

                onEntered: updateZoneHints(true, mouseX)
                onPositionChanged: function(mouse) { updateZoneHints(true, mouse.x) }
                onExited: updateZoneHints(false, -1)
                onPressed: TooltipBus.hideAll()
                onClicked: {
                    if (!logDirDropdown.canExpand) {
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

    // -------------------- 中央主工作区（左停靠栏：Displays + Selection / 3D 视口 / 右停靠栏：Logs + Debug） --------------------
    Item {
        id: workspaceArea
        anchors.top: directoryBar.bottom
        anchors.bottom: playbackBar.top
        anchors.left: parent.left
        anchors.right: parent.right

        // 左侧多停靠容器（Displays Panel 与 Selection Panel 并列停靠于左侧边栏，均支持独立停靠或浮动，同时停靠时上下等分）
        Item {
            id: leftDockArea
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            width: mainWindow.leftPanelWidth

            readonly property int dockedCount: (leftPanel.isDockedVisible ? 1 : 0) +
                                               (selectionPanel.isDockedVisible ? 1 : 0)
            visible: dockedCount > 0

            // 左侧可调宽显示边栏（DISPLAYS）
            AppPanel {
                id: leftPanel
                objectName: "leftPanel"
                panelVisible: AppViewModel.leftPanelVisible
                x: 0
                y: 0
                width: leftDockArea.width
                height: leftPanel.isDockedVisible
                            ? (leftDockArea.dockedCount > 1
                                   ? Math.floor(leftDockArea.height * 0.5)
                                   : leftDockArea.height)
                            : 0
                title: "Displays Panel"
                windowTitle: "Displays Panel"
                detachedDefaultWidth: Math.max(300, mainWindow.leftPanelWidth)
                detachedDefaultHeight: 620
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
            onHeaderContextMenuRequested: function(anchorItem, localX, localY) {
                mainWindow.openContextMenu(
                    "panel_header_displays",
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
                            leftPanel.floatToWindow()
                        } else if (actionId === "close") {
                            leftPanel.closeRequested()
                        }
                    },
                    140
                )
            }
            onDetachRequested: mainWindow.closePopup()
            onDetachedChanged: {
                if (leftPanel.detached) {
                    mainWindow.displaysPosition = "float"
                }
                mainWindow.syncOpenDetachedWindowsModel()
                mainWindow.customMenuRevision++
            }
            onDocked: {
                mainWindow.displaysPosition = "dock"
                mainWindow.customMenuRevision++
            }
            onStatusBarVisibleChanged: mainWindow.customMenuRevision++
            onPanelVisibleChanged: mainWindow.syncOpenDetachedWindowsModel()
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
                        id: frameRow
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

                            AppTooltipArea {
                                tooltipText: TooltipBus.text("layers.frame_label")
                            }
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
                            statusHint: TooltipBus.text("status.frame_dropdown")
                            externalPopup: true
                            expanded: mainWindow.isPopupActive("frame")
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
                        id: cameraCard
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

                                // 右侧纯展示折叠状态图标（不具备独立悬浮或按下反馈）
                                AppIcon {
                                    anchors.right: parent.right
                                    anchors.rightMargin: Theme.spacingSm
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 11
                                    height: 11
                                    source: AppViewModel.cameraExpanded
                                                ? ":/ui_icons/card_expanded.png"
                                                : ":/ui_icons/card_collapsed.png"
                                    color: Theme.iconDefault
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onContainsMouseChanged: {
                                        TooltipBus.setStatusHint(parent, containsMouse, TooltipBus.text("status.camera_header"))
                                    }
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
                                    text: "Mode  " + (AppViewModel.cameraViewMode === "top_ortho"
                                                          ? "Top (Ortho)"
                                                          : (AppViewModel.cameraViewMode === "side_ortho"
                                                                 ? "Side (Ortho)"
                                                                 : "Perspective")) + "\n"
                                        + "Yaw   " + AppViewModel.cameraYawDeg.toFixed(1) + "\n"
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

                    // 统一渲染器列表标题行与 + Add（支持 Grid / Axes / Point Cloud / Pose / Log View）
                    Item {
                        id: renderersHeader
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

                            AppTooltipArea {
                                tooltipText: TooltipBus.text("layers.renderers_header")
                            }
                        }

                        AppButton {
                            id: addRendererBtn
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            iconSource: ":/ui_icons/add_card.png"
                            iconSize: 13
                            borderless: true
                            implicitWidth: Theme.controlHeight
                            tooltipText: TooltipBus.text("layers.add_renderer_button")
                            statusHint: TooltipBus.text("status.add_renderer_button")
                            active: mainWindow.isPopupActive("add_renderer")
                            onClicked: {
                                mainWindow.openPopup(
                                    "add_renderer",
                                    addRendererBtn,
                                    [
                                        { id: "grid", label: "Grid", checked: false },
                                        { id: "axes", label: "Axes", checked: false },
                                        { id: "point_cloud", label: "Point Cloud", checked: false },
                                        { id: "multi_tof_points", label: "Multi ToF Points", checked: false },
                                        { id: "multi_laser", label: "Multi Laser", checked: false },
                                        { id: "pose_2d", label: "Pose 2D", checked: false },
                                        { id: "pose_3d", label: "Pose 3D", checked: false },
                                        { id: "path", label: "Path", checked: false },
                                        { id: "marker_array", label: "Marker Array", checked: false },
                                        { id: "log_view", label: "Log View", checked: false },
                                        { id: "details", label: "Details", checked: false },
                                        { id: "images", label: "Images", checked: false }
                                    ],
                                    function(kind) { AppViewModel.addRenderer(kind) },
                                    false,
                                    148
                                )
                            }
                        }
                    }

                    // 统一渲染器列表：最左 Checkbox，最右展开箭头，无关闭叉（右键菜单折叠/展开与移除）
                    Column {
                        id: renderersColumn
                        width: parent.width
                        spacing: Theme.spacingXs

                        Repeater {
                            model: AppViewModel.renderersModel

                            Rectangle {
                                id: rendererCard
                                objectName: "rendererCardItem"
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

                                    // 渲染器标题行：除左侧 Checkbox 外整行左键单击折叠/展开，右键弹出上下文菜单；操作提示实时显示在左下角状态栏
                                    Rectangle {
                                        id: headerBar
                                        objectName: "rendererCardHeader"
                                        width: parent.width
                                        height: 26
                                        color: Theme.bgHeader

                                        // 整行交互热区（左键折叠/展开，右键弹出 Expand/Collapse、Duplicate、Remove）
                                        MouseArea {
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                                            cursorShape: Qt.PointingHandCursor
                                            onContainsMouseChanged: {
                                                TooltipBus.setStatusHint(headerBar, containsMouse, TooltipBus.text("status.renderer_card_header"))
                                            }
                                            onPressed: TooltipBus.hideAll()
                                            Component.onDestruction: TooltipBus.clearStatusHintFor(headerBar)
                                            onClicked: function(mouse) {
                                                const rid = modelData.id
                                                const isExp = Boolean(modelData.expanded)
                                                if (mouse.button === Qt.LeftButton) {
                                                    AppViewModel.setRendererExpanded(rid, !isExp)
                                                    return
                                                }
                                                const canUp = Boolean(modelData.canMoveUp)
                                                const canDown = Boolean(modelData.canMoveDown)
                                                mainWindow.openContextMenu(
                                                    "ctx_" + rid,
                                                    headerBar,
                                                    mouse.x,
                                                    mouse.y,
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
                                                hoverEnabled: true
                                                cursorShape: Qt.PointingHandCursor
                                                onContainsMouseChanged: {
                                                    TooltipBus.handleHover(enableCheck, containsMouse, TooltipBus.text("layers.renderer_enable_checkbox"))
                                                    TooltipBus.setStatusHint(enableCheck, containsMouse, TooltipBus.text("status.renderer_enable_checkbox"))
                                                }
                                                onPressed: TooltipBus.hideAll()
                                                Component.onDestruction: {
                                                    TooltipBus.hideFor(enableCheck)
                                                    TooltipBus.clearStatusHintFor(enableCheck)
                                                }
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

                                        // 最右侧：纯状态指示图标（无悬浮高亮与按下态，与 Camera 条目完全一致）
                                        AppIcon {
                                            id: foldIndicator
                                            anchors.right: parent.right
                                            anchors.rightMargin: Theme.spacingSm
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 11
                                            height: 11
                                            source: modelData.expanded
                                                        ? ":/ui_icons/card_expanded.png"
                                                        : ":/ui_icons/card_collapsed.png"
                                            color: Theme.iconDefault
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

                                        // 通用只读属性：Renderer 类型（改名后仍可直观辨识该卡片所属渲染器类型）
                                        Item {
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Renderer"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.renderer_type_label")
                                                }
                                            }

                                            AppTextField {
                                                objectName: "rendererTypeField"
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                readOnly: true
                                                showFrame: false
                                                fontSize: Theme.fontSizeXs
                                                textColor: Theme.textMuted
                                                text: modelData.typeName
                                            }
                                        }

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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.name_label")
                                                }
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

                                                AppTooltipArea {
                                                    statusHint: TooltipBus.text("status.name_input")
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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.grid_resolution_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: gridResDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.gridResolution.toString() + " m"
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("gres_" + modelData.id)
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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.grid_subdivisions_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: gridSubDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.gridSubdivisions.toString()
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("gsub_" + modelData.id)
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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.grid_major_cells_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: gridMajorDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.gridMajorCells.toString()
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("gmaj_" + modelData.id)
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

                                        // ---------- Axes 专用属性（几何样式 flat/arrow -> 颜色模式 rgb/solid/custom -> 长度/线半径/箭头参数） ----------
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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.axes_shape_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: axesShapeDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.shapeStyle
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("ashape_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["flat", "arrow"]
                                                    mainWindow.openPopup(
                                                        "ashape_" + rid,
                                                        axesShapeDrop,
                                                        mainWindow.buildCheckItems(opts, modelData.shapeStyle, false),
                                                        function(val) { AppViewModel.setRendererAxesShapeStyle(rid, val) },
                                                        false,
                                                        axesShapeDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "axes"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.axes_style_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: axesStyleDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.axesStyle
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("astyle_" + modelData.id)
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

                                        // Axes 逐轴独立选色（仅 custom 颜色模式显示）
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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.axes_x_color_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: axisXDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.axisXColor
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("ax_" + modelData.id)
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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.axes_y_color_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: axisYDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.axisYColor
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("ay_" + modelData.id)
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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.axes_z_color_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: axisZDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.axisZColor
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("az_" + modelData.id)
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
                                                     modelData.kind === "multi_tof_points" ||
                                                     modelData.kind === "multi_laser" ||
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d" ||
                                                     modelData.kind === "path" ||
                                                     modelData.kind === "marker_array" ||
                                                     modelData.kind === "log_view" ||
                                                     modelData.kind === "details" ||
                                                     modelData.kind === "images"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Topic"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.topic_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: topicDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.topic
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("topic_" + modelData.id)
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

                                        // ---------- 独立过期窗口 Decay (ms)（默认 100ms，0 表示仅当前毫秒精确匹配；仅向左回看过去窗口） ----------
                                        Item {
                                            visible: modelData.kind === "point_cloud" ||
                                                     modelData.kind === "multi_tof_points" ||
                                                     modelData.kind === "multi_laser" ||
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d" ||
                                                     modelData.kind === "path" ||
                                                     modelData.kind === "marker_array"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Decay (ms)"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.decay_ms_label")
                                                }
                                            }

                                            AppTextField {
                                                objectName: "rendererDecayField_" + modelData.id
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: Math.round(modelData.decayMs).toString()
                                                onEditingCommitted: function(val) {
                                                    const num = Number(val.trim())
                                                    if (val.trim().length > 0 && isFinite(num)) {
                                                        AppViewModel.setRendererDecayMs(
                                                            modelData.id,
                                                            Math.max(0, Math.round(num))
                                                        )
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- 两级位姿同步配置（PointCloud / MultiTofPoints / MultiLaser / Path / MarkerArray 共用） ----------
                                        Item {
                                            visible: modelData.kind === "point_cloud" ||
                                                     modelData.kind === "multi_tof_points" ||
                                                     modelData.kind === "multi_laser" ||
                                                     modelData.kind === "path" ||
                                                     modelData.kind === "marker_array"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Pose Type"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.sync_pose_type_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: syncTypeDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.syncPoseType
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("stype_" + modelData.id)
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
                                            visible: (modelData.kind === "point_cloud" ||
                                                      modelData.kind === "multi_tof_points" ||
                                                      modelData.kind === "multi_laser" ||
                                                      modelData.kind === "path" ||
                                                      modelData.kind === "marker_array") &&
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

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.sync_pose_topic_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: syncTopicDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.syncPoseTopic
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("stopic_" + modelData.id)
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

                                        Item {
                                            visible: modelData.kind === "point_cloud"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Mode"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.pc_color_mode_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: pcColorModeDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.colorMode
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("pcmode_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["solid", "colormap"]
                                                    mainWindow.openPopup(
                                                        "pcmode_" + rid,
                                                        pcColorModeDrop,
                                                        mainWindow.buildCheckItems(opts, modelData.colorMode, false),
                                                        function(val) { AppViewModel.setRendererColorMode(rid, val) },
                                                        false,
                                                        pcColorModeDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "point_cloud" &&
                                                     modelData.colorMode === "colormap"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Channel"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.pc_channel_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: pcChannelDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.colorChannel
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("pcch_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["intensity"]
                                                    mainWindow.openPopup(
                                                        "pcch_" + rid,
                                                        pcChannelDrop,
                                                        mainWindow.buildCheckItems(opts, modelData.colorChannel, false),
                                                        function(val) { AppViewModel.setRendererColorChannel(rid, val) },
                                                        false,
                                                        pcChannelDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "point_cloud" &&
                                                     modelData.colorMode === "colormap"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Colormap"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.pc_colormap_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: pcColormapDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.colormap
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("pccmap_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "pccmap_" + rid,
                                                        pcColormapDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colormapPresets, modelData.colormap, false),
                                                        function(val) { AppViewModel.setRendererColormap(rid, val) },
                                                        false,
                                                        pcColormapDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "point_cloud" &&
                                                     modelData.colorMode === "colormap"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Min"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.pc_min_value_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.minValue)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererColorRange(modelData.id, num, modelData.maxValue)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "point_cloud" &&
                                                     modelData.colorMode === "colormap"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Max"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.pc_max_value_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.maxValue)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererColorRange(modelData.id, modelData.minValue, num)
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- Pose2D / Pose3D 样式（arrow / ray / robot） ----------
                                        Item {
                                            visible: modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Style"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.pose_style_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: poseStyleDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.poseStyle
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("pstyle_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["arrow", "ray", "robot"]
                                                    mainWindow.openPopup(
                                                        "pstyle_" + rid,
                                                        poseStyleDrop,
                                                        mainWindow.buildCheckItems(opts, modelData.poseStyle, false),
                                                        function(val) { AppViewModel.setRendererPoseStyle(rid, val) },
                                                        false,
                                                        poseStyleDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        // ---------- Pose2D / Pose3D 机器人主体参数（2D：颜色/半径；3D：颜色/半径/高度） ----------
                                        Item {
                                            visible: (modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                     modelData.poseStyle === "robot"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Robot Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: (modelData.kind === "pose_2d")
                                                                     ? TooltipBus.text("layers.robot_circle_color_label")
                                                                     : TooltipBus.text("layers.robot_cylinder_color_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: robotColorDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.robotColor
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("rcolor_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "rcolor_" + rid,
                                                        robotColorDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colorPresets, modelData.robotColor, false),
                                                        function(val) { AppViewModel.setRendererRobotColor(rid, val) },
                                                        false,
                                                        robotColorDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: (modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                     modelData.poseStyle === "robot"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Robot Radius"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: (modelData.kind === "pose_2d")
                                                                     ? TooltipBus.text("layers.robot_circle_radius_label")
                                                                     : TooltipBus.text("layers.robot_cylinder_radius_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.robotRadius)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererRobotRadius(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "pose_3d" &&
                                                     modelData.poseStyle === "robot"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Robot Height"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.robot_height_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.robotHeight)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererRobotHeight(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- MultiLaser 分层配色模式（per_layer / uniform）与层间距高度 ----------
                                        Item {
                                            visible: modelData.kind === "multi_laser"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Color Mode"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.ml_color_mode_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: mlColorModeDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.colorMode
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("mlmode_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["per_layer", "uniform"]
                                                    mainWindow.openPopup(
                                                        "mlmode_" + rid,
                                                        mlColorModeDrop,
                                                        mainWindow.buildCheckItems(opts, modelData.colorMode, false),
                                                        function(val) { AppViewModel.setRendererColorMode(rid, val) },
                                                        false,
                                                        mlColorModeDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "multi_laser"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Layer Step"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.ml_layer_height_step_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.layerHeightStep)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererLayerHeightStep(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- 通用颜色下拉（Grid / Axes(solid) / PointCloud(solid) / MultiLaser(uniform) / Pose / Path / MarkerArray） ----------
                                        Item {
                                            visible: modelData.kind === "grid" ||
                                                     (modelData.kind === "axes" && modelData.axesStyle === "solid") ||
                                                     (modelData.kind === "point_cloud" && modelData.colorMode === "solid") ||
                                                     (modelData.kind === "multi_laser" && modelData.colorMode === "uniform") ||
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d" ||
                                                     modelData.kind === "path" ||
                                                     modelData.kind === "marker_array"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: (modelData.kind === "axes")
                                                          ? "Solid Color"
                                                          : (((modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                              modelData.poseStyle === "robot")
                                                                 ? "Arrow Color"
                                                                 : "Color")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: ((modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                                  modelData.poseStyle === "robot")
                                                                     ? TooltipBus.text("layers.arrow_color_label")
                                                                     : TooltipBus.text("layers.color_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: colorDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.colorName
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("color_" + modelData.id)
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

                                        // ---------- MultiTofPoints 三路 ToF 子点云独立配色（tof_id 0=Top / 1=Rear / 2=Bottom） ----------
                                        Item {
                                            visible: modelData.kind === "multi_tof_points"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Top Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.tof_top_color_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: tofTopColorDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.topColor
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("tof_top_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "tof_top_" + rid,
                                                        tofTopColorDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colorPresets, modelData.topColor, false),
                                                        function(val) { AppViewModel.setRendererTofColor(rid, "top", val) },
                                                        false,
                                                        tofTopColorDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "multi_tof_points"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Rear Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.tof_rear_color_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: tofRearColorDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.rearColor
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("tof_rear_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "tof_rear_" + rid,
                                                        tofRearColorDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colorPresets, modelData.rearColor, false),
                                                        function(val) { AppViewModel.setRendererTofColor(rid, "rear", val) },
                                                        false,
                                                        tofRearColorDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "multi_tof_points"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Bottom Color"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.tof_bottom_color_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: tofBottomColorDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.bottomColor
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("tof_bottom_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "tof_bottom_" + rid,
                                                        tofBottomColorDrop,
                                                        mainWindow.buildCheckItems(mainWindow.colorPresets, modelData.bottomColor, false),
                                                        function(val) { AppViewModel.setRendererTofColor(rid, "bottom", val) },
                                                        false,
                                                        tofBottomColorDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        // ---------- PointCloud / MultiTofPoints / MultiLaser 点尺寸（px） ----------
                                        Item {
                                            visible: modelData.kind === "point_cloud" ||
                                                     modelData.kind === "multi_tof_points" ||
                                                     modelData.kind === "multi_laser"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Point Size"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.point_size_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: sizeDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: Math.round(modelData.pointSize).toString()
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("size_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["2", "3", "4", "6"]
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

                                        // ---------- Axes / Pose 几何尺寸参数（Length / Line Radius / Head Ratio / Head Radius / Circle or Sphere Radius） ----------
                                        Item {
                                            visible: modelData.kind === "axes" ||
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Length"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: (modelData.kind === "axes")
                                                                     ? TooltipBus.text("layers.axis_length_label")
                                                                     : TooltipBus.text("layers.pose_length_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.length)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        if (modelData.kind === "axes") {
                                                            AppViewModel.setRendererAxisLength(modelData.id, num)
                                                        } else {
                                                            AppViewModel.setRendererLength(modelData.id, num)
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "axes" ||
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Line Radius"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.line_radius_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.lineRadius)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererLineRadius(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: (modelData.kind === "axes" && modelData.shapeStyle === "arrow") ||
                                                     ((modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                      (modelData.poseStyle === "arrow" || modelData.poseStyle === "robot"))
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Head Ratio"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.head_ratio_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.headRatio)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererHeadRatio(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: (modelData.kind === "axes" && modelData.shapeStyle === "arrow") ||
                                                     ((modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                      (modelData.poseStyle === "arrow" || modelData.poseStyle === "robot"))
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Head Radius"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.head_radius_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.headRadius)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererHeadRadius(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: (modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                     modelData.poseStyle === "ray"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: (modelData.kind === "pose_2d") ? "Circle Radius" : "Sphere Radius"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: (modelData.kind === "pose_2d")
                                                                     ? TooltipBus.text("layers.origin_circle_radius_label")
                                                                     : TooltipBus.text("layers.origin_sphere_radius_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.originRadius)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererOriginRadius(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- MarkerArray 渲染方式（fill / wireframe）与透明度 Alpha ----------
                                        Item {
                                            visible: modelData.kind === "marker_array"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Render Mode"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.marker_render_mode_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: markerRenderModeDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.renderMode
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("mrmode_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const opts = ["fill", "wireframe"]
                                                    mainWindow.openPopup(
                                                        "mrmode_" + rid,
                                                        markerRenderModeDrop,
                                                        mainWindow.buildCheckItems(opts, modelData.renderMode, false),
                                                        function(val) { AppViewModel.setRendererRenderMode(rid, val) },
                                                        false,
                                                        markerRenderModeDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "marker_array"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Alpha"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.marker_alpha_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.alpha)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererAlpha(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- Path / MarkerArray 线宽（米） ----------
                                        Item {
                                            visible: modelData.kind === "path" ||
                                                     modelData.kind === "marker_array"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Line Width"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.line_width_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.lineWidth)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererLineWidth(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- Path 航点朝向箭头开关及几何参数 ----------
                                        Item {
                                            visible: modelData.kind === "path"
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Orientation"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.path_show_orientation_label")
                                                }
                                            }

                                            AppToggle {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                height: Theme.controlHeight
                                                label: modelData.showOrientation ? "On" : "Off"
                                                checked: modelData.showOrientation
                                                tooltipText: TooltipBus.text("layers.path_show_orientation_label")
                                                onToggled: function(nextChecked) {
                                                    AppViewModel.setRendererShowOrientation(modelData.id, nextChecked)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "path" && modelData.showOrientation
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Arrow Length"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.path_arrow_length_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.arrowLength)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererArrowLength(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "path" && modelData.showOrientation
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Line Radius"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.line_radius_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.arrowLineRadius)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererArrowLineRadius(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "path" && modelData.showOrientation
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Head Ratio"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.head_ratio_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.arrowHeadRatio)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererArrowHeadRatio(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "path" && modelData.showOrientation
                                            width: parent.propRowWidth
                                            height: Theme.controlHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "Head Radius"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.head_radius_label")
                                                }
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.arrowHeadRadius)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val)
                                                    if (!isNaN(num)) {
                                                        AppViewModel.setRendererArrowHeadRadius(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        // LogView 渲染器卡片内仅保留 Name 与 Topic；其余过滤与展示控制就近置于右侧 LOGS 窗口首行工具栏
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

            Rectangle {
                id: selectionTopDivider
                visible: leftPanel.isDockedVisible && selectionPanel.isDockedVisible
                x: 0
                y: Math.floor(leftDockArea.height * 0.5)
                width: leftDockArea.width
                height: 1
                color: Theme.borderSubtle
            }

            // 左侧可停靠/可弹出 Selection 面板（默认停靠在 Displays 旁边）
            SelectionPanelView {
                id: selectionPanel
                panelVisible: AppViewModel.selectionPanelVisible
                x: 0
                y: selectionTopDivider.visible ? (selectionTopDivider.y + 1) : 0
                width: leftDockArea.width
                height: selectionPanel.isDockedVisible
                            ? (selectionTopDivider.visible
                                   ? Math.max(0, leftDockArea.height - selectionTopDivider.y - 1)
                                   : leftDockArea.height)
                            : 0
                defaultDetachedWidth: Math.max(300, mainWindow.leftPanelWidth)
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                popupController: mainWindow
                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (selectionPanel.detached) {
                        mainWindow.selectionPosition = "float"
                    }
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.selectionPosition = "dock"
                    mainWindow.customMenuRevision++
                }
                onStatusBarVisibleChanged: mainWindow.customMenuRevision++
                onPanelVisibleChanged: mainWindow.syncOpenDetachedWindowsModel()
                onCloseRequested: AppViewModel.setSelectionPanelVisible(false)
            }
        }

        // 左侧边栏可拖拽调宽分隔线（视觉 1px 硬线 + 5px 拖拽热区）
        Rectangle {
            id: leftDivider
            visible: leftDockArea.visible
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: leftDockArea.right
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

                onContainsMouseChanged: TooltipBus.setStatusHint(leftDivider, containsMouse, TooltipBus.text("status.panel_resize"))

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
            anchors.left: leftDockArea.visible ? leftDivider.right : parent.left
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
                viewMode: AppViewModel.cameraViewMode
                selectToolActive: AppViewModel.selectionToolActive
                hasSelection: AppViewModel.hasSelection

                onCameraInteractionRequested: function(yaw, pitch, dist, tx, ty, tz) {
                    AppViewModel.setCamera(yaw, pitch, dist, tx, ty, tz)
                }
                onBoxSelectionCommitted: function(x0, y0, x1, y1, vw, vh) {
                    AppViewModel.performBoxSelect(x0, y0, x1, y1, vw, vh)
                }
                onClearSelectionRequested: AppViewModel.clearSelection()
            }

            // 视口框选虚线矩形覆盖层（仅在鼠标左键拖拽选区时显示，不拦截输入事件）
            Canvas {
                id: selectionBoxOverlay
                objectName: "selectionBoxOverlay"
                anchors.fill: parent
                visible: glViewport.selectionDragging &&
                         glViewport.selectionRect.width > 1 &&
                         glViewport.selectionRect.height > 1
                z: 10

                readonly property rect boxRect: glViewport.selectionRect
                onBoxRectChanged: requestPaint()
                onVisibleChanged: if (visible) requestPaint()

                onPaint: {
                    const ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    const r = boxRect
                    if (r.width <= 1 || r.height <= 1) {
                        return
                    }
                    ctx.save()
                    ctx.fillStyle = Theme.isLight
                                        ? "rgba(242, 107, 10, 0.14)"
                                        : "rgba(255, 204, 41, 0.14)"
                    ctx.fillRect(r.x, r.y, r.width, r.height)

                    ctx.strokeStyle = Theme.isLight ? "#F26B0A" : "#FFCC29"
                    ctx.lineWidth = 1.5
                    ctx.setLineDash([6, 4])
                    ctx.strokeRect(
                        Math.floor(r.x) + 0.5,
                        Math.floor(r.y) + 0.5,
                        Math.max(1, Math.round(r.width)),
                        Math.max(1, Math.round(r.height))
                    )
                    ctx.restore()
                }
            }

            // 3D 视口实时操作提示（仅在左下角状态栏显示，零遮挡、不拦截相机拖拽与滚轮）
            AppTooltipArea {
                statusHint: AppViewModel.selectionToolActive
                                ? TooltipBus.text("status.viewport_3d_select")
                                : TooltipBus.text("status.viewport_3d")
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

            // 右上角：透视 / 俯视正交 / 侧视正交三个等宽视角浏览按钮贴右边纵向排列
            Column {
                id: viewButtonsColumn
                objectName: "viewButtonsColumn"
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: Theme.spacingSm
                spacing: Theme.spacingXs

                readonly property int modeButtonWidth: 56

                AppButton {
                    id: perspViewButton
                    objectName: "perspViewButton"
                    text: "Persp"
                    horizontalPadding: 6
                    width: viewButtonsColumn.modeButtonWidth
                    implicitWidth: viewButtonsColumn.modeButtonWidth
                    active: AppViewModel.cameraViewMode === "perspective"
                    tooltipText: TooltipBus.text("viewport.persp_view_button")
                    statusHint: TooltipBus.text("status.persp_view_button")
                    onClicked: AppViewModel.setCameraViewMode("perspective")
                }

                AppButton {
                    id: topViewButton
                    objectName: "topViewButton"
                    text: "Top"
                    horizontalPadding: 6
                    width: viewButtonsColumn.modeButtonWidth
                    implicitWidth: viewButtonsColumn.modeButtonWidth
                    active: AppViewModel.cameraViewMode === "top_ortho"
                    tooltipText: TooltipBus.text("viewport.top_view_button")
                    statusHint: TooltipBus.text("status.top_view_button")
                    onClicked: AppViewModel.setCameraViewMode("top_ortho")
                }

                AppButton {
                    id: sideViewButton
                    objectName: "sideViewButton"
                    text: "Side"
                    horizontalPadding: 6
                    width: viewButtonsColumn.modeButtonWidth
                    implicitWidth: viewButtonsColumn.modeButtonWidth
                    active: AppViewModel.cameraViewMode === "side_ortho"
                    tooltipText: TooltipBus.text("viewport.side_view_button")
                    statusHint: TooltipBus.text("status.side_view_button")
                    onClicked: AppViewModel.setCameraViewMode("side_ortho")
                }
            }

            // 右下角：Play / Select 两个视口模式按钮纵向排列（默认 Play 模式）
            // - 点击 Select：进入选择模式（若正在播放则自动暂停，若 Selection Panel 未打开则自动打开）；
            // - 点击 Play：回到播放模式（保持暂停状态与 Selection Panel 显隐现状不变，仅关闭视口选择）。
            Column {
                id: viewportModeColumn
                objectName: "viewportModeColumn"
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                anchors.margins: Theme.spacingSm
                spacing: Theme.spacingXs

                readonly property int modeButtonWidth: 56

                AppButton {
                    id: playModeButton
                    objectName: "viewportPlayButton"
                    text: "Play"
                    horizontalPadding: 6
                    width: viewportModeColumn.modeButtonWidth
                    implicitWidth: viewportModeColumn.modeButtonWidth
                    active: !AppViewModel.selectionToolActive
                    tooltipText: TooltipBus.text("viewport.play_mode_button")
                    statusHint: TooltipBus.text("status.viewport_play_mode")
                    onClicked: AppViewModel.setSelectionToolActive(false)
                }

                AppButton {
                    id: selectToolButton
                    objectName: "viewportSelectButton"
                    text: "Select"
                    horizontalPadding: 6
                    width: viewportModeColumn.modeButtonWidth
                    implicitWidth: viewportModeColumn.modeButtonWidth
                    active: AppViewModel.selectionToolActive
                    tooltipText: TooltipBus.text("viewport.select_tool_button")
                    statusHint: TooltipBus.text("status.viewport_select_tool")
                    onClicked: AppViewModel.setSelectionToolActive(true)
                }
            }

            // 右下角（位于 Play / Select 模式列左侧）：仅当偏离已保存视角时显示 Reset View
            AppButton {
                id: resetViewButton
                objectName: "resetViewButton"
                visible: AppViewModel.isCameraModified
                anchors.bottom: parent.bottom
                anchors.right: viewportModeColumn.left
                anchors.bottomMargin: Theme.spacingSm
                anchors.rightMargin: Theme.spacingSm
                text: "Reset View"
                tooltipText: TooltipBus.text("viewport.reset_view_button")
                statusHint: TooltipBus.text("status.reset_view_button")
                onClicked: AppViewModel.resetCamera()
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

                onContainsMouseChanged: TooltipBus.setStatusHint(rightDivider, containsMouse, TooltipBus.text("status.panel_resize"))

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

        // 右侧多停靠容器（Details / Images / 任意多个 Logs / Debug 均支持独立停靠或弹出，所有停靠态面板按数量上下等分）
        Item {
            id: rightDockArea
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            width: mainWindow.rightPanelWidth

            property int dockedLogsCount: 0
            property var dockedSlotMap: ({})
            readonly property int detailsSlot: 0
            readonly property int imagesSlot: detailsPanel.isDockedVisible ? 1 : 0
            readonly property int logSlotOffset: (detailsPanel.isDockedVisible ? 1 : 0) +
                                                 (imagesPanel.isDockedVisible ? 1 : 0)
            readonly property int debugSlot: logSlotOffset + dockedLogsCount
            readonly property int totalDockedCount: logSlotOffset +
                                                    dockedLogsCount +
                                                    (probeDrawer.isDockedVisible ? 1 : 0)
            visible: totalDockedCount > 0

            function refreshDockedLayout() {
                let count = 0
                let slots = {}
                for (let i = 0; i < logPanelsRepeater.count; ++i) {
                    const lv = logPanelsRepeater.itemAt(i)
                    if (lv && lv.isDockedVisible) {
                        slots[i] = count
                        count++
                    }
                }
                dockedSlotMap = slots
                if (dockedLogsCount !== count) {
                    dockedLogsCount = count
                }
            }

            function firstEnabledLogIndex() {
                void mainWindow.logPanelLayoutRevision
                for (let i = 0; i < logViewsListModel.count; ++i) {
                    if (logViewsListModel.get(i).logEnabled) {
                        return i
                    }
                }
                return 0
            }

            function slotY(slot, total) {
                if (total <= 1 || slot <= 0) {
                    return 0
                }
                return Math.floor(rightDockArea.height * slot / total)
            }

            function slotHeight(slot, total) {
                if (total <= 1) {
                    return rightDockArea.height
                }
                const topY = Math.floor(rightDockArea.height * slot / total)
                const botY = Math.floor(rightDockArea.height * (slot + 1) / total)
                return Math.max(0, botY - topY)
            }

            Component.onCompleted: refreshDockedLayout()

            // 右侧 Details 键值文本面板（默认停靠右侧边栏）
            DetailsPanelView {
                id: detailsPanel
                panelVisible: AppViewModel.detailsPanelVisible
                showTopDivider: false
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                defaultDetachedWidth: Math.max(360, mainWindow.rightPanelWidth)
                popupController: mainWindow

                x: 0
                width: rightDockArea.width
                y: isDockedVisible ? rightDockArea.slotY(rightDockArea.detailsSlot, rightDockArea.totalDockedCount) : 0
                height: isDockedVisible ? rightDockArea.slotHeight(rightDockArea.detailsSlot, rightDockArea.totalDockedCount) : 0

                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (detailsPanel.detached) {
                        mainWindow.detailsPosition = "float"
                    }
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.detailsPosition = "dock"
                    mainWindow.customMenuRevision++
                }
                onStatusBarVisibleChanged: mainWindow.customMenuRevision++
                onPanelVisibleChanged: {
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onCloseRequested: AppViewModel.closeDetailsPanel()
            }

            // 右侧 Images 键值图片面板（默认停靠右侧边栏）
            ImagesPanelView {
                id: imagesPanel
                panelVisible: AppViewModel.imagesPanelVisible
                showTopDivider: rightDockArea.imagesSlot > 0
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                defaultDetachedWidth: Math.max(380, mainWindow.rightPanelWidth)
                popupController: mainWindow

                x: 0
                width: rightDockArea.width
                y: isDockedVisible ? rightDockArea.slotY(rightDockArea.imagesSlot, rightDockArea.totalDockedCount) : 0
                height: isDockedVisible ? rightDockArea.slotHeight(rightDockArea.imagesSlot, rightDockArea.totalDockedCount) : 0

                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (imagesPanel.detached) {
                        mainWindow.imagesPosition = "float"
                    }
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.imagesPosition = "dock"
                    mainWindow.customMenuRevision++
                }
                onStatusBarVisibleChanged: mainWindow.customMenuRevision++
                onPanelVisibleChanged: {
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onCloseRequested: AppViewModel.closeImagesPanel()
            }

            Repeater {
                id: logPanelsRepeater
                model: logViewsListModel

                onItemAdded: rightDockArea.refreshDockedLayout()
                onItemRemoved: rightDockArea.refreshDockedLayout()

                delegate: LogPanelView {
                    required property int index
                    required property var model

                    readonly property int dockedSlot: (rightDockArea.dockedSlotMap[index] !== undefined)
                                                          ? (rightDockArea.logSlotOffset + rightDockArea.dockedSlotMap[index])
                                                          : rightDockArea.logSlotOffset

                    rendererId: model.rendererId
                    rendererName: model.logName
                    panelEnabled: model.logEnabled
                    tagFilter: model.tagFilter
                    rainbowColors: model.rainbowColors
                    showTag: model.showTag
                    follow: model.follow
                    availableTags: mainWindow.logViewAvailableTagsMap[model.rendererId] || ["All", "Tagged"]
                    isPrimaryLogPanel: index === rightDockArea.firstEnabledLogIndex()
                    showTopDivider: dockedSlot > 0
                    uiDebugActive: mainWindow.uiDebugSecondaryActive
                    uiDebugShowLabels: mainWindow.uiDebugShowLabels
                    defaultDetachedWidth: Math.max(420, mainWindow.rightPanelWidth)
                    popupController: mainWindow

                    x: 0
                    width: rightDockArea.width
                    y: isDockedVisible ? rightDockArea.slotY(dockedSlot, rightDockArea.totalDockedCount) : 0
                    height: isDockedVisible ? rightDockArea.slotHeight(dockedSlot, rightDockArea.totalDockedCount) : 0

                    onIsDockedVisibleChanged: {
                        rightDockArea.refreshDockedLayout()
                        mainWindow.logPanelLayoutRevision++
                        mainWindow.syncOpenDetachedWindowsModel()
                    }
                    onDetachedChanged: {
                        if (detached) {
                            mainWindow.updateLogViewPositionStore(rendererId, "float")
                        }
                        mainWindow.logPanelLayoutRevision++
                        mainWindow.syncOpenDetachedWindowsModel()
                        mainWindow.customMenuRevision++
                    }
                    onDocked: mainWindow.updateLogViewPositionStore(rendererId, "dock")
                    onStatusBarVisibleChanged: {
                        mainWindow.logPanelLayoutRevision++
                        mainWindow.customMenuRevision++
                    }
                    onPanelEnabledChanged: {
                        mainWindow.logPanelLayoutRevision++
                        mainWindow.syncOpenDetachedWindowsModel()
                        mainWindow.customMenuRevision++
                    }
                }
            }

            Rectangle {
                id: debugTopDivider
                visible: probeDrawer.isDockedVisible && rightDockArea.debugSlot > 0
                x: 0
                y: rightDockArea.slotY(rightDockArea.debugSlot, rightDockArea.totalDockedCount)
                width: rightDockArea.width
                height: 1
                color: Theme.borderSubtle
            }

            AppPanel {
                id: probeDrawer
                objectName: "debugPanel"
                panelVisible: AppViewModel.debugPanelVisible
                x: 0
                y: rightDockArea.slotY(rightDockArea.debugSlot, rightDockArea.totalDockedCount) +
                   (debugTopDivider.visible ? 1 : 0)
                width: rightDockArea.width
                height: Math.max(
                    0,
                    rightDockArea.slotHeight(rightDockArea.debugSlot, rightDockArea.totalDockedCount) -
                    (debugTopDivider.visible ? 1 : 0)
                )
                title: "Debug Panel"
                windowTitle: "Debug Panel"
                detachedDefaultWidth: Math.max(420, mainWindow.rightPanelWidth)
                detachedDefaultHeight: 560
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                onHeaderContextMenuRequested: function(anchorItem, localX, localY) {
                    mainWindow.openContextMenu(
                        "panel_header_debug",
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
                                probeDrawer.floatToWindow()
                            } else if (actionId === "close") {
                                probeDrawer.closeRequested()
                            }
                        },
                        140
                    )
                }
                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (probeDrawer.detached) {
                        mainWindow.debugPosition = "float"
                    }
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.debugPosition = "dock"
                    mainWindow.customMenuRevision++
                }
                onStatusBarVisibleChanged: mainWindow.customMenuRevision++
                onPanelVisibleChanged: {
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                }
                onCloseRequested: AppViewModel.setDebugPanelVisible(false)

                Column {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingSm
                    spacing: Theme.spacingSm

                    Flow {
                        id: debugTabsHeader
                        width: parent.width
                        spacing: 3

                        AppButton {
                            text: "State"
                            implicitWidth: 42
                            horizontalPadding: 5
                            active: mainWindow.activeInspectorTab === "state"
                            tooltipText: TooltipBus.text("debug.tab_state")
                            onClicked: mainWindow.activeInspectorTab = "state"
                        }

                        AppButton {
                            text: "Snap"
                            implicitWidth: 40
                            horizontalPadding: 5
                            active: mainWindow.activeInspectorTab === "snapshot"
                            tooltipText: TooltipBus.text("debug.tab_snap")
                            onClicked: mainWindow.activeInspectorTab = "snapshot"
                        }

                        AppButton {
                            text: "Buf"
                            implicitWidth: 34
                            horizontalPadding: 5
                            active: mainWindow.activeInspectorTab === "buffer"
                            tooltipText: TooltipBus.text("debug.tab_buf")
                            onClicked: mainWindow.activeInspectorTab = "buffer"
                        }

                        AppButton {
                            objectName: "debugTabMemory"
                            text: "Mem"
                            implicitWidth: 38
                            horizontalPadding: 5
                            active: mainWindow.activeInspectorTab === "memory"
                            tooltipText: TooltipBus.text("debug.tab_mem")
                            onClicked: mainWindow.activeInspectorTab = "memory"
                        }

                        AppButton {
                            text: "Trace"
                            implicitWidth: 42
                            horizontalPadding: 5
                            active: mainWindow.activeInspectorTab === "trace"
                            tooltipText: TooltipBus.text("debug.tab_trace")
                            onClicked: mainWindow.activeInspectorTab = "trace"
                        }

                        AppButton {
                            text: "API"
                            implicitWidth: 32
                            horizontalPadding: 5
                            active: mainWindow.activeInspectorTab === "api"
                            tooltipText: TooltipBus.text("debug.tab_api")
                            onClicked: mainWindow.activeInspectorTab = "api"
                        }

                        AppButton {
                            objectName: "debugTabUi"
                            text: "UI"
                            implicitWidth: 30
                            horizontalPadding: 5
                            active: mainWindow.activeInspectorTab === "ui"
                            tooltipText: TooltipBus.text("debug.tab_ui")
                            onClicked: {
                                mainWindow.activeInspectorTab = "ui"
                                mainWindow.refreshUiDebugFrames()
                            }
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Theme.borderSubtle
                    }

                    // UI 布局调试标签页：提供全选/全不选按钮与逐元素 Frame 开关列表
                    Column {
                        visible: mainWindow.activeInspectorTab === "ui"
                        width: parent.width
                        height: parent.height - debugTabsHeader.height - Theme.spacingSm * 2 - 1
                        spacing: Theme.spacingXs

                        Item {
                            width: parent.width
                            height: Theme.controlHeight

                            Row {
                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Theme.spacingXs

                                AppButton {
                                    objectName: "uiDebugSelectAll"
                                    text: "Select All"
                                    implicitWidth: 66
                                    horizontalPadding: 5
                                    tooltipText: TooltipBus.text("debug.ui_select_all")
                                    onClicked: mainWindow.selectAllUiDebugElements()
                                }

                                AppButton {
                                    objectName: "uiDebugDeselectAll"
                                    text: "Deselect All"
                                    implicitWidth: 76
                                    horizontalPadding: 5
                                    tooltipText: TooltipBus.text("debug.ui_deselect_all")
                                    onClicked: mainWindow.deselectAllUiDebugElements()
                                }

                                // 与 Select All / Deselect All 同排，控制是否绘制各线框上的名称与尺寸角标
                                AppToggle {
                                    id: uiDebugShowLabelsToggle
                                    objectName: "uiDebugShowLabels"
                                    anchors.verticalCenter: parent.verticalCenter
                                    implicitWidth: 98
                                    label: "Show Labels"
                                    checked: mainWindow.uiDebugShowLabels
                                    tooltipText: TooltipBus.text("debug.ui_show_labels")
                                    onToggled: function(nextChecked) {
                                        mainWindow.uiDebugShowLabels = nextChecked
                                    }
                                }
                            }

                            Text {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                text: mainWindow.uiDebugFrames.length + " / " + uiDebugListModel.count
                                font.family: Theme.monoFontFamily
                                font.pixelSize: Theme.fontSizeXs
                                color: Theme.textMuted
                            }
                        }

                        Rectangle {
                            width: parent.width
                            height: 1
                            color: Theme.borderSubtle
                        }

                        ListView {
                            id: uiDebugListView
                            width: parent.width
                            height: parent.height - Theme.controlHeight - Theme.spacingXs * 2 - 1
                            clip: true
                            spacing: 2
                            model: uiDebugListModel

                            delegate: Rectangle {
                                id: uiRowItem
                                required property string elemId
                                required property string label
                                required property string accentColor
                                required property bool checked
                                required property string dimText

                                width: uiDebugListView.width
                                height: 22
                                radius: Theme.radiusSm
                                color: uiRowMouse.containsMouse ? Theme.bgHover : "transparent"

                                // 左侧勾选框（勾选后与视口叠加层同色高亮，清晰对应）
                                Rectangle {
                                    id: uiCheckBox
                                    anchors.left: parent.left
                                    anchors.leftMargin: 4
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 12
                                    height: 12
                                    radius: 1
                                    color: Theme.bgBase
                                    border.width: 1
                                    border.color: uiRowItem.checked ? uiRowItem.accentColor : Theme.borderStrong

                                    Rectangle {
                                        anchors.fill: parent
                                        anchors.margins: 2
                                        visible: uiRowItem.checked
                                        color: uiRowItem.accentColor
                                    }
                                }

                                Text {
                                    anchors.left: uiCheckBox.right
                                    anchors.leftMargin: Theme.spacingSm
                                    anchors.right: uiDimLabel.left
                                    anchors.rightMargin: Theme.spacingXs
                                    anchors.verticalCenter: parent.verticalCenter
                                    elide: Text.ElideRight
                                    text: uiRowItem.label
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeXs
                                    color: uiRowItem.dimText === "hidden"
                                               ? Theme.textMuted
                                               : Theme.textPrimary
                                }

                                Text {
                                    id: uiDimLabel
                                    anchors.right: parent.right
                                    anchors.rightMargin: 4
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: uiRowItem.dimText
                                    font.family: Theme.monoFontFamily
                                    font.pixelSize: 10
                                    color: Theme.textMuted
                                }

                                MouseArea {
                                    id: uiRowMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: mainWindow.toggleUiDebugElement(uiRowItem.elemId)
                                }
                            }
                        }
                    }

                    // 内存与队列调试标签页：仅当 Debug 面板可见且处于 Mem 标签页时才惰性求值一次 memoryStatsModel
                    Flickable {
                        id: memoryDebugView
                        objectName: "memoryDebugView"
                        visible: mainWindow.activeInspectorTab === "memory"
                        width: parent.width
                        height: parent.height - debugTabsHeader.height - Theme.spacingSm * 2 - 1
                        contentWidth: width
                        contentHeight: memoryDebugCol.implicitHeight
                        clip: true

                        readonly property var emptyMemStats: ({
                            feedMode: "",
                            simSpeed: "",
                            totalEstimatedText: "0 B",
                            dedupPayloadText: "0 B",
                            overheadText: "0 B",
                            uniquePayloads: 0,
                            totalRefs: 0,
                            sharedRefs: 0,
                            stagingTotalRecords: 0,
                            stagingBytesText: "0 B",
                            stagingTracks: [],
                            snapshotTotalRecords: 0,
                            snapshotBytesText: "0 B",
                            snapshotTracks: []
                        })
                        readonly property var memStats: (AppViewModel.debugPanelVisible &&
                                                         mainWindow.activeInspectorTab === "memory")
                                                            ? AppViewModel.memoryStatsModel
                                                            : emptyMemStats

                        Column {
                            id: memoryDebugCol
                            width: memoryDebugView.width
                            spacing: Theme.spacingSm

                            // 1. 去重总内存汇总卡（共用 payload 指针仅统计一次物理内存）
                            Rectangle {
                                width: parent.width
                                height: memSummaryCol.implicitHeight + Theme.spacingSm * 2
                                radius: Theme.radiusSm
                                color: Theme.bgBase
                                border.width: 1
                                border.color: Theme.borderSubtle

                                Column {
                                    id: memSummaryCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: Theme.spacingSm
                                    spacing: 3

                                    Text {
                                        text: "TOTAL MEMORY (DEDUPLICATED)"
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeXs
                                        font.weight: Font.Bold
                                        color: Theme.textPrimary
                                    }

                                    Text {
                                        text: "Total: " + memoryDebugView.memStats.totalEstimatedText +
                                              "  (Payloads: " + memoryDebugView.memStats.dedupPayloadText +
                                              ", Meta: " + memoryDebugView.memStats.overheadText + ")"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: 10
                                        color: Theme.accent
                                    }

                                    Text {
                                        text: "Payloads: " + memoryDebugView.memStats.uniquePayloads +
                                              " unique  /  " + memoryDebugView.memStats.totalRefs +
                                              " refs  (shared: " + memoryDebugView.memStats.sharedRefs + ")"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: 10
                                        color: Theme.textSecondary
                                    }

                                    Text {
                                        text: "Feed Mode: " + memoryDebugView.memStats.feedMode +
                                              (memoryDebugView.memStats.feedMode === "Fixed Speed"
                                                   ? (" (" + memoryDebugView.memStats.simSpeed + ")")
                                                   : "")
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: 10
                                        color: Theme.textSecondary
                                    }
                                }
                            }

                            // 2. 待分发缓冲队列（Stage 1 已加载重排、等待闸门放行）
                            Rectangle {
                                width: parent.width
                                height: stagingCol.implicitHeight + Theme.spacingSm * 2
                                radius: Theme.radiusSm
                                color: Theme.bgBase
                                border.width: 1
                                border.color: Theme.borderSubtle

                                Column {
                                    id: stagingCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: Theme.spacingSm
                                    spacing: 3

                                    Item {
                                        width: parent.width
                                        height: 16

                                        Text {
                                            anchors.left: parent.left
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: "PENDING QUEUE"
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeXs
                                            font.weight: Font.Bold
                                            color: Theme.textPrimary
                                        }

                                        Text {
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: memoryDebugView.memStats.stagingTotalRecords +
                                                  " msgs  ·  " + memoryDebugView.memStats.stagingBytesText
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: 10
                                            color: Theme.textSecondary
                                        }
                                    }

                                    Repeater {
                                        model: memoryDebugView.memStats.stagingTracks

                                        Item {
                                            required property var modelData
                                            width: stagingCol.width
                                            height: 16

                                            Text {
                                                anchors.left: parent.left
                                                anchors.right: stagingRowRight.left
                                                anchors.rightMargin: Theme.spacingXs
                                                anchors.verticalCenter: parent.verticalCenter
                                                elide: Text.ElideMiddle
                                                text: modelData.dataType + "  " + modelData.topic
                                                font.family: Theme.monoFontFamily
                                                font.pixelSize: 10
                                                color: Theme.textSecondary
                                            }

                                            Text {
                                                id: stagingRowRight
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: modelData.recordCount + " (" + modelData.bytesText + ")"
                                                font.family: Theme.monoFontFamily
                                                font.pixelSize: 10
                                                color: Theme.textMuted
                                            }
                                        }
                                    }

                                    Text {
                                        visible: !memoryDebugView.memStats.stagingTracks ||
                                                 memoryDebugView.memStats.stagingTracks.length === 0
                                        text: "(empty)"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: 10
                                        color: Theme.textMuted
                                    }
                                }
                            }

                            // 3. 当前快照仓库（TimelineStore 已放行并可供回放/跳转的数据）
                            Rectangle {
                                width: parent.width
                                height: snapshotStoreCol.implicitHeight + Theme.spacingSm * 2
                                radius: Theme.radiusSm
                                color: Theme.bgBase
                                border.width: 1
                                border.color: Theme.borderSubtle

                                Column {
                                    id: snapshotStoreCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: Theme.spacingSm
                                    spacing: 3

                                    Item {
                                        width: parent.width
                                        height: 16

                                        Text {
                                            anchors.left: parent.left
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: "SNAPSHOT STORE"
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeXs
                                            font.weight: Font.Bold
                                            color: Theme.textPrimary
                                        }

                                        Text {
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: memoryDebugView.memStats.snapshotTotalRecords +
                                                  " msgs  ·  " + memoryDebugView.memStats.snapshotBytesText
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: 10
                                            color: Theme.textSecondary
                                        }
                                    }

                                    Repeater {
                                        model: memoryDebugView.memStats.snapshotTracks

                                        Item {
                                            required property var modelData
                                            width: snapshotStoreCol.width
                                            height: 16

                                            Text {
                                                anchors.left: parent.left
                                                anchors.right: snapRowRight.left
                                                anchors.rightMargin: Theme.spacingXs
                                                anchors.verticalCenter: parent.verticalCenter
                                                elide: Text.ElideMiddle
                                                text: modelData.dataType + "  " + modelData.topic
                                                font.family: Theme.monoFontFamily
                                                font.pixelSize: 10
                                                color: Theme.textSecondary
                                            }

                                            Text {
                                                id: snapRowRight
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: modelData.recordCount + " (" + modelData.bytesText + ")"
                                                font.family: Theme.monoFontFamily
                                                font.pixelSize: 10
                                                color: Theme.textMuted
                                            }
                                        }
                                    }

                                    Text {
                                        visible: !memoryDebugView.memStats.snapshotTracks ||
                                                 memoryDebugView.memStats.snapshotTracks.length === 0
                                        text: "(empty)"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: 10
                                        color: Theme.textMuted
                                    }
                                }
                            }
                        }
                    }

                    Column {
                        visible: mainWindow.activeInspectorTab !== "ui" &&
                                 mainWindow.activeInspectorTab !== "memory"
                        width: parent.width
                        height: parent.height - debugTabsHeader.height - Theme.spacingSm * 2 - 1
                        spacing: Theme.spacingXs

                        // Trace 标签页专属内部操作行（与 UI 标签页的 Select All / Deselect All 同级）
                        Item {
                            visible: mainWindow.activeInspectorTab === "trace"
                            width: parent.width
                            height: Theme.controlHeight

                            AppButton {
                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                text: "Clear"
                                implicitWidth: 52
                                horizontalPadding: 6
                                tooltipText: TooltipBus.text("debug.trace_clear")
                                onClicked: AppViewModel.clearTrace()
                            }
                        }

                        Rectangle {
                            visible: mainWindow.activeInspectorTab === "trace"
                            width: parent.width
                            height: 1
                            color: Theme.borderSubtle
                        }

                        Flickable {
                            width: parent.width
                            height: mainWindow.activeInspectorTab === "trace"
                                        ? (parent.height - Theme.controlHeight - Theme.spacingXs * 2 - 1)
                                        : parent.height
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
                                    if (!AppViewModel.debugPanelVisible ||
                                        mainWindow.activeInspectorTab === "ui" ||
                                        mainWindow.activeInspectorTab === "memory") {
                                        return ""
                                    }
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
    }

    // -------------------- 底部时间轴 + 播放控制与速度控制面板 --------------------
    Rectangle {
        id: playbackBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: statusStrip.visible ? statusStrip.top : parent.bottom
        height: 116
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
                statusHint: TooltipBus.text("status.timeline_slider")
                onSeekRequested: function(tsMs) {
                    AppViewModel.seekTo(tsMs)
                }
            }

            Item {
                id: playbackControlRow
                objectName: "playbackControlRow"
                width: parent.width
                height: 62

                Row {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacingSm

                    AppButton {
                        id: playPauseBtn
                        objectName: "playPauseButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconSource: AppViewModel.isPlaying
                                        ? ":/ui_icons/pause.png"
                                        : ":/ui_icons/play.png"
                        iconSize: 42
                        borderless: true
                        enabledState: AppViewModel.logDirectory.length > 0
                        tooltipText: AppViewModel.isPlaying
                                         ? TooltipBus.text("playback.pause_button")
                                         : TooltipBus.text("playback.play_button")
                        statusHint: AppViewModel.isPlaying
                                        ? TooltipBus.text("status.pause_button")
                                        : TooltipBus.text("status.play_button")
                        onClicked: AppViewModel.togglePlayPause()
                    }

                    AppButton {
                        id: stopBtn
                        objectName: "stopButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconSource: ":/ui_icons/stop.png"
                        iconSize: 24
                        borderless: true
                        enabledState: AppViewModel.playbackStatus !== "stopped"
                        tooltipText: TooltipBus.text("playback.stop_button")
                        statusHint: TooltipBus.text("status.stop_button")
                        onClicked: AppViewModel.stopPlayback()
                    }

                    Rectangle {
                        width: 1
                        height: 20
                        anchors.verticalCenter: parent.verticalCenter
                        color: Theme.borderSubtle
                    }

                    AppButton {
                        id: stepPrevBtn
                        objectName: "stepPrevButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconSource: ":/ui_icons/previous.png"
                        iconSize: 24
                        borderless: true
                        enabledState: AppViewModel.hasPlaybackData
                        tooltipText: TooltipBus.text("playback.step_prev_button")
                        statusHint: TooltipBus.text("status.step_prev_button")
                        onClicked: AppViewModel.stepPrev()
                    }

                    AppButton {
                        id: stepNextBtn
                        objectName: "stepNextButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconSource: ":/ui_icons/next.png"
                        iconSize: 24
                        borderless: true
                        enabledState: AppViewModel.hasPlaybackData
                        tooltipText: TooltipBus.text("playback.step_next_button")
                        statusHint: TooltipBus.text("status.step_next_button")
                        onClicked: AppViewModel.stepNext()
                    }

                    AppDropdown {
                        id: stepFilterDropdown
                        anchors.verticalCenter: parent.verticalCenter
                        implicitWidth: 164
                        currentValue: AppViewModel.stepFilter
                        tooltipText: TooltipBus.text("playback.step_filter_dropdown")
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

                    AppButton {
                        id: tracksBtn
                        objectName: "tracksButton"
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Tracks"
                        active: AppViewModel.tracksWindowOpen
                        tooltipText: TooltipBus.text("playback.tracks_button")
                        statusHint: TooltipBus.text("status.tracks_button")
                        onClicked: {
                            if (AppViewModel.tracksWindowOpen) {
                                AppViewModel.activateWindow(tracksWindow)
                            } else {
                                AppViewModel.setTracksWindowOpen(true)
                            }
                        }
                    }
                }

                // 独立自洽的播放速度控制器（自动绑定持久化的常规恢复档位）
                AppSpeedController {
                    id: speedControllerItem
                    objectName: "speedController"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    targetSpeed: AppViewModel.targetSpeed
                    previousSpeedBeforeMax: AppViewModel.lastNormalSpeed
                    actualSpeedText: AppViewModel.actualSpeedText
                    actualSimSpeedText: AppViewModel.actualSimSpeedText
                    onSpeedChanged: function(nextSpeed) {
                        AppViewModel.setTargetSpeed(nextSpeed)
                    }
                }
            }
        }
    }

    // -------------------- 最底部三段式工业风状态条（左：实时操作提示 / 中：精简操作状态 / 右：常驻加载与内存信息） --------------------
    AppStatusStrip {
        id: statusStrip
        objectName: "statusStrip"
        visible: AppViewModel.statusBarVisible
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        hintText: TooltipBus.statusHintFor(mainWindow.contentItem)
        message: AppViewModel.statusMessage
        level: AppViewModel.statusLevel
        rightInfo: AppViewModel.statusRightInfo
    }
    }
}
