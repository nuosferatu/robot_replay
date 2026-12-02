import QtQuick
import QtQuick.Window
import QtQml
import RobotReplay
import RobotReplay.App 1.0
import RobotReplay.Render 1.0

// 主窗口视图：
// - 标准原生系统窗体；
// - 左侧仅置顶 Frame 与可折叠 Camera，其余 Grid/Axes/PointCloud/Pose/Log 均为统一渲染器；
// - 支持左右停靠边栏自由拖拽调宽、右键菜单管理渲染器、自定义 Topic 预设与视口左上角高亮时间戳。
Window {
    id: mainWindow

    width: 1360
    height: 840
    minimumWidth: Math.min(Math.round(Theme.dp(980) * Theme.canvasScale), 1400)
    minimumHeight: Math.min(Math.round(Theme.dp(620) * Theme.canvasScale), 820)
    visible: true
    color: Theme.bgBase
    title: "Robot Replay"
    flags: Qt.Window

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
    property string customTopicTitle: I18n.tr("displays.add_custom_topic")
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

    property int logPanelLayoutRevision: 0
    property int rendererCardLabelWidth: Theme.labelColWidth
    property int workspaceDropdownCustomWidth: Theme.workspaceDropdownWidth

    // 当前打开的独立窗口列表模型（供顶部 Window 菜单动态列出并支持点击置前与对勾高亮）
    ListModel {
        id: openDetachedWindowsModel
    }
    property var detachedWindowRefMap: ({})

    // 统一自绘 QML 顶栏菜单与各窗口独立布局状态（关闭后再次打开默认从 Dock 模式启动，仅通过标题栏左侧按钮切换 Float/Dock）
    property string displaysPosition: "dock"
    property string selectionPosition: "dock"
    property string detailsPosition: "dock"
    property string imagesPosition: "dock"
    property string logsPosition: "dock"
    property string debugPosition: "dock"
    property int customMenuRevision: 0
    property bool syncingWorkspaceLayout: false
    property bool shuttingDown: false
    property int appliedLayoutRevision: -1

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

    // 与 gl_viewport_item.cc::ResolvePresetColor 严格一致的预设色板
    function resolvePresetSwatchColor(colorName) {
        const light = Theme.isLight
        if (colorName === "gray") {
            return light ? "#949CA8" : "#575E6B"
        }
        if (colorName === "green") {
            return light ? "#1A9447" : "#47DB7A"
        }
        if (colorName === "amber") {
            return light ? "#D17A0D" : "#F5B838"
        }
        if (colorName === "red") {
            return light ? "#D12E2E" : "#F05C57"
        }
        if (colorName === "blue") {
            return light ? "#1F6BD9" : "#47A3F5"
        }
        if (colorName === "white") {
            return light ? "#2E3847" : "#EBF0F7"
        }
        // 默认 cyan
        return light ? "#0F75C2" : "#42D1F5"
    }

    function resolveColormapGradient(name) {
        if (name === "grayscale") {
            return ["#1F1F1F", "#6B6B6B", "#B5B5B5", "#FAFAFA"]
        }
        if (name === "viridis") {
            return ["#440154", "#3B528B", "#21918C", "#FDE725"]
        }
        if (name === "plasma") {
            return ["#0D0887", "#7E03A8", "#CC4778", "#F0F921"]
        }
        if (name === "turbo") {
            return ["#30123B", "#28BCEB", "#A4FC3C", "#7A0403"]
        }
        if (name === "rainbow") {
            return ["#7A1FEB", "#1A73FA", "#38E042", "#FA2E24"]
        }
        // 默认 jet
        return ["#00008F", "#00BFFF", "#FFE600", "#8F0000"]
    }

    function buildColorCheckItems(currentVal) {
        let list = []
        for (let i = 0; i < colorPresets.length; ++i) {
            const v = colorPresets[i]
            list.push({
                id: v,
                label: I18n.colorLabel(v),
                swatchColor: resolvePresetSwatchColor(v),
                checked: v === currentVal
            })
        }
        return list
    }

    function buildColormapCheckItems(currentVal) {
        let list = []
        for (let i = 0; i < colormapPresets.length; ++i) {
            const v = colormapPresets[i]
            list.push({
                id: v,
                label: v,
                swatchGradient: resolveColormapGradient(v),
                checked: v === currentVal
            })
        }
        return list
    }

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

    function cloneMap(src) {
        let out = {}
        if (!src) {
            return out
        }
        for (let k in src) {
            out[k] = src[k]
        }
        return out
    }

    function commitPanelDockMode(panelKey, mode) {
        if (syncingWorkspaceLayout || shuttingDown) {
            return
        }
        AppViewModel.setPanelDockMode(panelKey, mode)
    }

    function movePanelInSidebar(side, dockArea, panelKey, delta) {
        const docked = dockArea.dockedPanelKeys()
        const pos = docked.indexOf(panelKey)
        const targetPos = pos + delta
        if (pos < 0 || targetPos < 0 || targetPos >= docked.length) {
            return
        }
        const otherKey = docked[targetPos]
        const defaultOrder = (side === "left")
                                 ? ["displays", "selection"]
                                 : ["details", "images", "logs", "debug"]
        let nextOrder = []
        const curOrder = dockArea.panelOrder || []
        for (let i = 0; i < curOrder.length; ++i) {
            if (nextOrder.indexOf(curOrder[i]) < 0) {
                nextOrder.push(curOrder[i])
            }
        }
        for (let i = 0; i < defaultOrder.length; ++i) {
            if (nextOrder.indexOf(defaultOrder[i]) < 0) {
                nextOrder.push(defaultOrder[i])
            }
        }
        const idxA = nextOrder.indexOf(panelKey)
        const idxB = nextOrder.indexOf(otherKey)
        if (idxA < 0 || idxB < 0) {
            return
        }
        nextOrder[idxA] = otherKey
        nextOrder[idxB] = panelKey
        dockArea.panelOrder = nextOrder
        if (dockArea.refreshDockedLayout) {
            dockArea.refreshDockedLayout()
        }
        dockArea.splitRevision++
        if (!mainWindow.syncingWorkspaceLayout && !mainWindow.shuttingDown) {
            AppViewModel.setSidebarLayout(side, dockArea.panelOrder, dockArea.panelWeights)
        }
    }

    function syncPanelDetachedState(panelObj, isVisible, desiredPos) {
        if (!panelObj) {
            return
        }
        if (isVisible && desiredPos === "float") {
            if (!panelObj.detached) {
                panelObj.floatToWindow()
            }
        } else if (panelObj.detached) {
            panelObj.dockToSidebar()
        }
    }

    function applyPersistedWindowLayout() {
        if (shuttingDown) {
            return
        }
        syncingWorkspaceLayout = true
        try {
            if (!leftResizeMouse.pressed) {
                leftPanelWidth = AppViewModel.leftPanelWidth
            }
            if (!rightResizeMouse.pressed) {
                rightPanelWidth = AppViewModel.rightPanelWidth
            }

            displaysPosition = AppViewModel.panelDockMode("displays")
            selectionPosition = AppViewModel.panelDockMode("selection")
            detailsPosition = AppViewModel.panelDockMode("details")
            imagesPosition = AppViewModel.panelDockMode("images")
            logsPosition = AppViewModel.panelDockMode("logs")
            debugPosition = AppViewModel.panelDockMode("debug")

            syncPanelDetachedState(leftPanel, AppViewModel.leftPanelVisible, displaysPosition)
            syncPanelDetachedState(selectionPanel, AppViewModel.selectionPanelVisible, selectionPosition)
            syncPanelDetachedState(detailsPanel, AppViewModel.detailsPanelVisible, detailsPosition)
            syncPanelDetachedState(imagesPanel, AppViewModel.imagesPanelVisible, imagesPosition)
            syncPanelDetachedState(logsPanel, AppViewModel.logPanelVisible, logsPosition)
            syncPanelDetachedState(probeDrawer, AppViewModel.debugPanelVisible, debugPosition)

            if (!leftDockResizeMouse.pressed) {
                leftDockArea.panelOrder = AppViewModel.leftSidebarPanels
                leftDockArea.panelWeights = cloneMap(AppViewModel.leftSidebarWeights)
                leftDockArea.splitRevision++
            }
            if (!rightDockArea.anySplitterPressed) {
                rightDockArea.panelOrder = AppViewModel.rightSidebarPanels
                rightDockArea.panelWeights = cloneMap(AppViewModel.rightSidebarWeights)
                rightDockArea.refreshDockedLayout()
                rightDockArea.splitRevision++
            }

            appliedLayoutRevision = AppViewModel.layoutRevision
        } finally {
            syncingWorkspaceLayout = false
        }
        logPanelLayoutRevision++
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleDisplaysVisibility() {
        displaysPosition = "dock"
        if (AppViewModel.leftPanelVisible) {
            AppViewModel.setLeftPanelVisible(false)
        } else {
            AppViewModel.setLeftPanelVisible(true)
            leftPanel.dockToSidebar()
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleSelectionVisibility() {
        selectionPosition = "dock"
        if (AppViewModel.selectionPanelVisible) {
            AppViewModel.setSelectionPanelVisible(false)
        } else {
            AppViewModel.setSelectionPanelVisible(true)
            selectionPanel.dockToSidebar()
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleDetailsVisibility() {
        detailsPosition = "dock"
        if (AppViewModel.detailsPanelVisible) {
            AppViewModel.setDetailsPanelVisible(false)
        } else {
            AppViewModel.setDetailsPanelVisible(true)
            detailsPanel.dockToSidebar()
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleImagesVisibility() {
        imagesPosition = "dock"
        if (AppViewModel.imagesPanelVisible) {
            AppViewModel.setImagesPanelVisible(false)
        } else {
            AppViewModel.setImagesPanelVisible(true)
            imagesPanel.dockToSidebar()
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleLogsVisibility() {
        logsPosition = "dock"
        if (AppViewModel.logPanelVisible) {
            AppViewModel.setLogPanelVisible(false)
        } else {
            AppViewModel.setLogPanelVisible(true)
            logsPanel.dockToSidebar()
        }
        logPanelLayoutRevision++
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    function toggleDebugVisibility() {
        debugPosition = "dock"
        if (AppViewModel.debugPanelVisible) {
            AppViewModel.setDebugPanelVisible(false)
        } else {
            AppViewModel.setDebugPanelVisible(true)
            probeDrawer.dockToSidebar()
        }
        syncOpenDetachedWindowsModel()
        customMenuRevision++
    }

    readonly property var nativeMenuBarModel: buildCustomMenuBarModel(
        customMenuRevision,
        AppViewModel.workspaceModified,
        AppViewModel.leftPanelVisible,
        AppViewModel.selectionPanelVisible,
        AppViewModel.detailsPanelVisible,
        AppViewModel.imagesPanelVisible,
        AppViewModel.logPanelVisible,
        AppViewModel.debugPanelVisible,
        AppViewModel.tracksWindowOpen,
        AppViewModel.activeAppWindow,
        playbackStopped,
        I18n.language
    )
    onNativeMenuBarModelChanged: {
        if (!shuttingDown) {
            AppViewModel.syncNativeMenuBar(nativeMenuBarModel)
        }
    }

    function buildCustomMenuBarModel(rev, wsModified, leftVis, selVis, detailsVis, imagesVis, logsVis, debugVis, tracksVis, actWin, isStopped, langCode) {
        void rev
        void actWin
        void langCode

        // 1. View 菜单：各窗口的显示/隐藏勾选开关（关闭后重新打开一律以 Dock 模式启动）
        let viewItems = [
            {
                id: "view_toggle_displays",
                label: I18n.tr("panel.displays"),
                checkable: true,
                checked: Boolean(leftVis)
            },
            {
                id: "view_toggle_selection",
                label: I18n.tr("panel.selection"),
                checkable: true,
                checked: Boolean(selVis)
            },
            {
                id: "view_toggle_details",
                label: I18n.tr("panel.details"),
                checkable: true,
                checked: Boolean(detailsVis)
            },
            {
                id: "view_toggle_images",
                label: I18n.tr("panel.images"),
                checkable: true,
                checked: Boolean(imagesVis)
            },
            {
                id: "view_toggle_logs",
                label: I18n.tr("panel.logs"),
                checkable: true,
                checked: Boolean(logsVis)
            },
            {
                id: "view_toggle_debug",
                label: I18n.tr("panel.debug"),
                checkable: true,
                checked: Boolean(debugVis)
            },
            {
                id: "view_toggle_tracks",
                label: I18n.tr("panel.tracks_window"),
                checkable: true,
                checked: Boolean(tracksVis)
            }
        ]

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
                title: mainWindow.title,
                items: [
                    { id: "app_about", label: I18n.tr("menu.about") },
                    { type: "separator" },
                    { id: "app_preferences", label: I18n.tr("menu.preferences") },
                    { type: "separator" },
                    { id: "app_quit", label: I18n.tr("menu.quit") }
                ]
            },
            {
                id: "file",
                title: I18n.tr("menu.file"),
                items: [
                    { id: "file_open_log_dir", label: I18n.tr("menu.open_log_dir"), enabled: Boolean(isStopped) },
                    { type: "separator" },
                    { id: "file_save_layout", label: I18n.tr("menu.save_layout"), enabled: Boolean(wsModified) },
                    { id: "file_revert_layout", label: I18n.tr("menu.revert_layout"), enabled: Boolean(wsModified) }
                ]
            },
            {
                id: "view",
                title: I18n.tr("menu.view"),
                items: viewItems
            },
            {
                id: "window",
                title: I18n.tr("menu.window"),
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
        } else if (itemId === "view_toggle_logs") {
            toggleLogsVisibility()
        } else if (itemId === "view_toggle_debug") {
            toggleDebugVisibility()
        } else if (itemId === "view_toggle_tracks") {
            AppViewModel.setTracksWindowOpen(!AppViewModel.tracksWindowOpen)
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

        if (logsPanel && logsPanel.panelVisible && logsPanel.detached && logsPanel.detachedWindowItem) {
            desired.push({ winKey: "logs", winTitle: logsPanel.windowTitle })
            refMap["logs"] = logsPanel.detachedWindowItem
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
        applyPersistedWindowLayout()
        AppViewModel.syncNativeMenuBar(nativeMenuBarModel)
        Qt.callLater(function() {
            if (!mainWindow.shuttingDown) {
                mainWindow.applyPersistedWindowLayout()
                AppViewModel.syncNativeMenuBar(mainWindow.nativeMenuBarModel)
            }
        })
        refreshUiDebugFrames()
    }

    Component.onDestruction: {
        AppViewModel.clearNativeMenuBar()
    }

    function closeOwnedChildWindows() {
        shuttingDown = true
        aboutWindowOpen = false
        unsavedModalOpen = false
        AppViewModel.setSettingsWindowOpen(false)
        AppViewModel.setConfigWindowOpen(false)
        if (tracksWindow && tracksWindow.visible) {
            tracksWindow.hide()
        }
        leftPanel.detached = false
        selectionPanel.detached = false
        detailsPanel.detached = false
        imagesPanel.detached = false
        logsPanel.detached = false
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
            { id: "directoryBar", label: "Top Bar", item: directoryBar },
            { id: "logDirDropdown", label: "Log Directory Dropdown", item: logDirDropdown },
            { id: "browseButton", label: "Browse Button", item: browseButton },
            { id: "workspaceDropdown", label: "Workspace Dropdown", item: workspaceDropdown },
            { id: "workspaceConfigButton", label: "Workspace Config Button", item: workspaceConfigButton },
            { id: "leftPanel", label: "Displays Panel", item: leftPanel },
            { id: "selectionPanel", label: "Selection Panel", item: selectionPanel.panelItem },
            { id: "frameRow", label: "Frame Row", item: frameRow },
            { id: "frameRadioGroup", label: "Frame Radio Group", item: frameRadioGroup },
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
            { id: "viewportModeColumn", label: "Viewport Mode Buttons", item: viewportModeColumn },
            { id: "resetViewButton", label: "Reset View Button", item: resetViewButton }
        )

        specs.push(
            { id: "detailsPanel", label: "Details Panel", item: detailsPanel.panelItem },
            { id: "imagesPanel", label: "Images Panel", item: imagesPanel.panelItem },
            { id: "logPanel", label: "Logs Panel", item: logsPanel.panelItem }
        )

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
            mainWindow.syncOpenDetachedWindowsModel()
            mainWindow.customMenuRevision++
            if (!mainWindow.syncingWorkspaceLayout && !mainWindow.shuttingDown &&
                mainWindow.appliedLayoutRevision !== AppViewModel.layoutRevision) {
                mainWindow.applyPersistedWindowLayout()
            }
        }
        function onActiveAppWindowChanged() {
            mainWindow.customMenuRevision++
        }
        function onNativeMenuAboutToOpen() {
            mainWindow.closePopup()
            TooltipBus.hideAll()
        }
        function onNativeMenuItemTriggered(itemId) {
            mainWindow.handleCustomMenuItemTriggered(itemId)
        }
    }

    // 按锚点控件打开左对齐下拉菜单（自动路由至主窗口或独立弹出面板窗口，下方空间不足时自动向上展开）
    function openPopup(tag, anchorItem, items, callback, multiSelect, minWidth, deletable, deleteCallback) {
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
            list.push({
                id: v,
                label: I18n.topicLabel(v),
                checked: v === currentVal,
                monospace: Boolean(includeCustomAdd && v !== "None")
            })
        }
        if (includeCustomAdd) {
            list.push({ id: customSentinel, label: I18n.tr("common.custom_ellipsis"), checked: false })
        }
        return list
    }

    // 构建单步过滤下拉条目：Any 首字母大写，各 Topic 左侧展示灰色圆角数据类型标签
    function buildStepFilterPopupItems(options, currentFilter) {
        let list = []
        const opts = options || []
        const normCur = (!currentFilter || currentFilter === "Any") ? "any" : currentFilter
        for (let i = 0; i < opts.length; ++i) {
            const opt = opts[i]
            const optId = opt.id || ""
            list.push({
                id: optId,
                label: opt.label || optId,
                badge: opt.badge || "",
                checked: optId === normCur,
                monospace: optId !== "any" && optId !== "Any"
            })
        }
        return list
    }

    // 构建统一位姿同步下拉条目：按数据模型允许的位姿类型聚合全部候选 Topic，并携带左侧类型标签 badge
    function buildSyncPosePopupItems(options, curType, curTopic) {
        let list = []
        const opts = options || []
        const isNone = !curType || curType === "None" || !curTopic || curTopic === "None"
        for (let i = 0; i < opts.length; ++i) {
            const opt = opts[i]
            const optType = opt.type || ""
            const optTopic = opt.topic || "None"
            const isChecked = isNone
                                  ? (optType.length === 0)
                                  : (optType === curType && optTopic === curTopic)
            list.push({
                id: opt.id || (optType + "|" + optTopic),
                label: I18n.topicLabel(opt.label || optTopic),
                badge: opt.badge || "",
                checked: isChecked,
                monospace: optType.length > 0 && optTopic !== "None"
            })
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
        property: "canvasScale"
        value: AppViewModel.canvasScaleFactor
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

    Binding {
        target: Theme
        property: "uiFontSize"
        value: AppViewModel.uiFontSize
    }

    Binding {
        target: Theme
        property: "monoFontSize"
        value: AppViewModel.monoFontSize
    }

    // 将外部配置文件（tooltips.json）加载的提示词典注入全局 TooltipBus 单例
    Binding {
        target: TooltipBus
        property: "catalog"
        value: AppViewModel.tooltipsCatalog
    }

    // 将核心语言偏好注入全局 I18n 单例（支持实时无重启切换）
    Binding {
        target: I18n
        property: "language"
        value: AppViewModel.language
    }

    Connections {
        target: I18n
        function onLanguageChanged() {
            Qt.callLater(function() {
                mainWindow.syncOpenDetachedWindowsModel()
                mainWindow.customMenuRevision++
            })
        }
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

    function centerChildWindow(win) {
        if (!win || mainWindow.width <= 0 || mainWindow.height <= 0) {
            return
        }
        const applyCenter = function() {
            if (!win) {
                return
            }
            const w = win.width > 0 ? win.width : 400
            const h = win.height > 0 ? win.height : 300
            const origin = AppViewModel.windowGlobalOrigin(mainWindow)
            win.x = Math.round(origin.x + (mainWindow.width - w) / 2)
            win.y = Math.round(origin.y + (mainWindow.height - h) / 2)
        }
        applyCenter()
        Qt.callLater(applyCenter)
    }

    // 全平台统一自建 QML 模态日志目录选择器（选定目录后只显示路径，绝不在点击 Play 前预加载）
    DirectoryPickerWindow {
        id: directoryPickerWindow
        transientParent: mainWindow
        visible: mainWindow.directoryPickerOpen
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        onVisibleChanged: {
            if (visible) {
                mainWindow.centerChildWindow(directoryPickerWindow)
            }
        }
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
        onVisibleChanged: {
            if (visible) {
                mainWindow.centerChildWindow(aboutWindow)
            }
        }
        onCloseRequested: mainWindow.aboutWindowOpen = false
    }

    SettingsWindow {
        id: settingsWindow
        transientParent: mainWindow
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        onVisibleChanged: {
            if (visible) {
                mainWindow.centerChildWindow(settingsWindow)
            }
            mainWindow.syncOpenDetachedWindowsModel()
        }
    }

    ConfigurationWindow {
        id: configWindow
        transientParent: mainWindow
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
        property bool _autoCenterActive: false
        Timer {
            id: configAutoCenterTimer
            interval: 150
            repeat: false
            onTriggered: configWindow._autoCenterActive = false
        }
        onVisibleChanged: {
            if (visible) {
                _autoCenterActive = true
                configAutoCenterTimer.restart()
                mainWindow.centerChildWindow(configWindow)
            } else {
                _autoCenterActive = false
                configAutoCenterTimer.stop()
            }
            mainWindow.syncOpenDetachedWindowsModel()
        }
        onWidthChanged: {
            if (visible && _autoCenterActive) {
                mainWindow.centerChildWindow(configWindow)
            }
        }
        onHeightChanged: {
            if (visible && _autoCenterActive) {
                mainWindow.centerChildWindow(configWindow)
            }
        }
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

    // 全局等比画布缩放容器：严格按 Theme.canvasScale 等比缩放，完全不影响内部任何布局与比例
    Item {
        id: scaledRoot
        width: parent.width / Theme.canvasScale
        height: parent.height / Theme.canvasScale
        scale: Theme.canvasScale
        transformOrigin: Item.TopLeft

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
                        font.pixelSize: Theme.monoFontSizeMicro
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
            onWheel: function(wheel) {
                wheel.accepted = true
            }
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
                        font.family: Theme.monoFontFamily
                        font.pixelSize: Theme.monoFontSizeSm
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
                            text: I18n.tr("common.cancel")
                            implicitWidth: 64
                            tooltipText: TooltipBus.text("dialog.custom_topic_cancel")
                            onClicked: mainWindow.customTopicModalOpen = false
                        }

                        AppButton {
                            id: customTopicApplyBtn
                            text: I18n.tr("common.apply")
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

    // -------------------- 主窗口内容区 --------------------
    Item {
        id: mainWindowRoot
        anchors.fill: parent

        // -------------------- 顶部日志目录历史与工作区栏 --------------------
        Rectangle {
            id: directoryBar
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: Theme.directoryBarHeight
            color: Theme.bgHeader

        Text {
            id: logDirLabel
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            text: I18n.tr("topbar.log_directory")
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
                iconSource: ":/ui_icons/browse.png"
                iconSize: 16
                borderless: true
                enabledState: mainWindow.playbackStopped
                tooltipText: TooltipBus.text("topbar.browse_button")
                statusHint: TooltipBus.text("status.browse_button")
                onClicked: {
                    if (mainWindow.playbackStopped) {
                        mainWindow.openDirectoryPicker()
                    }
                }
            }

            Item {
                id: topBarWorkspaceDivider
                objectName: "topBarWorkspaceDivider"
                width: 1
                height: directoryBar.height
                anchors.verticalCenter: parent.verticalCenter

                Rectangle {
                    objectName: "topBarWorkspaceDividerHighlight"
                    visible: topBarDividerMouse.containsMouse || topBarDividerMouse.pressed
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 3
                    radius: 1
                    color: Theme.borderAccent
                }

                MouseArea {
                    id: topBarDividerMouse
                    objectName: "topBarWorkspaceDividerMouse"
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 6
                    hoverEnabled: true
                    cursorShape: Qt.SplitHCursor

                    property real pressGlobalX: 0
                    property int startDropdownWidth: 0

                    onPressed: function(mouse) {
                        TooltipBus.hideAll()
                        pressGlobalX = mapToItem(scaledRoot, mouse.x, 0).x
                        startDropdownWidth = workspaceDropdown.width
                    }

                    onPositionChanged: function(mouse) {
                        if (!pressed) {
                            return
                        }
                        const curX = mapToItem(scaledRoot, mouse.x, 0).x
                        const nextWidth = Math.round(startDropdownWidth - (curX - pressGlobalX))
                        mainWindow.workspaceDropdownCustomWidth = Math.max(
                            workspaceDropdown.minWidthLimit,
                            Math.min(workspaceDropdown.maxWidthLimit, nextWidth)
                        )
                    }
                }
            }

            Text {
                id: workspaceLabel
                anchors.verticalCenter: parent.verticalCenter
                text: I18n.tr("topbar.workspace")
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
                readonly property int minWidthLimit: 80
                readonly property int maxWidthLimit: Math.max(
                    minWidthLimit,
                    Math.floor(directoryBar.width - logDirLabel.width - browseButton.width - workspaceLabel.width - workspaceConfigButton.width - Theme.spacingSm * 7 - 120)
                )
                implicitWidth: Math.max(minWidthLimit, Math.min(maxWidthLimit, mainWindow.workspaceDropdownCustomWidth))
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
                          : I18n.tr("topbar.no_log_dir")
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
    }

    // -------------------- 中央主工作区（左停靠栏：Displays + Selection / 3D 视口 / 右停靠栏：Logs + Debug） --------------------
    Item {
        id: workspaceArea
        anchors.top: directoryBar.bottom
        anchors.bottom: playbackBar.top
        anchors.left: parent.left
        anchors.right: parent.right

        // 左侧多停靠容器（Displays Panel 与 Selection Panel 支持按工作区记忆的顺序与高度比例停靠，均支持独立停靠或浮动）
        Item {
            id: leftDockArea
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            width: Math.max(Theme.minLeftPanelWidth, mainWindow.leftPanelWidth)

            property var panelOrder: ["displays", "selection"]
            property var panelWeights: ({ "displays": 0.5, "selection": 0.5 })
            property int splitRevision: 0
            readonly property int minPaneHeight: 80
            readonly property int cardGap: Theme.spacingXs

            function cardY(slot, total) {
                if (total <= 0) {
                    return 0
                }
                const topPad = (slot === 0) ? 0 : Math.ceil(cardGap * 0.5)
                return slotY(slot, total) + topPad
            }

            function cardHeight(slot, total) {
                if (total <= 0) {
                    return 0
                }
                const topPad = (slot === 0) ? 0 : Math.ceil(cardGap * 0.5)
                const botPad = (slot + 1 >= total) ? 0 : Math.floor(cardGap * 0.5)
                return Math.max(0, slotHeight(slot, total) - topPad - botPad)
            }

            function isPanelKeyDockedVisible(key) {
                if (key === "displays") {
                    return leftPanel.isDockedVisible
                }
                if (key === "selection") {
                    return selectionPanel.isDockedVisible
                }
                return false
            }

            function dockedPanelKeys() {
                void splitRevision
                void panelOrder
                let keys = []
                const order = panelOrder || ["displays", "selection"]
                for (let i = 0; i < order.length; ++i) {
                    const k = order[i]
                    if (isPanelKeyDockedVisible(k) && keys.indexOf(k) < 0) {
                        keys.push(k)
                    }
                }
                if (leftPanel.isDockedVisible && keys.indexOf("displays") < 0) {
                    keys.push("displays")
                }
                if (selectionPanel.isDockedVisible && keys.indexOf("selection") < 0) {
                    keys.push("selection")
                }
                return keys
            }

            function slotForKey(key) {
                return dockedPanelKeys().indexOf(key)
            }

            function computeSlotBounds(total) {
                void splitRevision
                void panelWeights
                const h = Math.max(0, leftDockArea.height)
                if (total <= 0) {
                    return [0]
                }
                if (total === 1 || h <= 0) {
                    let simple = [0]
                    for (let s = 1; s <= total; ++s) {
                        simple.push(h)
                    }
                    return simple
                }
                const keys = dockedPanelKeys()
                let weights = []
                let sumW = 0
                for (let i = 0; i < total; ++i) {
                    const k = i < keys.length ? keys[i] : ("slot_" + i)
                    const raw = panelWeights[k]
                    const w = (raw !== undefined && raw > 0) ? raw : 0.5
                    weights.push(w)
                    sumW += w
                }
                if (sumW <= 0) {
                    sumW = total
                }
                const effectiveMin = Math.min(minPaneHeight, Math.floor((h - 1) / total))
                let heights = []
                for (let i = 0; i < total; ++i) {
                    heights.push(h * (weights[i] / sumW))
                }
                for (let pass = 0; pass < total; ++pass) {
                    let deficit = 0
                    let flexTotal = 0
                    for (let i = 0; i < total; ++i) {
                        if (heights[i] < effectiveMin) {
                            deficit += (effectiveMin - heights[i])
                            heights[i] = effectiveMin
                        } else {
                            flexTotal += (heights[i] - effectiveMin)
                        }
                    }
                    if (deficit <= 0.001 || flexTotal <= 0.001) {
                        break
                    }
                    const shrink = Math.min(1.0, deficit / flexTotal)
                    for (let i = 0; i < total; ++i) {
                        if (heights[i] > effectiveMin) {
                            heights[i] -= (heights[i] - effectiveMin) * shrink
                        }
                    }
                }
                let bounds = [0]
                let acc = 0
                for (let i = 0; i < total - 1; ++i) {
                    acc += heights[i]
                    bounds.push(Math.round(acc))
                }
                bounds.push(h)
                return bounds
            }

            function slotY(slot, total) {
                void splitRevision
                if (total <= 1 || slot <= 0) {
                    return 0
                }
                const bounds = computeSlotBounds(total)
                const idx = Math.max(0, Math.min(bounds.length - 1, slot))
                return bounds[idx]
            }

            function slotHeight(slot, total) {
                void splitRevision
                if (total <= 1) {
                    return leftDockArea.height
                }
                const bounds = computeSlotBounds(total)
                if (slot < 0 || slot + 1 >= bounds.length) {
                    return 0
                }
                return Math.max(0, bounds[slot + 1] - bounds[slot])
            }

            readonly property int dockedCount: (leftPanel.isDockedVisible ? 1 : 0) +
                                               (selectionPanel.isDockedVisible ? 1 : 0)
            readonly property int displaysSlot: slotForKey("displays")
            readonly property int selectionSlot: slotForKey("selection")
            readonly property int dividerY: dockedCount > 1 ? slotY(1, dockedCount) : Math.max(0, height)
            visible: dockedCount > 0

            Rectangle {
                anchors.fill: parent
                color: Theme.bgBase
            }

            // 左侧可调宽显示边栏（DISPLAYS）
            AppPanel {
                id: leftPanel
                objectName: "leftPanel"
                panelVisible: AppViewModel.leftPanelVisible
                x: leftDockArea.cardGap
                y: leftPanel.isDockedVisible
                       ? leftDockArea.cardY(leftDockArea.displaysSlot, leftDockArea.dockedCount)
                       : 0
                width: Math.max(0, leftDockArea.width - leftDockArea.cardGap * 2)
                height: leftPanel.isDockedVisible
                            ? leftDockArea.cardHeight(leftDockArea.displaysSlot, leftDockArea.dockedCount)
                            : 0
                title: I18n.tr("panel.displays")
                windowTitle: I18n.tr("panel.displays")
                detachedDefaultWidth: Math.max(300, mainWindow.leftPanelWidth)
                detachedDefaultHeight: 620
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                reorderable: true
                canMoveUp: leftPanel.isDockedVisible && leftDockArea.displaysSlot > 0
                canMoveDown: leftPanel.isDockedVisible && leftDockArea.displaysSlot >= 0 &&
                             (leftDockArea.displaysSlot + 1) < leftDockArea.dockedCount
                onMoveUpRequested: mainWindow.movePanelInSidebar("left", leftDockArea, "displays", -1)
                onMoveDownRequested: mainWindow.movePanelInSidebar("left", leftDockArea, "displays", 1)
            onDetachRequested: mainWindow.closePopup()
            onDetachedChanged: {
                if (leftPanel.detached) {
                    mainWindow.displaysPosition = "float"
                    mainWindow.commitPanelDockMode("displays", "float")
                }
                mainWindow.syncOpenDetachedWindowsModel()
                mainWindow.customMenuRevision++
            }
            onDocked: {
                mainWindow.displaysPosition = "dock"
                mainWindow.commitPanelDockMode("displays", "dock")
                mainWindow.customMenuRevision++
            }
            onPanelVisibleChanged: {
                if (!leftPanel.panelVisible) {
                    mainWindow.displaysPosition = "dock"
                }
                mainWindow.syncOpenDetachedWindowsModel()
            }
            onCloseRequested: {
                mainWindow.displaysPosition = "dock"
                AppViewModel.setLeftPanelVisible(false)
            }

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
                        height: Math.max(Theme.controlHeight, frameRadioGroup.implicitHeight)

                        Text {
                            id: frameLabel
                            anchors.left: parent.left
                            anchors.leftMargin: Theme.spacingXs
                            anchors.verticalCenter: parent.verticalCenter
                            text: I18n.tr("displays.frame")
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
                            color: Theme.textSecondary

                            AppTooltipArea {
                                tooltipText: TooltipBus.text("layers.frame_label")
                            }
                        }

                        AppRadioGroup {
                            id: frameRadioGroup
                            objectName: "frameRadioGroup"
                            anchors.left: frameLabel.right
                            anchors.leftMargin: Theme.spacingSm
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            equalWidth: true
                            fontSize: Theme.fontSizeXs
                            horizontalPadding: 4
                            currentValue: AppViewModel.coordFrame
                            statusHint: TooltipBus.text("status.frame_dropdown")
                            options: [
                                { value: "map", label: "map", objectName: "frameOptionMap" },
                                { value: "base_link", label: "base_link", objectName: "frameOptionBaseLink" }
                            ]
                            onSelected: function(val) { AppViewModel.setCoordFrame(val) }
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
                        radius: Theme.radiusMd + 2

                        Column {
                            id: cameraCardCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 1

                            Rectangle {
                                width: parent.width
                                height: Theme.cardHeaderHeight
                                color: Theme.bgHeader
                                radius: Math.max(0, cameraCard.radius - 1)

                                Rectangle {
                                    visible: AppViewModel.cameraExpanded
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    height: parent.radius
                                    color: parent.color
                                }

                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: Theme.spacingSm
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: I18n.tr("displays.camera")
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
                                    font.pixelSize: Theme.monoFontSizeXs
                                    color: Theme.textSecondary
                                    lineHeight: 1.45
                                    text: I18n.tr("displays.camera_mode") + (AppViewModel.cameraViewMode === "top_ortho"
                                                          ? I18n.tr("displays.camera_mode_top")
                                                          : (AppViewModel.cameraViewMode === "side_ortho"
                                                                 ? I18n.tr("displays.camera_mode_side")
                                                                 : I18n.tr("displays.camera_mode_persp"))) + "\n"
                                        + I18n.tr("displays.camera_yaw") + AppViewModel.cameraYawDeg.toFixed(1) + "\n"
                                        + I18n.tr("displays.camera_pitch") + AppViewModel.cameraPitchDeg.toFixed(1) + "\n"
                                        + I18n.tr("displays.camera_dist") + AppViewModel.cameraDistance.toFixed(2) + "\n"
                                        + I18n.tr("displays.camera_focus")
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
                            text: I18n.tr("displays.renderers")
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
                            objectName: "addRendererButton"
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
                                        { id: "occupancy_map_3d", label: "Occupancy Map 3D", checked: false },
                                        { id: "static_stl", label: "Static STL", checked: false },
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
                            // 使用长度作为 model 保持卡片委托在属性实时更新（如滑条连续拖拽）期间稳定存活不被重建
                            model: AppViewModel.renderersModel.length

                            Rectangle {
                                id: rendererCard
                                objectName: "rendererCardItem"
                                required property int index
                                readonly property var modelData: AppViewModel.renderersModel[index] || ({})
                                width: sidebarColumn.width
                                height: cardColumn.implicitHeight + 2
                                color: Theme.bgElevated
                                border.width: 1
                                border.color: Theme.borderSubtle
                                radius: Theme.radiusMd + 2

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
                                        height: Theme.cardHeaderHeight
                                        color: Theme.bgHeader
                                        radius: Math.max(0, rendererCard.radius - 1)

                                        Rectangle {
                                            visible: Boolean(modelData.expanded)
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.bottom: parent.bottom
                                            height: parent.radius
                                            color: parent.color
                                        }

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
                                                            label: isExp ? I18n.tr("displays.ctx_collapse") : I18n.tr("displays.ctx_expand"),
                                                            checked: false
                                                        },
                                                        {
                                                            id: "move_up",
                                                            label: I18n.tr("displays.ctx_move_up"),
                                                            checked: false,
                                                            enabled: canUp
                                                        },
                                                        {
                                                            id: "move_down",
                                                            label: I18n.tr("displays.ctx_move_down"),
                                                            checked: false,
                                                            enabled: canDown
                                                        },
                                                        {
                                                            id: "duplicate",
                                                            label: I18n.tr("displays.ctx_duplicate"),
                                                            checked: false
                                                        },
                                                        {
                                                            id: "remove",
                                                            label: I18n.tr("displays.ctx_remove"),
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

                                        // 最左侧：渲染器启用复选框（置于整行热区之上，正方形热区确保上、下、左内边距严格相等）
                                        Item {
                                            id: enableCheck
                                            anchors.left: parent.left
                                            anchors.top: parent.top
                                            anchors.bottom: parent.bottom
                                            width: height

                                            Rectangle {
                                                width: Theme.checkboxSize
                                                height: Theme.checkboxSize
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

                                        // 中间：渲染器显示名称（宽度不足时优先缩略名称，确保右侧类型标签完整显示）
                                        Text {
                                            id: rendererNameTitle
                                            anchors.left: enableCheck.right
                                            anchors.leftMargin: 0
                                            anchors.right: rendererTypeBadge.visible ? rendererTypeBadge.left : foldIndicator.left
                                            anchors.rightMargin: Theme.spacingXs
                                            anchors.verticalCenter: parent.verticalCenter
                                            elide: Text.ElideRight
                                            text: modelData.name || ""
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeSm
                                            color: modelData.enabled ? Theme.textPrimary : Theme.textMuted
                                        }

                                        // 折叠图标左侧：仅在卡片折叠时显示渲染器类型灰色圆角标签（始终完整显示不被截断）；展开后隐藏并由卡片首行 Renderer 展示
                                        Rectangle {
                                            id: rendererTypeBadge
                                            objectName: "rendererTypeBadge"
                                            visible: !Boolean(modelData.expanded) && (modelData.typeName || "").length > 0
                                            anchors.right: foldIndicator.left
                                            anchors.rightMargin: Theme.spacingXs
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: visible ? (rendererTypeBadgeText.implicitWidth + Theme.spacingXs * 2) : 0
                                            height: Theme.badgeHeight
                                            radius: 3
                                            color: Theme.isLight ? "#D2D7E0" : "#3A3F49"
                                            border.width: 1
                                            border.color: Theme.borderSubtle

                                            Text {
                                                id: rendererTypeBadgeText
                                                anchors.centerIn: parent
                                                text: modelData.typeName || ""
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.badgeFontSize
                                                font.weight: Font.Medium
                                                color: Theme.textSecondary
                                            }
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
                                        id: cardPropsColumn
                                        visible: Boolean(modelData.expanded)
                                        width: parent.width
                                        padding: Theme.spacingSm
                                        spacing: Theme.spacingXs

                                        readonly property int propRowWidth: parent.width - Theme.spacingSm * 2
                                        readonly property int propRowHeight: Math.max(Theme.controlHeight, Theme.cardHeaderHeight + 2)
                                        readonly property int minLabelColWidth: 52
                                        readonly property int maxLabelColWidth: Math.max(minLabelColWidth, propRowWidth - 84)
                                        readonly property int labelColWidth: Math.max(
                                            minLabelColWidth,
                                            Math.min(maxLabelColWidth, mainWindow.rendererCardLabelWidth)
                                        )

                                        // 通用只读属性：Renderer 类型（展开卡片后在首行展示，同时标题栏左侧类型标签自动隐藏）
                                        Item {
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_renderer")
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
                                                text: modelData.typeName || ""
                                            }
                                        }

                                        // 通用属性：Name
                                        Item {
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_name")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_resolution")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.grid_resolution_label")
                                                }
                                            }

                                            AppTextField {
                                                objectName: "rendererGridResolutionField_" + modelData.id
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.gridResolution)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val.trim())
                                                    if (!isNaN(num) && isFinite(num)) {
                                                        AppViewModel.setRendererGridResolution(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "grid"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_subdivisions")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.grid_subdivisions_label")
                                                }
                                            }

                                            AppTextField {
                                                objectName: "rendererGridSubdivisionsField_" + modelData.id
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: String(modelData.gridSubdivisions || 0)
                                                onEditingCommitted: function(val) {
                                                    const num = Number(val.trim())
                                                    if (val.trim().length > 0 && isFinite(num)) {
                                                        AppViewModel.setRendererGridSubdivisions(
                                                            modelData.id,
                                                            Math.round(num)
                                                        )
                                                    }
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "grid"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_major_cells")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.grid_major_cells_label")
                                                }
                                            }

                                            AppTextField {
                                                objectName: "rendererGridMajorCellsField_" + modelData.id
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: String(modelData.gridMajorCells || 0)
                                                onEditingCommitted: function(val) {
                                                    const num = Number(val.trim())
                                                    if (val.trim().length > 0 && isFinite(num)) {
                                                        AppViewModel.setRendererGridMajorCells(
                                                            modelData.id,
                                                            Math.round(num)
                                                        )
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- Axes 专用属性（几何样式 flat/arrow -> 颜色模式 rgb/solid/custom -> 长度/线半径/箭头参数） ----------
                                        Item {
                                            visible: modelData.kind === "axes"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_style")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.axes_shape_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 4
                                                currentValue: modelData.shapeStyle
                                                options: [
                                                    { value: "flat", label: I18n.tr("displays.opt_flat") },
                                                    { value: "arrow", label: I18n.tr("displays.opt_arrow") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererAxesShapeStyle(modelData.id, val)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "axes"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_color")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.axes_style_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 4
                                                currentValue: modelData.axesStyle
                                                options: [
                                                    { value: "rgb", label: I18n.tr("displays.opt_rgb") },
                                                    { value: "solid", label: I18n.tr("displays.opt_solid") },
                                                    { value: "custom", label: I18n.tr("displays.opt_custom") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererAxesStyle(modelData.id, val)
                                                }
                                            }
                                        }

                                        // Axes 逐轴独立选色（仅 custom 颜色模式显示）
                                        Item {
                                            visible: modelData.kind === "axes" && modelData.axesStyle === "custom"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_x_color")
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
                                                displayTextOverride: I18n.colorLabel(modelData.axisXColor)
                                                currentSwatchColor: mainWindow.resolvePresetSwatchColor(modelData.axisXColor)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("ax_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "ax_" + rid,
                                                        axisXDrop,
                                                        mainWindow.buildColorCheckItems(modelData.axisXColor),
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_y_color")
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
                                                displayTextOverride: I18n.colorLabel(modelData.axisYColor)
                                                currentSwatchColor: mainWindow.resolvePresetSwatchColor(modelData.axisYColor)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("ay_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "ay_" + rid,
                                                        axisYDrop,
                                                        mainWindow.buildColorCheckItems(modelData.axisYColor),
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_z_color")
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
                                                displayTextOverride: I18n.colorLabel(modelData.axisZColor)
                                                currentSwatchColor: mainWindow.resolvePresetSwatchColor(modelData.axisZColor)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("az_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "az_" + rid,
                                                        axisZDrop,
                                                        mainWindow.buildColorCheckItems(modelData.axisZColor),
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
                                                     modelData.kind === "occupancy_map_3d" ||
                                                     modelData.kind === "log_view" ||
                                                     modelData.kind === "details" ||
                                                     modelData.kind === "images"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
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
                                                displayTextOverride: I18n.topicLabel(modelData.topic)
                                                monospace: Boolean(modelData.topic && modelData.topic !== "None")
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
                                                                    I18n.tr("displays.custom_topic_title"),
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
                                                     modelData.kind === "marker_array" ||
                                                     modelData.kind === "occupancy_map_3d"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_decay_ms")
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

                                        // ---------- 统一位姿同步配置（直接选择允许的 Pose Topic，条目左侧带灰色数据类型圆角标签） ----------
                                        Item {
                                            visible: modelData.kind === "point_cloud" ||
                                                     modelData.kind === "multi_tof_points" ||
                                                     modelData.kind === "multi_laser" ||
                                                     modelData.kind === "path" ||
                                                     modelData.kind === "marker_array" ||
                                                     modelData.kind === "occupancy_map_3d"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_pose_topic")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.sync_pose_topic_label")
                                                }
                                            }

                                            AppDropdown {
                                                id: syncTopicDrop
                                                objectName: "rendererSyncPoseDropdown_" + modelData.id
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.syncPoseTopic
                                                displayTextOverride: I18n.topicLabel(modelData.syncPoseTopic)
                                                monospace: Boolean(modelData.syncPoseTopic && modelData.syncPoseTopic !== "None")
                                                currentBadge: modelData.syncPoseBadge || ""
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("stopic_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "stopic_" + rid,
                                                        syncTopicDrop,
                                                        mainWindow.buildSyncPosePopupItems(
                                                            modelData.availableSyncPoseOptions,
                                                            modelData.syncPoseType,
                                                            modelData.syncPoseTopic
                                                        ),
                                                        function(val) {
                                                            const sepIdx = val.indexOf("|")
                                                            const selType = sepIdx >= 0 ? val.slice(0, sepIdx) : ""
                                                            const selTopic = sepIdx >= 0 ? val.slice(sepIdx + 1) : val
                                                            if (selType === "none" || selType.length === 0 || selTopic.length === 0) {
                                                                AppViewModel.setRendererSyncPose(rid, "None", "None")
                                                            } else {
                                                                AppViewModel.setRendererSyncPose(rid, selType, selTopic)
                                                            }
                                                        },
                                                        false,
                                                        Math.max(syncTopicDrop.width, 200)
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "point_cloud"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_mode")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.pc_color_mode_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 4
                                                currentValue: modelData.colorMode
                                                options: [
                                                    { value: "solid", label: I18n.tr("displays.opt_solid") },
                                                    { value: "colormap", label: I18n.tr("displays.opt_colormap") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererColorMode(modelData.id, val)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "point_cloud" &&
                                                     modelData.colorMode === "colormap"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_channel")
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
                                            visible: (modelData.kind === "point_cloud" &&
                                                      modelData.colorMode === "colormap") ||
                                                     (modelData.kind === "occupancy_map_3d" &&
                                                      (modelData.colorMode === "height" ||
                                                       modelData.colorMode === "value"))
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_colormap")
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
                                                currentSwatchGradient: mainWindow.resolveColormapGradient(modelData.colormap)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("pccmap_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "pccmap_" + rid,
                                                        pcColormapDrop,
                                                        mainWindow.buildColormapCheckItems(modelData.colormap),
                                                        function(val) { AppViewModel.setRendererColormap(rid, val) },
                                                        false,
                                                        pcColormapDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: (modelData.kind === "point_cloud" &&
                                                      modelData.colorMode === "colormap") ||
                                                     (modelData.kind === "occupancy_map_3d" &&
                                                      (modelData.colorMode === "height" ||
                                                       modelData.colorMode === "value"))
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_min")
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
                                            visible: (modelData.kind === "point_cloud" &&
                                                      modelData.colorMode === "colormap") ||
                                                     (modelData.kind === "occupancy_map_3d" &&
                                                      (modelData.colorMode === "height" ||
                                                       modelData.colorMode === "value"))
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_max")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_style")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.pose_style_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 4
                                                currentValue: modelData.poseStyle
                                                options: [
                                                    { value: "arrow", label: I18n.tr("displays.opt_arrow") },
                                                    { value: "ray", label: I18n.tr("displays.opt_ray") },
                                                    { value: "robot", label: I18n.tr("displays.opt_robot") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererPoseStyle(modelData.id, val)
                                                }
                                            }
                                        }

                                        // ---------- Pose2D / Pose3D 机器人主体参数（2D：颜色/半径；3D：颜色/半径/高度） ----------
                                        Item {
                                            visible: (modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                     modelData.poseStyle === "robot"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_robot_color")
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
                                                displayTextOverride: I18n.colorLabel(modelData.robotColor)
                                                currentSwatchColor: mainWindow.resolvePresetSwatchColor(modelData.robotColor)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("rcolor_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "rcolor_" + rid,
                                                        robotColorDrop,
                                                        mainWindow.buildColorCheckItems(modelData.robotColor),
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_robot_radius")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_robot_height")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_color_mode")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.ml_color_mode_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 4
                                                currentValue: modelData.colorMode
                                                options: [
                                                    { value: "per_layer", label: I18n.tr("displays.opt_per_layer") },
                                                    { value: "uniform", label: I18n.tr("displays.opt_uniform") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererColorMode(modelData.id, val)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "multi_laser"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_layer_step")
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

                                        // ---------- Path 逐轨迹着色模式（per_path / uniform） ----------
                                        Item {
                                            visible: modelData.kind === "path"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_color_mode")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.path_color_mode_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 4
                                                currentValue: modelData.colorMode
                                                options: [
                                                    { value: "per_path", label: I18n.tr("displays.opt_per_path") },
                                                    { value: "uniform", label: I18n.tr("displays.opt_uniform") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererColorMode(modelData.id, val)
                                                }
                                            }
                                        }

                                        // ---------- MarkerArray 逐图元/统一着色模式（auto / uniform） ----------
                                        Item {
                                            visible: modelData.kind === "marker_array"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_color_mode")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.marker_color_mode_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 4
                                                currentValue: modelData.colorMode
                                                options: [
                                                    { value: "auto", label: I18n.tr("displays.opt_auto") },
                                                    { value: "uniform", label: I18n.tr("displays.opt_uniform") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererColorMode(modelData.id, val)
                                                }
                                            }
                                        }

                                        // ---------- OccupancyMap3D 着色模式（auto / solid / height / value） ----------
                                        Item {
                                            visible: modelData.kind === "occupancy_map_3d"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_color_mode")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.occ_color_mode_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 3
                                                currentValue: modelData.colorMode
                                                options: [
                                                    { value: "auto", label: I18n.tr("displays.opt_auto") },
                                                    { value: "solid", label: I18n.tr("displays.opt_solid") },
                                                    { value: "height", label: I18n.tr("displays.opt_height") },
                                                    { value: "value", label: I18n.tr("displays.opt_value") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererColorMode(modelData.id, val)
                                                }
                                            }
                                        }

                                        // ---------- 通用颜色下拉（Grid / Axes(solid) / PointCloud(solid) / MultiLaser(uniform) / Pose / Path / MarkerArray / OccupancyMap3D(solid|auto)） ----------
                                        Item {
                                            visible: modelData.kind === "grid" ||
                                                     (modelData.kind === "axes" && modelData.axesStyle === "solid") ||
                                                     (modelData.kind === "point_cloud" && modelData.colorMode === "solid") ||
                                                     (modelData.kind === "multi_laser" && modelData.colorMode === "uniform") ||
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d" ||
                                                     modelData.kind === "path" ||
                                                     modelData.kind === "marker_array" ||
                                                     modelData.kind === "static_stl" ||
                                                     (modelData.kind === "occupancy_map_3d" &&
                                                      (modelData.colorMode === "solid" ||
                                                       modelData.colorMode === "auto"))
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: (modelData.kind === "axes")
                                                          ? I18n.tr("displays.prop_solid_color")
                                                          : (((modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                              modelData.poseStyle === "robot")
                                                                 ? I18n.tr("displays.prop_arrow_color")
                                                                 : I18n.tr("displays.prop_color"))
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
                                                displayTextOverride: I18n.colorLabel(modelData.colorName)
                                                currentSwatchColor: mainWindow.resolvePresetSwatchColor(modelData.colorName)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("color_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "color_" + rid,
                                                        colorDrop,
                                                        mainWindow.buildColorCheckItems(modelData.colorName),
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_top_color")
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
                                                displayTextOverride: I18n.colorLabel(modelData.topColor)
                                                currentSwatchColor: mainWindow.resolvePresetSwatchColor(modelData.topColor)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("tof_top_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "tof_top_" + rid,
                                                        tofTopColorDrop,
                                                        mainWindow.buildColorCheckItems(modelData.topColor),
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_rear_color")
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
                                                displayTextOverride: I18n.colorLabel(modelData.rearColor)
                                                currentSwatchColor: mainWindow.resolvePresetSwatchColor(modelData.rearColor)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("tof_rear_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "tof_rear_" + rid,
                                                        tofRearColorDrop,
                                                        mainWindow.buildColorCheckItems(modelData.rearColor),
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_bottom_color")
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
                                                displayTextOverride: I18n.colorLabel(modelData.bottomColor)
                                                currentSwatchColor: mainWindow.resolvePresetSwatchColor(modelData.bottomColor)
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("tof_bottom_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    mainWindow.openPopup(
                                                        "tof_bottom_" + rid,
                                                        tofBottomColorDrop,
                                                        mainWindow.buildColorCheckItems(modelData.bottomColor),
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_point_size")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.point_size_label")
                                                }
                                            }

                                            AppTextField {
                                                objectName: "rendererPointSizeField_" + modelData.id
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: mainWindow.fmtNum(modelData.pointSize)
                                                onEditingCommitted: function(val) {
                                                    const num = parseFloat(val.trim())
                                                    if (!isNaN(num) && isFinite(num)) {
                                                        AppViewModel.setRendererPointSize(modelData.id, num)
                                                    }
                                                }
                                            }
                                        }

                                        // ---------- Axes / Pose 几何尺寸参数（Length / Line Radius / Head Ratio / Head Radius / Circle or Sphere Radius） ----------
                                        Item {
                                            visible: modelData.kind === "axes" ||
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_length")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_line_radius")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_head_ratio")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.head_ratio_label")
                                                }
                                            }

                                            AppSliderInput {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                value: modelData.headRatio
                                                minValue: 0.0
                                                maxValue: 1.0
                                                step: 0.01
                                                decimals: 2
                                                onValueCommitted: function(val) {
                                                    AppViewModel.setRendererHeadRatio(modelData.id, val)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: (modelData.kind === "axes" && modelData.shapeStyle === "arrow") ||
                                                     ((modelData.kind === "pose_2d" || modelData.kind === "pose_3d") &&
                                                      (modelData.poseStyle === "arrow" || modelData.poseStyle === "robot"))
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_head_radius")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: (modelData.kind === "pose_2d")
                                                          ? I18n.tr("displays.prop_circle_radius")
                                                          : I18n.tr("displays.prop_sphere_radius")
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

                                        // ---------- MarkerArray / OccupancyMap3D / StaticStl 渲染方式（fill / wireframe）、透明度 Alpha 与体素/模型缩放 ----------
                                        Item {
                                            visible: modelData.kind === "marker_array" ||
                                                     modelData.kind === "occupancy_map_3d" ||
                                                     modelData.kind === "static_stl"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_render_mode")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.marker_render_mode_label")
                                                }
                                            }

                                            AppRadioGroup {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                equalWidth: true
                                                spacing: 3
                                                fontSize: Theme.fontSizeXs
                                                horizontalPadding: 4
                                                currentValue: modelData.renderMode
                                                options: [
                                                    { value: "fill", label: I18n.tr("displays.opt_fill") },
                                                    { value: "wireframe", label: I18n.tr("displays.opt_wireframe") }
                                                ]
                                                onSelected: function(val) {
                                                    AppViewModel.setRendererRenderMode(modelData.id, val)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "marker_array" ||
                                                     modelData.kind === "occupancy_map_3d" ||
                                                     modelData.kind === "static_stl"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_alpha")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.marker_alpha_label")
                                                }
                                            }

                                            AppSliderInput {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                value: modelData.alpha
                                                minValue: 0.05
                                                maxValue: 1.0
                                                step: 0.01
                                                decimals: 2
                                                onValueCommitted: function(val) {
                                                    AppViewModel.setRendererAlpha(modelData.id, val)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "occupancy_map_3d"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_voxel_scale")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.occ_voxel_scale_label")
                                                }
                                            }

                                            AppSliderInput {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                value: modelData.voxelScale
                                                minValue: 0.1
                                                maxValue: 1.0
                                                step: 0.05
                                                decimals: 2
                                                onValueCommitted: function(val) {
                                                    AppViewModel.setRendererVoxelScale(modelData.id, val)
                                                }
                                            }
                                        }

                                        // ---------- Static STL 模型路径与缩放 ----------
                                        Item {
                                            visible: modelData.kind === "static_stl"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: "Model"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppDropdown {
                                                id: stlModelDrop
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                currentValue: modelData.modelPath || "assets/models/world_stairs.stl"
                                                externalPopup: true
                                                expanded: mainWindow.isPopupActive("stl_" + modelData.id)
                                                onToggleRequested: {
                                                    const rid = modelData.id
                                                    const cur = modelData.modelPath || "assets/models/world_stairs.stl"
                                                    mainWindow.openPopup(
                                                        "stl_" + rid,
                                                        stlModelDrop,
                                                        [
                                                            { id: "assets/models/world_stairs.stl", label: "world_stairs.stl", checked: cur === "assets/models/world_stairs.stl" },
                                                            { id: "assets/models/staircase.stl", label: "staircase.stl", checked: cur === "assets/models/staircase.stl" },
                                                            { id: "assets/models/walls.stl", label: "walls.stl", checked: cur === "assets/models/walls.stl" },
                                                            { id: "assets/models/plane.stl", label: "plane.stl", checked: cur === "assets/models/plane.stl" }
                                                        ],
                                                        function(val) { AppViewModel.setRendererModelPath(rid, val) },
                                                        false,
                                                        stlModelDrop.width
                                                    )
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "static_stl"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: "STL Path"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppTextField {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                fontSize: Theme.fontSizeXs
                                                text: modelData.modelPath || ""
                                                onEditingCommitted: function(val) {
                                                    AppViewModel.setRendererModelPath(modelData.id, val)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "static_stl"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: "Scale"
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary
                                            }

                                            AppSliderInput {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                value: modelData.scale || 1.0
                                                minValue: 0.01
                                                maxValue: 10.0
                                                step: 0.05
                                                decimals: 2
                                                onValueCommitted: function(val) {
                                                    AppViewModel.setRendererScale(modelData.id, val)
                                                }
                                            }
                                        }

                                        // ---------- Path / MarkerArray 线宽（米） ----------
                                        Item {
                                            visible: modelData.kind === "path" ||
                                                     modelData.kind === "marker_array"
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_line_width")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_orientation")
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
                                                label: modelData.showOrientation ? I18n.tr("common.on") : I18n.tr("common.off")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_arrow_length")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_line_radius")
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
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_head_ratio")
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeXs
                                                color: Theme.textSecondary

                                                AppTooltipArea {
                                                    tooltipText: TooltipBus.text("layers.head_ratio_label")
                                                }
                                            }

                                            AppSliderInput {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width - parent.parent.labelColWidth
                                                value: modelData.arrowHeadRatio
                                                minValue: 0.0
                                                maxValue: 1.0
                                                step: 0.01
                                                decimals: 2
                                                onValueCommitted: function(val) {
                                                    AppViewModel.setRendererArrowHeadRatio(modelData.id, val)
                                                }
                                            }
                                        }

                                        Item {
                                            visible: modelData.kind === "path" && modelData.showOrientation
                                            width: parent.propRowWidth
                                            height: parent.propRowHeight

                                            Text {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: Math.max(0, parent.parent.labelColWidth - Theme.spacingXs - 4)
                                                elide: Text.ElideRight
                                                text: I18n.tr("displays.prop_head_radius")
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

                                // 卡片展开后：左侧属性标签与右侧控件之间的可拖拽分隔线
                                Item {
                                    id: cardLabelDivider
                                    objectName: "rendererCardLabelDivider"
                                    visible: Boolean(modelData.expanded)
                                    x: 1 + Theme.spacingSm + cardPropsColumn.labelColWidth - Math.max(3, Math.floor(Theme.spacingXs / 2) + 2)
                                    y: 1 + headerBar.height
                                    width: 1
                                    height: Math.max(0, rendererCard.height - headerBar.height - 2)
                                    z: 10

                                    Rectangle {
                                        objectName: "rendererCardLabelDividerHighlight"
                                        anchors.top: parent.top
                                        anchors.bottom: parent.bottom
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        width: (cardLabelDividerMouse.containsMouse || cardLabelDividerMouse.pressed) ? 3 : 1
                                        color: (cardLabelDividerMouse.containsMouse || cardLabelDividerMouse.pressed)
                                                   ? Theme.borderAccent
                                                   : "transparent"
                                    }

                                    MouseArea {
                                        id: cardLabelDividerMouse
                                        objectName: "rendererCardLabelDividerMouse"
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
                                            TooltipBus.hideAll()
                                            pressLocalX = mapToItem(rendererCard, mouse.x, 0).x
                                            startLabelWidth = cardPropsColumn.labelColWidth
                                        }

                                        onPositionChanged: function(mouse) {
                                            if (!pressed) {
                                                return
                                            }
                                            const curX = mapToItem(rendererCard, mouse.x, 0).x
                                            const nextWidth = Math.round(startLabelWidth + (curX - pressLocalX))
                                            mainWindow.rendererCardLabelWidth = Math.max(
                                                cardPropsColumn.minLabelColWidth,
                                                Math.min(cardPropsColumn.maxLabelColWidth, nextWidth)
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

            // 左侧边栏相邻圆角面板之间的可拖拽调高分隔线（常态隐藏，悬停/拖拽时显示 3px 蓝色高亮 + 8px 拖拽热区）
            Item {
                id: selectionTopDivider
                objectName: "leftDockSplitter"
                visible: leftPanel.isDockedVisible && selectionPanel.isDockedVisible
                x: 0
                y: leftDockArea.dividerY
                width: leftDockArea.width
                height: 1
                z: 30

                Rectangle {
                    objectName: "leftDockSplitterHighlight"
                    visible: leftDockResizeMouse.containsMouse || leftDockResizeMouse.pressed
                    anchors.left: parent.left
                    anchors.leftMargin: leftDockArea.cardGap
                    anchors.right: parent.right
                    anchors.rightMargin: leftDockArea.cardGap
                    anchors.verticalCenter: parent.verticalCenter
                    height: 3
                    radius: 1
                    color: Theme.borderAccent
                }

                MouseArea {
                    id: leftDockResizeMouse
                    objectName: "leftDockSplitterMouse"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    height: Math.max(8, leftDockArea.cardGap + 4)
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SplitVCursor

                    property real pressGlobalY: 0
                    property int startDividerY: 0
                    property var startKeys: []

                    onContainsMouseChanged: TooltipBus.setStatusHint(selectionTopDivider, containsMouse, TooltipBus.text("status.panel_resize"))

                    onPressed: function(mouse) {
                        TooltipBus.hideAll()
                        pressGlobalY = mapToItem(leftDockArea, 0, mouse.y).y
                        startDividerY = leftDockArea.dividerY
                        startKeys = leftDockArea.dockedPanelKeys()
                    }

                    onPositionChanged: function(mouse) {
                        if (!pressed || leftDockArea.height <= 2 || startKeys.length < 2) {
                            return
                        }
                        const curY = mapToItem(leftDockArea, 0, mouse.y).y
                        const effectiveMin = Math.min(leftDockArea.minPaneHeight, Math.floor((leftDockArea.height - 1) * 0.5))
                        const nextY = Math.max(
                            effectiveMin,
                            Math.min(leftDockArea.height - effectiveMin - 1, Math.round(startDividerY + (curY - pressGlobalY)))
                        )
                        const topRatio = Math.max(0.01, Math.min(0.99, nextY / leftDockArea.height))
                        const botRatio = Math.max(0.01, 1.0 - topRatio)
                        let nextWeights = mainWindow.cloneMap(leftDockArea.panelWeights)
                        nextWeights[startKeys[0]] = topRatio
                        nextWeights[startKeys[1]] = botRatio
                        leftDockArea.panelWeights = nextWeights
                        leftDockArea.splitRevision++
                    }

                    onReleased: {
                        if (!mainWindow.syncingWorkspaceLayout && !mainWindow.shuttingDown) {
                            AppViewModel.setSidebarLayout("left", leftDockArea.panelOrder, leftDockArea.panelWeights)
                        }
                    }
                }
            }

            // 左侧可停靠/可弹出 Selection 面板（默认停靠在 Displays 旁边）
            SelectionPanelView {
                id: selectionPanel
                panelVisible: AppViewModel.selectionPanelVisible
                x: leftDockArea.cardGap
                y: selectionPanel.isDockedVisible
                       ? leftDockArea.cardY(leftDockArea.selectionSlot, leftDockArea.dockedCount)
                       : 0
                width: Math.max(0, leftDockArea.width - leftDockArea.cardGap * 2)
                height: selectionPanel.isDockedVisible
                            ? leftDockArea.cardHeight(leftDockArea.selectionSlot, leftDockArea.dockedCount)
                            : 0
                defaultDetachedWidth: Math.max(300, mainWindow.leftPanelWidth)
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                popupController: mainWindow
                reorderable: true
                canMoveUp: selectionPanel.isDockedVisible && leftDockArea.selectionSlot > 0
                canMoveDown: selectionPanel.isDockedVisible && leftDockArea.selectionSlot >= 0 &&
                             (leftDockArea.selectionSlot + 1) < leftDockArea.dockedCount
                onMoveUpRequested: mainWindow.movePanelInSidebar("left", leftDockArea, "selection", -1)
                onMoveDownRequested: mainWindow.movePanelInSidebar("left", leftDockArea, "selection", 1)
                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (selectionPanel.detached) {
                        mainWindow.selectionPosition = "float"
                        mainWindow.commitPanelDockMode("selection", "float")
                    }
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.selectionPosition = "dock"
                    mainWindow.commitPanelDockMode("selection", "dock")
                    mainWindow.customMenuRevision++
                }
                onPanelVisibleChanged: {
                    if (!selectionPanel.panelVisible) {
                        mainWindow.selectionPosition = "dock"
                    }
                    mainWindow.syncOpenDetachedWindowsModel()
                }
                onCloseRequested: {
                    mainWindow.selectionPosition = "dock"
                    AppViewModel.setSelectionPanelVisible(false)
                }
            }
        }

        // 左侧边栏可拖拽调宽分隔线（常态隐藏，悬停/拖拽时居中显示在侧边栏与视口之间的缝隙上 + 8px 拖拽热区）
        Item {
            id: leftDivider
            objectName: "leftSidebarSplitter"
            visible: leftDockArea.visible
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: leftDockArea.right
            anchors.leftMargin: -Math.ceil(leftDockArea.cardGap * 0.5)
            width: 0
            z: 30

            Rectangle {
                objectName: "leftSidebarSplitterHighlight"
                visible: leftResizeMouse.containsMouse || leftResizeMouse.pressed
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                width: 3
                radius: 1
                color: Theme.borderAccent
            }

            MouseArea {
                id: leftResizeMouse
                objectName: "leftSidebarSplitterMouse"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.max(8, leftDockArea.cardGap + 4)
                acceptedButtons: Qt.LeftButton
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SplitHCursor

                property real pressGlobalX: 0
                property int startWidth: 272

                onContainsMouseChanged: TooltipBus.setStatusHint(leftDivider, containsMouse, TooltipBus.text("status.panel_resize"))

                onPressed: function(mouse) {
                    TooltipBus.hideAll()
                    pressGlobalX = mapToItem(workspaceArea, mouse.x, 0).x
                    startWidth = mainWindow.leftPanelWidth
                }

                onPositionChanged: function(mouse) {
                    if (!pressed) {
                        return
                    }
                    const curX = mapToItem(workspaceArea, mouse.x, 0).x
                    const nextW = Math.round(startWidth + (curX - pressGlobalX))
                    mainWindow.leftPanelWidth = Math.max(
                        Theme.minLeftPanelWidth,
                        Math.min(Math.max(Theme.minLeftPanelWidth, Theme.dp(480)), nextW)
                    )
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
            anchors.left: leftDockArea.visible ? leftDockArea.right : parent.left
            anchors.right: rightDockArea.visible ? rightDockArea.left : parent.right
            clip: true

            Rectangle {
                anchors.fill: parent
                color: Theme.bgBase
            }

            GlViewport {
                id: glViewport
                objectName: "glViewport"
                // 反向抵消外层 canvasScale，使 OpenGL FBO 始终按屏幕原生分辨率 1:1 渲染（避免放大发糊）
                x: leftDockArea.visible ? 0 : Theme.spacingXs
                y: 0
                width: Math.max(0, parent.width - (leftDockArea.visible ? 0 : Theme.spacingXs) - (rightDockArea.visible ? 0 : Theme.spacingXs)) * Theme.canvasScale
                height: parent.height * Theme.canvasScale
                scale: 1.0 / Theme.canvasScale
                transformOrigin: Item.TopLeft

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
                         boxRect.width > 1 &&
                         boxRect.height > 1
                z: 10

                readonly property rect boxRect: Qt.rect(
                    glViewport.selectionRect.x / Theme.canvasScale,
                    glViewport.selectionRect.y / Theme.canvasScale,
                    glViewport.selectionRect.width / Theme.canvasScale,
                    glViewport.selectionRect.height / Theme.canvasScale
                )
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
                font.pixelSize: Theme.monoFontSizeLg
                font.weight: Font.Bold
                color: Theme.isLight ? "#0E8F4B" : "#39E58C"
            }

            // 右上角：透视 / 俯视正交 / 侧视正交三个等宽视角浏览按钮贴右边纵向排列（AppRadioGroup vertical）
            AppRadioGroup {
                id: viewButtonsColumn
                objectName: "viewButtonsColumn"
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: Theme.spacingSm
                orientation: "vertical"
                itemWidth: 56
                horizontalPadding: 6
                currentValue: AppViewModel.cameraViewMode
                options: [
                    {
                        value: "perspective",
                        label: I18n.tr("viewport.persp"),
                        objectName: "perspViewButton",
                        tooltip: TooltipBus.text("viewport.persp_view_button"),
                        statusHint: TooltipBus.text("status.persp_view_button")
                    },
                    {
                        value: "top_ortho",
                        label: I18n.tr("viewport.top"),
                        objectName: "topViewButton",
                        tooltip: TooltipBus.text("viewport.top_view_button"),
                        statusHint: TooltipBus.text("status.top_view_button")
                    },
                    {
                        value: "side_ortho",
                        label: I18n.tr("viewport.side"),
                        objectName: "sideViewButton",
                        tooltip: TooltipBus.text("viewport.side_view_button"),
                        statusHint: TooltipBus.text("status.side_view_button")
                    }
                ]
                onSelected: function(val) { AppViewModel.setCameraViewMode(val) }
            }

            // 右下角：Play / Select 两个视口模式按钮纵向排列（AppRadioGroup vertical，默认 Play 模式）
            // - 点击 Select：进入选择模式（若正在播放则自动暂停，若 Selection Panel 未打开则自动打开）；
            // - 点击 Play：回到播放模式（保持暂停状态与 Selection Panel 显隐现状不变，仅关闭视口选择）。
            AppRadioGroup {
                id: viewportModeColumn
                objectName: "viewportModeColumn"
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                anchors.margins: Theme.spacingSm
                orientation: "vertical"
                itemWidth: 56
                horizontalPadding: 6
                currentValue: AppViewModel.selectionToolActive ? "select" : "play"
                options: [
                    {
                        value: "play",
                        label: I18n.tr("viewport.play"),
                        objectName: "viewportPlayButton",
                        tooltip: TooltipBus.text("viewport.play_mode_button"),
                        statusHint: TooltipBus.text("status.viewport_play_mode")
                    },
                    {
                        value: "select",
                        label: I18n.tr("viewport.select"),
                        objectName: "viewportSelectButton",
                        tooltip: TooltipBus.text("viewport.select_tool_button"),
                        statusHint: TooltipBus.text("status.viewport_select_tool")
                    }
                ]
                onSelected: function(val) { AppViewModel.setSelectionToolActive(val === "select") }
            }

            // 左下角：仅当偏离已保存视角时显示 Reset View（使用 undo.png 图标）
            AppButton {
                id: resetViewButton
                objectName: "resetViewButton"
                visible: AppViewModel.isCameraModified
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.bottomMargin: Theme.spacingSm
                anchors.leftMargin: Theme.spacingSm
                iconSource: ":/ui_icons/undo.png"
                iconSize: 15
                tooltipText: TooltipBus.text("viewport.reset_view_button")
                statusHint: TooltipBus.text("status.reset_view_button")
                onClicked: AppViewModel.resetCamera()
            }
            // 遮罩 OpenGL 矩形视口四角超出圆角矩形之外的像素，避免出现亮色小角落残留
            Repeater {
                model: 4

                Canvas {
                    id: cornerMaskCanvas
                    required property int index
                    readonly property int r: Theme.dp(6)
                    readonly property color maskColor: Theme.bgBase
                    width: r
                    height: r
                    z: 19
                    anchors.top: (index === 0 || index === 1) ? viewportBorder.top : undefined
                    anchors.bottom: (index === 2 || index === 3) ? viewportBorder.bottom : undefined
                    anchors.left: (index === 0 || index === 2) ? viewportBorder.left : undefined
                    anchors.right: (index === 1 || index === 3) ? viewportBorder.right : undefined
                    onMaskColorChanged: requestPaint()
                    onRChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = String(maskColor)
                        ctx.fillRect(0, 0, width, height)
                        ctx.globalCompositeOperation = "destination-out"
                        ctx.beginPath()
                        const cx = (index === 0 || index === 2) ? r : 0
                        const cy = (index === 0 || index === 1) ? r : 0
                        ctx.arc(cx, cy, r, 0, Math.PI * 2, false)
                        ctx.fill()
                    }
                }
            }

            // 渲染视口圆角矩形边框（上下左右 1px 轮廓线）
            Rectangle {
                id: viewportBorder
                objectName: "viewportBorder"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.leftMargin: leftDockArea.visible ? 0 : Theme.spacingXs
                anchors.right: parent.right
                anchors.rightMargin: rightDockArea.visible ? 0 : Theme.spacingXs
                z: 20
                color: "transparent"
                radius: Theme.dp(6)
                border.width: 1
                border.color: Theme.borderSubtle
            }
        }

        // 右侧停靠栏可拖拽调宽分隔线（常态隐藏，悬停/拖拽时居中显示在视口与侧边栏之间的缝隙上 + 8px 拖拽热区）
        Item {
            id: rightDivider
            objectName: "rightSidebarSplitter"
            visible: rightDockArea.visible
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: rightDockArea.left
            anchors.rightMargin: -Math.ceil(rightDockArea.cardGap * 0.5)
            width: 0
            z: 30

            Rectangle {
                objectName: "rightSidebarSplitterHighlight"
                visible: rightResizeMouse.containsMouse || rightResizeMouse.pressed
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                width: 3
                radius: 1
                color: Theme.borderAccent
            }

            MouseArea {
                id: rightResizeMouse
                objectName: "rightSidebarSplitterMouse"
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.max(8, rightDockArea.cardGap + 4)
                acceptedButtons: Qt.LeftButton
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SplitHCursor

                property real pressGlobalX: 0
                property int startWidth: 360

                onContainsMouseChanged: TooltipBus.setStatusHint(rightDivider, containsMouse, TooltipBus.text("status.panel_resize"))

                onPressed: function(mouse) {
                    TooltipBus.hideAll()
                    pressGlobalX = mapToItem(workspaceArea, mouse.x, 0).x
                    startWidth = mainWindow.rightPanelWidth
                }

                onPositionChanged: function(mouse) {
                    if (!pressed) {
                        return
                    }
                    const curX = mapToItem(workspaceArea, mouse.x, 0).x
                    const nextW = Math.round(startWidth - (curX - pressGlobalX))
                    mainWindow.rightPanelWidth = Math.max(
                        Theme.minRightPanelWidth,
                        Math.min(Math.max(Theme.minRightPanelWidth, Theme.dp(640)), nextW)
                    )
                }

                onReleased: {
                    AppViewModel.setPanelWidths(mainWindow.leftPanelWidth, mainWindow.rightPanelWidth)
                }
            }
        }

        // 右侧多停靠容器（Details / Images / 任意多个 Logs / Debug 均支持按工作区记忆的顺序与高度比例停靠或弹出）
        Item {
            id: rightDockArea
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            width: Math.max(Theme.minRightPanelWidth, mainWindow.rightPanelWidth)

            property int dockedLogsCount: 0
            property var dockedSlotMap: ({})
            property var dockedKeyList: []
            property var panelOrder: ["details", "images", "logs", "debug"]
            property var panelWeights: ({})
            property int splitRevision: 0
            property bool anySplitterPressed: false
            readonly property int minPaneHeight: 72
            readonly property int cardGap: Theme.spacingXs
            readonly property int detailsSlot: dockedSlotMap["details"] !== undefined ? dockedSlotMap["details"] : 0
            readonly property int imagesSlot: dockedSlotMap["images"] !== undefined ? dockedSlotMap["images"] : 0
            readonly property int logsSlot: dockedSlotMap["logs"] !== undefined ? dockedSlotMap["logs"] : 0
            readonly property int debugSlot: dockedSlotMap["debug"] !== undefined ? dockedSlotMap["debug"] : 0
            readonly property int totalDockedCount: dockedKeyList.length
            visible: totalDockedCount > 0

            function isPanelKeyDockedVisible(key) {
                if (key === "details") {
                    return detailsPanel.isDockedVisible
                }
                if (key === "images") {
                    return imagesPanel.isDockedVisible
                }
                if (key === "logs") {
                    return logsPanel.isDockedVisible
                }
                if (key === "debug") {
                    return probeDrawer.isDockedVisible
                }
                return false
            }

            function refreshDockedLayout() {
                let keys = []
                const order = panelOrder || []
                for (let i = 0; i < order.length; ++i) {
                    const k = order[i]
                    if (isPanelKeyDockedVisible(k) && keys.indexOf(k) < 0) {
                        keys.push(k)
                    }
                }
                if (detailsPanel.isDockedVisible && keys.indexOf("details") < 0) {
                    keys.push("details")
                }
                if (imagesPanel.isDockedVisible && keys.indexOf("images") < 0) {
                    keys.push("images")
                }
                const logCount = logsPanel.isDockedVisible ? 1 : 0
                if (logsPanel.isDockedVisible && keys.indexOf("logs") < 0) {
                    keys.push("logs")
                }
                if (probeDrawer.isDockedVisible && keys.indexOf("debug") < 0) {
                    keys.push("debug")
                }

                let slots = {}
                for (let i = 0; i < keys.length; ++i) {
                    slots[keys[i]] = i
                }
                dockedKeyList = keys
                dockedSlotMap = slots
                if (dockedLogsCount !== logCount) {
                    dockedLogsCount = logCount
                }
                splitRevision++
            }

            function dockedPanelKeys() {
                return dockedKeyList
            }

            function slotForKey(key) {
                return dockedSlotMap[key] !== undefined ? dockedSlotMap[key] : 0
            }

            function computeSlotBounds(total) {
                void splitRevision
                void panelWeights
                void dockedSlotMap
                const h = Math.max(0, rightDockArea.height)
                if (total <= 0) {
                    return [0]
                }
                if (total === 1 || h <= 0) {
                    let simple = [0]
                    for (let s = 1; s <= total; ++s) {
                        simple.push(h)
                    }
                    return simple
                }

                const keys = dockedPanelKeys()
                let weights = []
                let sumW = 0
                for (let i = 0; i < total; ++i) {
                    const k = i < keys.length ? keys[i] : ("slot_" + i)
                    const raw = panelWeights[k]
                    const w = (raw !== undefined && raw > 0) ? raw : 1.0
                    weights.push(w)
                    sumW += w
                }
                if (sumW <= 0) {
                    sumW = total
                }

                const effectiveMin = Math.min(minPaneHeight, Math.floor(h / total))
                let heights = []
                for (let i = 0; i < total; ++i) {
                    heights.push(h * (weights[i] / sumW))
                }

                // 保证每个停靠面板不小于最小高度且总和严格等于容器高度
                for (let pass = 0; pass < total; ++pass) {
                    let deficit = 0
                    let flexTotal = 0
                    for (let i = 0; i < total; ++i) {
                        if (heights[i] < effectiveMin) {
                            deficit += (effectiveMin - heights[i])
                            heights[i] = effectiveMin
                        } else {
                            flexTotal += (heights[i] - effectiveMin)
                        }
                    }
                    if (deficit <= 0.001 || flexTotal <= 0.001) {
                        break
                    }
                    const shrink = Math.min(1.0, deficit / flexTotal)
                    for (let i = 0; i < total; ++i) {
                        if (heights[i] > effectiveMin) {
                            heights[i] -= (heights[i] - effectiveMin) * shrink
                        }
                    }
                }

                let bounds = [0]
                let acc = 0
                for (let i = 0; i < total - 1; ++i) {
                    acc += heights[i]
                    bounds.push(Math.round(acc))
                }
                bounds.push(h)
                return bounds
            }

            function slotY(slot, total) {
                void splitRevision
                if (total <= 1 || slot <= 0) {
                    return 0
                }
                const bounds = computeSlotBounds(total)
                const idx = Math.max(0, Math.min(bounds.length - 1, slot))
                return bounds[idx]
            }

            function slotHeight(slot, total) {
                void splitRevision
                if (total <= 1) {
                    return rightDockArea.height
                }
                const bounds = computeSlotBounds(total)
                if (slot < 0 || slot + 1 >= bounds.length) {
                    return 0
                }
                return Math.max(0, bounds[slot + 1] - bounds[slot])
            }

            function cardY(slot, total) {
                if (total <= 0) {
                    return 0
                }
                const topPad = (slot === 0) ? 0 : Math.ceil(cardGap * 0.5)
                return slotY(slot, total) + topPad
            }

            function cardHeight(slot, total) {
                if (total <= 0) {
                    return 0
                }
                const topPad = (slot === 0) ? 0 : Math.ceil(cardGap * 0.5)
                const botPad = (slot + 1 >= total) ? 0 : Math.floor(cardGap * 0.5)
                return Math.max(0, slotHeight(slot, total) - topPad - botPad)
            }

            Component.onCompleted: refreshDockedLayout()

            Rectangle {
                anchors.fill: parent
                color: Theme.bgBase
            }

            // 右侧 Details 键值文本面板（默认停靠右侧边栏）
            DetailsPanelView {
                id: detailsPanel
                panelVisible: AppViewModel.detailsPanelVisible
                showTopDivider: false
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                defaultDetachedWidth: Math.max(360, mainWindow.rightPanelWidth)
                popupController: mainWindow
                reorderable: true
                canMoveUp: detailsPanel.isDockedVisible && rightDockArea.detailsSlot > 0
                canMoveDown: detailsPanel.isDockedVisible && (rightDockArea.detailsSlot + 1) < rightDockArea.totalDockedCount
                onMoveUpRequested: mainWindow.movePanelInSidebar("right", rightDockArea, "details", -1)
                onMoveDownRequested: mainWindow.movePanelInSidebar("right", rightDockArea, "details", 1)

                x: rightDockArea.cardGap
                width: Math.max(0, rightDockArea.width - rightDockArea.cardGap * 2)
                y: isDockedVisible ? rightDockArea.cardY(rightDockArea.detailsSlot, rightDockArea.totalDockedCount) : 0
                height: isDockedVisible ? rightDockArea.cardHeight(rightDockArea.detailsSlot, rightDockArea.totalDockedCount) : 0

                onIsDockedVisibleChanged: rightDockArea.refreshDockedLayout()
                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (detailsPanel.detached) {
                        mainWindow.detailsPosition = "float"
                        mainWindow.commitPanelDockMode("details", "float")
                    }
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.detailsPosition = "dock"
                    mainWindow.commitPanelDockMode("details", "dock")
                    rightDockArea.refreshDockedLayout()
                    mainWindow.customMenuRevision++
                }
                onPanelVisibleChanged: {
                    if (!detailsPanel.panelVisible) {
                        mainWindow.detailsPosition = "dock"
                    }
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onCloseRequested: {
                    mainWindow.detailsPosition = "dock"
                    AppViewModel.closeDetailsPanel()
                }
            }

            // 右侧 Images 键值图片面板（默认停靠右侧边栏）
            ImagesPanelView {
                id: imagesPanel
                panelVisible: AppViewModel.imagesPanelVisible
                showTopDivider: false
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                defaultDetachedWidth: Math.max(380, mainWindow.rightPanelWidth)
                popupController: mainWindow
                reorderable: true
                canMoveUp: imagesPanel.isDockedVisible && rightDockArea.imagesSlot > 0
                canMoveDown: imagesPanel.isDockedVisible && (rightDockArea.imagesSlot + 1) < rightDockArea.totalDockedCount
                onMoveUpRequested: mainWindow.movePanelInSidebar("right", rightDockArea, "images", -1)
                onMoveDownRequested: mainWindow.movePanelInSidebar("right", rightDockArea, "images", 1)

                x: rightDockArea.cardGap
                width: Math.max(0, rightDockArea.width - rightDockArea.cardGap * 2)
                y: isDockedVisible ? rightDockArea.cardY(rightDockArea.imagesSlot, rightDockArea.totalDockedCount) : 0
                height: isDockedVisible ? rightDockArea.cardHeight(rightDockArea.imagesSlot, rightDockArea.totalDockedCount) : 0

                onIsDockedVisibleChanged: rightDockArea.refreshDockedLayout()
                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (imagesPanel.detached) {
                        mainWindow.imagesPosition = "float"
                        mainWindow.commitPanelDockMode("images", "float")
                    }
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.imagesPosition = "dock"
                    mainWindow.commitPanelDockMode("images", "dock")
                    rightDockArea.refreshDockedLayout()
                    mainWindow.customMenuRevision++
                }
                onPanelVisibleChanged: {
                    if (!imagesPanel.panelVisible) {
                        mainWindow.imagesPosition = "dock"
                    }
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onCloseRequested: {
                    mainWindow.imagesPosition = "dock"
                    AppViewModel.closeImagesPanel()
                }
            }

            // 右侧统一单一 Logs 面板（默认停靠右侧边栏，通过顶部下拉框切换不同已勾选的 LogView 渲染器）
            LogPanelView {
                id: logsPanel
                panelVisible: AppViewModel.logPanelVisible
                showTopDivider: false
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                defaultDetachedWidth: Math.max(420, mainWindow.rightPanelWidth)
                popupController: mainWindow
                reorderable: true
                canMoveUp: logsPanel.isDockedVisible && rightDockArea.logsSlot > 0
                canMoveDown: logsPanel.isDockedVisible && (rightDockArea.logsSlot + 1) < rightDockArea.totalDockedCount
                onMoveUpRequested: mainWindow.movePanelInSidebar("right", rightDockArea, "logs", -1)
                onMoveDownRequested: mainWindow.movePanelInSidebar("right", rightDockArea, "logs", 1)

                x: rightDockArea.cardGap
                width: Math.max(0, rightDockArea.width - rightDockArea.cardGap * 2)
                y: isDockedVisible ? rightDockArea.cardY(rightDockArea.logsSlot, rightDockArea.totalDockedCount) : 0
                height: isDockedVisible ? rightDockArea.cardHeight(rightDockArea.logsSlot, rightDockArea.totalDockedCount) : 0

                onIsDockedVisibleChanged: {
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                }
                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (logsPanel.detached) {
                        mainWindow.logsPosition = "float"
                        mainWindow.commitPanelDockMode("logs", "float")
                    }
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.logsPosition = "dock"
                    mainWindow.commitPanelDockMode("logs", "dock")
                    rightDockArea.refreshDockedLayout()
                    mainWindow.customMenuRevision++
                }
                onPanelVisibleChanged: {
                    if (!logsPanel.panelVisible) {
                        mainWindow.logsPosition = "dock"
                    }
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onCloseRequested: {
                    mainWindow.logsPosition = "dock"
                    AppViewModel.closeLogPanel()
                }
            }

            AppPanel {
                id: probeDrawer
                objectName: "debugPanel"
                panelVisible: AppViewModel.debugPanelVisible
                x: rightDockArea.cardGap
                y: probeDrawer.isDockedVisible
                       ? rightDockArea.cardY(rightDockArea.debugSlot, rightDockArea.totalDockedCount)
                       : 0
                width: Math.max(0, rightDockArea.width - rightDockArea.cardGap * 2)
                height: probeDrawer.isDockedVisible
                            ? rightDockArea.cardHeight(rightDockArea.debugSlot, rightDockArea.totalDockedCount)
                            : 0
                title: I18n.tr("panel.debug")
                windowTitle: I18n.tr("panel.debug")
                detachedDefaultWidth: Math.max(420, mainWindow.rightPanelWidth)
                detachedDefaultHeight: 560
                uiDebugActive: mainWindow.uiDebugSecondaryActive
                uiDebugShowLabels: mainWindow.uiDebugShowLabels
                reorderable: true
                canMoveUp: probeDrawer.isDockedVisible && rightDockArea.debugSlot > 0
                canMoveDown: probeDrawer.isDockedVisible && (rightDockArea.debugSlot + 1) < rightDockArea.totalDockedCount
                onMoveUpRequested: mainWindow.movePanelInSidebar("right", rightDockArea, "debug", -1)
                onMoveDownRequested: mainWindow.movePanelInSidebar("right", rightDockArea, "debug", 1)
                onIsDockedVisibleChanged: rightDockArea.refreshDockedLayout()
                onDetachRequested: mainWindow.closePopup()
                onDetachedChanged: {
                    if (probeDrawer.detached) {
                        mainWindow.debugPosition = "float"
                        mainWindow.commitPanelDockMode("debug", "float")
                    }
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                    mainWindow.customMenuRevision++
                }
                onDocked: {
                    mainWindow.debugPosition = "dock"
                    mainWindow.commitPanelDockMode("debug", "dock")
                    rightDockArea.refreshDockedLayout()
                    mainWindow.customMenuRevision++
                }
                onPanelVisibleChanged: {
                    if (!probeDrawer.panelVisible) {
                        mainWindow.debugPosition = "dock"
                    }
                    rightDockArea.refreshDockedLayout()
                    mainWindow.logPanelLayoutRevision++
                    mainWindow.syncOpenDetachedWindowsModel()
                }
                onCloseRequested: {
                    mainWindow.debugPosition = "dock"
                    AppViewModel.setDebugPanelVisible(false)
                }

                Column {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingSm
                    spacing: Theme.spacingSm

                    // 调试信息标签页选择：下拉列表（复用全局 openPopup，兼容停靠与浮动窗口）
                    AppDropdown {
                        id: debugTabsHeader
                        objectName: "debugTabsDropdown"
                        readonly property var tabOptions: [
                            { id: "state",    label: "State",    tooltip: TooltipBus.text("debug.tab_state") },
                            { id: "snapshot", label: "Snapshot", tooltip: TooltipBus.text("debug.tab_snap") },
                            { id: "buffer",   label: "Buffer",   tooltip: TooltipBus.text("debug.tab_buf") },
                            { id: "memory",   label: "Memory",   tooltip: TooltipBus.text("debug.tab_mem") },
                            { id: "trace",    label: "Trace",    tooltip: TooltipBus.text("debug.tab_trace") },
                            { id: "api",      label: "API",      tooltip: TooltipBus.text("debug.tab_api") },
                            { id: "ui",       label: "UI",       tooltip: TooltipBus.text("debug.tab_ui") }
                        ]
                        function labelFor(val) {
                            for (let i = 0; i < tabOptions.length; ++i) {
                                if (tabOptions[i].id === val) {
                                    return tabOptions[i].label
                                }
                            }
                            return val
                        }
                        width: parent.width
                        currentValue: mainWindow.activeInspectorTab
                        displayTextOverride: labelFor(mainWindow.activeInspectorTab)
                        externalPopup: true
                        expanded: mainWindow.isPopupActive("debug_tab")
                        onToggleRequested: {
                            let items = []
                            for (let i = 0; i < tabOptions.length; ++i) {
                                const o = tabOptions[i]
                                items.push({
                                    id: o.id,
                                    label: o.label,
                                    tooltip: o.tooltip,
                                    checked: o.id === mainWindow.activeInspectorTab
                                })
                            }
                            mainWindow.openPopup(
                                "debug_tab",
                                debugTabsHeader,
                                items,
                                function(val) {
                                    mainWindow.activeInspectorTab = val
                                    if (val === "ui") {
                                        mainWindow.refreshUiDebugFrames()
                                    }
                                },
                                false,
                                debugTabsHeader.width
                            )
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
                                font.pixelSize: Theme.monoFontSizeXs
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
                                    width: Theme.checkboxSize
                                    height: Theme.checkboxSize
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
                                    font.pixelSize: Theme.monoFontSizeTiny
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
                                        font.pixelSize: Theme.monoFontSizeTiny
                                        color: Theme.accent
                                    }

                                    Text {
                                        text: "Payloads: " + memoryDebugView.memStats.uniquePayloads +
                                              " unique  /  " + memoryDebugView.memStats.totalRefs +
                                              " refs  (shared: " + memoryDebugView.memStats.sharedRefs + ")"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: Theme.monoFontSizeTiny
                                        color: Theme.textSecondary
                                    }

                                    Text {
                                        text: "Feed Mode: " + memoryDebugView.memStats.feedMode +
                                              (memoryDebugView.memStats.feedMode === "Fixed Speed"
                                                   ? (" (" + memoryDebugView.memStats.simSpeed + ")")
                                                   : "")
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: Theme.monoFontSizeTiny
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
                                            font.pixelSize: Theme.monoFontSizeTiny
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
                                                font.pixelSize: Theme.monoFontSizeTiny
                                                color: Theme.textSecondary
                                            }

                                            Text {
                                                id: stagingRowRight
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: modelData.recordCount + " (" + modelData.bytesText + ")"
                                                font.family: Theme.monoFontFamily
                                                font.pixelSize: Theme.monoFontSizeTiny
                                                color: Theme.textMuted
                                            }
                                        }
                                    }

                                    Text {
                                        visible: !memoryDebugView.memStats.stagingTracks ||
                                                 memoryDebugView.memStats.stagingTracks.length === 0
                                        text: "(empty)"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: Theme.monoFontSizeTiny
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
                                            font.pixelSize: Theme.monoFontSizeTiny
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
                                                font.pixelSize: Theme.monoFontSizeTiny
                                                color: Theme.textSecondary
                                            }

                                            Text {
                                                id: snapRowRight
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: modelData.recordCount + " (" + modelData.bytesText + ")"
                                                font.family: Theme.monoFontFamily
                                                font.pixelSize: Theme.monoFontSizeTiny
                                                color: Theme.textMuted
                                            }
                                        }
                                    }

                                    Text {
                                        visible: !memoryDebugView.memStats.snapshotTracks ||
                                                 memoryDebugView.memStats.snapshotTracks.length === 0
                                        text: "(empty)"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: Theme.monoFontSizeTiny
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
                                font.pixelSize: Theme.monoFontSizeXs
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

            // 右侧边栏相邻圆角面板之间的可拖拽调高分隔线（常态隐藏，悬停/拖拽时显示 3px 蓝色高亮 + 8px 拖拽热区）
            Repeater {
                id: rightDockSplitters
                model: Math.max(0, rightDockArea.totalDockedCount - 1)

                delegate: Item {
                    id: rightPaneDivider
                    required property int index
                    objectName: "rightDockSplitter_" + index
                    x: 0
                    y: rightDockArea.slotY(index + 1, rightDockArea.totalDockedCount)
                    width: rightDockArea.width
                    height: 1
                    z: 30

                    Rectangle {
                        objectName: "rightDockSplitterHighlight_" + index
                        visible: rightPaneResizeMouse.containsMouse || rightPaneResizeMouse.pressed
                        anchors.left: parent.left
                        anchors.leftMargin: rightDockArea.cardGap
                        anchors.right: parent.right
                        anchors.rightMargin: rightDockArea.cardGap
                        anchors.verticalCenter: parent.verticalCenter
                        height: 3
                        radius: 1
                        color: Theme.borderAccent
                    }

                    MouseArea {
                        id: rightPaneResizeMouse
                        objectName: "rightDockSplitterMouse_" + index
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        height: Math.max(8, rightDockArea.cardGap + 4)
                        acceptedButtons: Qt.LeftButton
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: Qt.SplitVCursor

                        property real pressGlobalY: 0
                        property var startHeights: []
                        property var startKeys: []

                        onContainsMouseChanged: TooltipBus.setStatusHint(rightPaneDivider, containsMouse, TooltipBus.text("status.panel_resize"))

                        onPressed: function(mouse) {
                            TooltipBus.hideAll()
                            rightDockArea.anySplitterPressed = true
                            pressGlobalY = mapToItem(rightDockArea, 0, mouse.y).y
                            startKeys = rightDockArea.dockedPanelKeys()
                            const bounds = rightDockArea.computeSlotBounds(rightDockArea.totalDockedCount)
                            let heights = []
                            for (let k = 0; k + 1 < bounds.length; ++k) {
                                heights.push(Math.max(1, bounds[k + 1] - bounds[k]))
                            }
                            startHeights = heights
                        }

                        onPositionChanged: function(mouse) {
                            if (!pressed || startHeights.length <= index + 1 || rightDockArea.height <= 2) {
                                return
                            }
                            const curY = mapToItem(rightDockArea, 0, mouse.y).y
                            const dy = curY - pressGlobalY
                            const pairTotal = startHeights[index] + startHeights[index + 1]
                            const effectiveMin = Math.min(rightDockArea.minPaneHeight, Math.floor(pairTotal * 0.5))
                            const nextTopH = Math.max(
                                effectiveMin,
                                Math.min(pairTotal - effectiveMin, Math.round(startHeights[index] + dy))
                            )
                            const nextBotH = Math.max(1, pairTotal - nextTopH)

                            let nextWeights = {}
                            for (let k in rightDockArea.panelWeights) {
                                nextWeights[k] = rightDockArea.panelWeights[k]
                            }
                            const totalH = Math.max(1, rightDockArea.height)
                            for (let i = 0; i < startKeys.length && i < startHeights.length; ++i) {
                                let h = startHeights[i]
                                if (i === index) {
                                    h = nextTopH
                                } else if (i === index + 1) {
                                    h = nextBotH
                                }
                                nextWeights[startKeys[i]] = Math.max(0.01, h / totalH)
                            }
                            rightDockArea.panelWeights = nextWeights
                            rightDockArea.splitRevision++
                        }

                        onReleased: {
                            rightDockArea.anySplitterPressed = false
                            if (!mainWindow.syncingWorkspaceLayout && !mainWindow.shuttingDown) {
                                AppViewModel.setSidebarLayout("right", rightDockArea.panelOrder, rightDockArea.panelWeights)
                            }
                        }

                        onCanceled: {
                            rightDockArea.anySplitterPressed = false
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
        anchors.bottom: statusStrip.top
        height: Theme.playbackBarHeight + Theme.spacingXs * 2
        color: Theme.bgBase

        Rectangle {
            id: playbackCard
            objectName: "playbackCard"
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingXs
            anchors.rightMargin: Theme.spacingXs
            anchors.topMargin: Theme.spacingXs
            anchors.bottomMargin: Theme.spacingXs
            radius: Theme.dp(6)
            color: Theme.bgSurface
            border.width: 1
            border.color: Theme.borderSubtle
            clip: true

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
                height: Theme.playbackControlRowHeight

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
                        iconSize: Theme.playIconSize
                        borderless: true
                        showBorderlessBackground: false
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
                        iconSize: Theme.playbackIconSize
                        borderless: true
                        showBorderlessBackground: false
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
                        iconSize: Theme.playbackIconSize
                        borderless: true
                        showBorderlessBackground: false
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
                        iconSize: Theme.playbackIconSize
                        borderless: true
                        showBorderlessBackground: false
                        enabledState: AppViewModel.hasPlaybackData
                        tooltipText: TooltipBus.text("playback.step_next_button")
                        statusHint: TooltipBus.text("status.step_next_button")
                        onClicked: AppViewModel.stepNext()
                    }

                    AppDropdown {
                        id: stepFilterDropdown
                        objectName: "stepFilterDropdown"
                        anchors.verticalCenter: parent.verticalCenter
                        implicitWidth: 164
                        currentValue: AppViewModel.stepFilterDisplay
                        currentBadge: AppViewModel.stepFilterBadge
                        monospace: AppViewModel.stepFilter !== "Any" && AppViewModel.stepFilter !== "any" && AppViewModel.stepFilter.length > 0
                        tooltipText: TooltipBus.text("playback.step_filter_dropdown")
                        externalPopup: true
                        expanded: mainWindow.popupOpen && mainWindow.activePopupTag === "step_filter"
                        onToggleRequested: {
                            mainWindow.openPopup(
                                "step_filter",
                                stepFilterDropdown,
                                mainWindow.buildStepFilterPopupItems(
                                    AppViewModel.stepOptionItems,
                                    AppViewModel.stepFilter
                                ),
                                function(val) { AppViewModel.setStepFilter(val) },
                                false,
                                Math.max(stepFilterDropdown.width, 220)
                            )
                        }
                    }

                    AppButton {
                        id: tracksBtn
                        objectName: "tracksButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconSource: ":/ui_icons/tracks.png"
                        iconSize: 24
                        borderless: true
                        showBorderlessBackground: false
                        active: AppViewModel.tracksWindowOpen
                        tooltipText: TooltipBus.text("playback.tracks_button")
                        statusHint: TooltipBus.text("status.tracks_button")
                        onClicked: AppViewModel.setTracksWindowOpen(!AppViewModel.tracksWindowOpen)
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
    }

    // -------------------- 最底部三段式工业风状态条（左：实时操作提示 / 中：精简操作状态 / 右：常驻加载与内存信息） --------------------
    AppStatusStrip {
        id: statusStrip
        objectName: "statusStrip"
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
}
