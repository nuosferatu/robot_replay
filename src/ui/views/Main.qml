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
    property real popupAnchorTopY: 0
    property bool popupOpenUpward: false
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

    // “关于”独立模态窗口开关状态
    property bool aboutWindowOpen: false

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

    // 持久化日志列表模型：原地增量追加与更新 isCurrent 高亮，彻底避免刷新时重置滚动条位置
    ListModel {
        id: logListModel
    }
    property int activeLogFirstIndex: -1
    property int activeLogLastIndex: -1
    property int prevActiveLogFirstIndex: -1
    property bool lastLogShowTag: true

    // 测量日志等宽字体的单空格像素宽度，用于纯文本模式下精准计算首行胶囊缩进空格数
    // （避免 RichText 无法使用 maximumLineCount / elide 省略超长 10 行日志）
    TextMetrics {
        id: logCharMetrics
        font.family: Theme.monoFontFamily
        font.pixelSize: 10
        text: " "
    }

    readonly property var colorPresets: ["gray", "cyan", "green", "amber", "red", "blue", "white"]
    readonly property string customSentinel: "__custom_topic__"

    Component.onCompleted: {
        leftPanelWidth = AppViewModel.leftPanelWidth
        rightPanelWidth = AppViewModel.rightPanelWidth
        refreshUiDebugFrames()
        syncLogListModel()
    }

    // 按标签语义映射高亮颜色（大小写不敏感匹配颜色，展示文本始终保持日志原始大小写不变）
    function resolveLogTagColor(tagText) {
        const upper = (tagText || "").toUpperCase()
        if (upper === "ERROR" || upper === "FATAL" || upper === "ERR") {
            return Theme.statusError
        }
        if (upper === "WARN" || upper === "WARNING") {
            return Theme.statusWarn
        }
        if (upper === "DISPATCH") {
            return Theme.accent
        }
        if (upper === "INFO") {
            return Theme.statusInfo
        }
        if (upper === "DEBUG" || upper === "TRACE") {
            return Theme.textSecondary
        }
        return Theme.accent
    }

    // 最小滚动重新定位当前高亮日志行（Keep-in-View）：
    // - 先通过 positionViewAtIndex + forceLayout 实例化并测量变高多行代理的真实坐标，
    //   再按实测 item.y / item.height 精确贴紧顶边或底边（0 像素偏差，彻底消除多行变高估算漂移）：
    //   1) 高亮行已完整在可视区域内：保持滚动位置不动；
    //   2) 高亮行超出可视区域下方（Below）：向下滚最小距离贴紧最底部；
    //   3) 高亮行超出可视区域上方（Above）：向上滚最小距离贴紧最顶部。
    function repositionActiveLog() {
        if (!AppViewModel.logPanelVisible ||
            logListModel.count === 0 || activeLogFirstIndex < 0 || activeLogLastIndex < 0) {
            return
        }

        const movingUp = (prevActiveLogFirstIndex >= 0 &&
                          activeLogFirstIndex < prevActiveLogFirstIndex)
        const secondaryIdx = movingUp ? activeLogLastIndex : activeLogFirstIndex
        const primaryIdx = movingUp ? activeLogFirstIndex : activeLogLastIndex

        logListView.forceLayout()
        if (secondaryIdx !== primaryIdx) {
            logListView.positionViewAtIndex(secondaryIdx, ListView.Contain)
        }
        logListView.positionViewAtIndex(primaryIdx, ListView.Contain)
        logListView.forceLayout()

        const item = logListView.itemAtIndex(primaryIdx)
        if (!item) {
            return
        }

        const viewTop = logListView.contentY
        const viewBottom = viewTop + logListView.height
        const itemTop = item.y
        const itemBottom = item.y + item.height
        // Qt Quick ListView 在变高行场景下 originY 可能非 0，合法滚动区间为 [originY, originY + contentHeight - height]
        const minY = logListView.originY
        const maxY = Math.max(minY, logListView.originY + logListView.contentHeight - logListView.height)

        if (itemBottom > viewBottom) {
            logListView.contentY = Math.max(minY, Math.min(maxY, itemBottom - logListView.height))
        } else if (itemTop < viewTop) {
            logListView.contentY = Math.max(minY, Math.min(maxY, itemTop))
        }
    }

    function applyLogFollowScroll() {
        if (!AppViewModel.logViewFollow) {
            return
        }
        repositionActiveLog()
    }

    // 非 Follow 模式下点击 Locate 按钮：立即滚动定位到当前回放位置对应的日志行
    // - 若当前存在高亮日志行，直接将其居中定位到视野中；
    // - 若在过滤视图下当前时刻无高亮行，则定位到 <= currentTsMs 的最近一条已刷出日志。
    function locateActiveLog() {
        if (!AppViewModel.logPanelVisible || logListModel.count === 0) {
            return
        }

        let targetIdx = activeLogFirstIndex
        if (targetIdx < 0) {
            const curTs = AppViewModel.currentTsMs
            for (let i = logListModel.count - 1; i >= 0; --i) {
                if (logListModel.get(i).tsMs <= curTs) {
                    targetIdx = i
                    break
                }
            }
            if (targetIdx < 0) {
                targetIdx = 0
            }
        }

        logListView.forceLayout()
        logListView.positionViewAtIndex(targetIdx, ListView.Center)
        logListView.forceLayout()
    }

    // 原地同步右侧 LOGS 面板日志列表：
    // - 日志数据严格按回放游标到过的最远进度递增追加，往前回放不删已刷出的日志；
    // - Follow 开启：严格执行最小滚动对齐并禁用一切手动滚动；
    // - Follow 关闭：自由浏览不自动滚动；但切换 Show Tag 引起行高变化时，若有高亮行则重新定位确保不跟丢。
    function syncLogListModel() {
        if (!AppViewModel.logPanelVisible) {
            return
        }

        const logs = AppViewModel.visibleLogsModel
        const prevCount = logListModel.count

        // 判断新列表是否为现有列表的前缀扩展（绝大多数播放推进场景），若是则原地增量更新
        let canIncremental = (logs.length >= prevCount && prevCount > 0)
        if (canIncremental) {
            const firstOld = logListModel.get(0)
            const lastOld = logListModel.get(prevCount - 1)
            if (firstOld.tsMs !== logs[0].tsMs ||
                firstOld.content !== logs[0].content ||
                lastOld.tsMs !== logs[prevCount - 1].tsMs ||
                lastOld.content !== logs[prevCount - 1].content) {
                canIncremental = false
            }
        }

        let firstMatched = -1
        let lastMatched = -1
        if (canIncremental) {
            for (let i = 0; i < prevCount; ++i) {
                const nextCur = Boolean(logs[i].isCurrent)
                if (logListModel.get(i).isCurrent !== nextCur) {
                    logListModel.setProperty(i, "isCurrent", nextCur)
                }
                if (nextCur) {
                    if (firstMatched < 0) {
                        firstMatched = i
                    }
                    lastMatched = i
                }
            }
            for (let j = prevCount; j < logs.length; ++j) {
                const row = logs[j]
                const isCur = Boolean(row.isCurrent)
                logListModel.append({
                    tsMs: row.tsMs,
                    tag: row.tag,
                    content: row.content,
                    isCurrent: isCur
                })
                if (isCur) {
                    if (firstMatched < 0) {
                        firstMatched = j
                    }
                    lastMatched = j
                }
            }
        } else {
            logListModel.clear()
            for (let k = 0; k < logs.length; ++k) {
                const row = logs[k]
                const isCur = Boolean(row.isCurrent)
                logListModel.append({
                    tsMs: row.tsMs,
                    tag: row.tag,
                    content: row.content,
                    isCurrent: isCur
                })
                if (isCur) {
                    if (firstMatched < 0) {
                        firstMatched = k
                    }
                    lastMatched = k
                }
            }
        }

        prevActiveLogFirstIndex = activeLogFirstIndex
        activeLogFirstIndex = firstMatched
        activeLogLastIndex = lastMatched

        const showTagChanged = (lastLogShowTag !== AppViewModel.logViewShowTag)
        lastLogShowTag = AppViewModel.logViewShowTag

        if (AppViewModel.logViewFollow) {
            applyLogFollowScroll()
            if (showTagChanged) {
                Qt.callLater(applyLogFollowScroll)
            }
        } else if (showTagChanged && activeLogFirstIndex >= 0) {
            Qt.callLater(repositionActiveLog)
        }
    }

    // 仅当 Preferences 开启“未保存提示”且当前工作区存在未保存修改时，拦截关闭并弹窗确认；
    // 否则关闭主窗口即走统一退出通道，停止后台会话并直接退出整个应用程序（绝不残留 0 窗口后台进程）
    onClosing: function(closeEvent) {
        if (!allowCloseNow && AppViewModel.workspaceModified && AppViewModel.confirmUnsavedWorkspace) {
            closeEvent.accepted = false
            pendingUnsavedAction = "close"
            pendingWorkspaceTarget = ""
            unsavedModalOpen = true
            return
        }
        aboutWindowOpen = false
        unsavedModalOpen = false
        AppViewModel.requestApplicationExit()
    }

    // 统一完整退出入口（供菜单 Quit 与快捷键调用，与关闭主窗口行为严格一致）
    function requestApplicationQuit() {
        aboutWindowOpen = false
        mainWindow.close()
    }

    function requestWorkspaceSwitch(targetName) {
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
            AppViewModel.selectWorkspace(target)
        } else if (action === "close") {
            allowCloseNow = true
            mainWindow.close()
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
            { id: "leftPanel", label: "Left Panel (LAYERS)", item: leftPanel },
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
            { id: "viewButtonsRow", label: "View Action Buttons", item: viewButtonsRow },
            { id: "logPanel", label: "Logs Panel", item: logPanel },
            { id: "logToolbar", label: "Logs Toolbar", item: logToolbar },
            { id: "logTagFilterDrop", label: "Log Tag Filter", item: logTagFilterDrop },
            { id: "logLocateBtn", label: "Log Locate Button", item: logLocateBtn },
            { id: "playbackBar", label: "Playback Bar", item: playbackBar },
            { id: "timelineSlider", label: "Timeline Slider", item: timelineSlider },
            { id: "playbackControlRow", label: "Playback Controls Row", item: playbackControlRow },
            { id: "playPauseBtn", label: "Play / Pause Button", item: playPauseBtn },
            { id: "stopBtn", label: "Stop Button", item: stopBtn },
            { id: "stepPrevBtn", label: "Prev Frame Button", item: stepPrevBtn },
            { id: "stepNextBtn", label: "Next Frame Button", item: stepNextBtn },
            { id: "stepFilterDropdown", label: "Step Filter Dropdown", item: stepFilterDropdown },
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
            mainWindow.syncLogListModel()
        }
    }

    // 按锚点控件打开左对齐下拉菜单（下方空间不足时自动向上展开，可选支持条目右侧删除）
    function openPopup(tag, anchorItem, items, callback, multiSelect, minWidth, deletable, deleteCallback) {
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

    // 在指定窗口坐标处打开右键上下文菜单
    function openContextMenu(tag, sceneX, sceneY, items, callback, menuWidth) {
        const w = menuWidth || 136
        const actualHeight = items.length > 0 ? (items.length * 24 + 4) : 4
        popupX = Math.max(2, Math.min(popupOverlay.width - w - 2, sceneX))
        popupOpenUpward = false
        popupY = Math.max(2, Math.min(popupOverlay.height - actualHeight - 2, sceneY))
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

    // 平台原生顶级菜单栏
    Platform.MenuBar {
        id: nativeMenuBar

        Platform.Menu {
            id: appMenu
            title: "Robot Replay"

            Platform.MenuItem {
                objectName: "menuAbout"
                text: "About Robot Replay"
                role: Platform.MenuItem.AboutRole
                onTriggered: mainWindow.aboutWindowOpen = true
            }

            Platform.MenuSeparator {}

            Platform.MenuItem {
                objectName: "menuPreferences"
                text: "Preferences..."
                role: Platform.MenuItem.PreferencesRole
                shortcut: StandardKey.Preferences
                onTriggered: AppViewModel.setSettingsWindowOpen(true)
            }

            Platform.MenuSeparator {}

            Platform.MenuItem {
                objectName: "menuQuit"
                text: "Quit Robot Replay"
                role: Platform.MenuItem.QuitRole
                shortcut: StandardKey.Quit
                onTriggered: mainWindow.requestApplicationQuit()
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

            Platform.MenuSeparator {}

            Platform.MenuItem {
                id: saveLayoutMenuItem
                objectName: "menuSaveLayout"
                text: "Save Layout"
                shortcut: StandardKey.Save
                enabled: AppViewModel.workspaceModified
                onTriggered: AppViewModel.saveWorkspaceLayout()
            }

            Platform.MenuItem {
                id: revertLayoutMenuItem
                objectName: "menuRevertLayout"
                text: "Revert Layout Changes"
                enabled: AppViewModel.workspaceModified
                onTriggered: AppViewModel.revertWorkspaceLayout()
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
    }

    ConfigurationWindow {
        id: configWindow
        transientParent: mainWindow
        uiDebugActive: mainWindow.uiDebugSecondaryActive
        uiDebugShowLabels: mainWindow.uiDebugShowLabels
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
                anchors.verticalCenter: parent.verticalCenter
                text: "Browse..."
                implicitWidth: 74
                tooltipText: TooltipBus.text("topbar.browse_button")
                statusHint: TooltipBus.text("status.browse_button")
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

                AppTooltipArea {
                    tooltipText: TooltipBus.text("topbar.workspace_label")
                }
            }

            AppDropdown {
                id: workspaceDropdown
                objectName: "workspaceDropdown"
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 112
                currentValue: (AppViewModel.workspaceModified ? "*" : "") + AppViewModel.activeWorkspace
                boldText: AppViewModel.workspaceModified
                statusHint: TooltipBus.text("status.workspace_dropdown")
                externalPopup: true
                expanded: mainWindow.popupOpen && mainWindow.activePopupTag === "workspace"
                onToggleRequested: {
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
                tooltipText: TooltipBus.text("topbar.workspace_config_button")
                statusHint: TooltipBus.text("status.workspace_config_button")
                onClicked: AppViewModel.setConfigWindowOpen(true)
            }
        }

        // 中间：可点击展开历史路径的可删除下拉框
        // 悬浮提示分区：右侧下拉按钮热区提示功能，左侧路径文本区提示完整长路径内容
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
                anchors.right: dirArrowZone.left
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
                    color: AppViewModel.recentLogDirectories.length > 0
                               ? Theme.iconDefault
                               : Theme.iconDisabled
                    overlayColor: {
                        if (AppViewModel.recentLogDirectories.length === 0) {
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
                cursorShape: AppViewModel.recentLogDirectories.length > 0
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
                                { monospace: true, maxWidth: 520 }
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
            closeTooltipText: TooltipBus.text("layers.panel_close")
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
                            iconSize: 15
                            borderless: true
                            implicitWidth: Theme.controlHeight
                            tooltipText: TooltipBus.text("layers.add_renderer_button")
                            statusHint: TooltipBus.text("status.add_renderer_button")
                            active: mainWindow.popupOpen && mainWindow.activePopupTag === "add_renderer"
                            onClicked: {
                                mainWindow.openPopup(
                                    "add_renderer",
                                    addRendererBtn,
                                    [
                                        { id: "grid", label: "Grid", checked: false },
                                        { id: "axes", label: "Axes", checked: false },
                                        { id: "point_cloud", label: "Point Cloud", checked: false },
                                        { id: "pose_2d", label: "Pose 2D", checked: false },
                                        { id: "pose_3d", label: "Pose 3D", checked: false },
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
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d" ||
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
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d"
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
                                                    tooltipText: TooltipBus.text("layers.color_label")
                                                }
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
                                                     modelData.kind === "pose_2d" ||
                                                     modelData.kind === "pose_3d" ||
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

                                                AppTooltipArea {
                                                    tooltipText: {
                                                        if (modelData.kind === "point_cloud") {
                                                            return TooltipBus.text("layers.point_size_label")
                                                        }
                                                        if (modelData.kind === "axes") {
                                                            return TooltipBus.text("layers.axis_length_label")
                                                        }
                                                        return TooltipBus.text("layers.pose_scale_label")
                                                    }
                                                }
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

                                        // LogView 渲染器卡片内仅保留 Name 与 Topic；其余过滤与展示控制就近置于右侧 LOGS 窗口首行工具栏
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

            // 3D 视口实时操作提示（仅在左下角状态栏显示，零遮挡、不拦截相机拖拽与滚轮）
            AppTooltipArea {
                statusHint: TooltipBus.text("status.viewport_3d")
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

            // 仅当视角偏离当前工作区已保存视角时在右上角显示 Reset View；保存视角统一走 File -> Save Layout
            Row {
                id: viewButtonsRow
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: Theme.spacingSm
                spacing: Theme.spacingXs
                visible: AppViewModel.isCameraModified

                AppButton {
                    id: resetViewButton
                    objectName: "resetViewButton"
                    text: "Reset View"
                    tooltipText: TooltipBus.text("viewport.reset_view_button")
                    statusHint: TooltipBus.text("status.reset_view_button")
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
                closeTooltipText: TooltipBus.text("logs.panel_close")
                onCloseRequested: AppViewModel.closeLogPanel()

                // LOGS 面板首行就近工具栏：Tag 过滤下拉 + Locate 定位图标按钮 + Follow / Show Tag / Rainbow 开关
                Flow {
                    id: logToolbar
                    objectName: "logToolbar"
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.topMargin: Theme.spacingXs
                    anchors.leftMargin: Theme.spacingXs
                    anchors.rightMargin: Theme.spacingXs
                    spacing: 3

                    AppDropdown {
                        id: logTagFilterDrop
                        objectName: "logTagFilterDropdown"
                        implicitWidth: 74
                        currentValue: AppViewModel.logViewTagFilter
                        tooltipText: TooltipBus.text("logs.tag_filter_dropdown")
                        externalPopup: true
                        expanded: mainWindow.popupOpen &&
                                  mainWindow.activePopupTag === "logs_panel_tag_filter"
                        onToggleRequested: {
                            const rid = AppViewModel.activeLogViewId
                            if (rid.length === 0) {
                                return
                            }
                            mainWindow.openPopup(
                                "logs_panel_tag_filter",
                                logTagFilterDrop,
                                mainWindow.buildCheckItems(
                                    AppViewModel.logViewAvailableTags,
                                    AppViewModel.logViewTagFilter,
                                    false
                                ),
                                function(val) {
                                    AppViewModel.setRendererTagFilter(rid, val)
                                },
                                false,
                                Math.max(96, logTagFilterDrop.width)
                            )
                        }
                    }

                    // Locate 图标按钮：非 Follow 模式下点击立即定位到当前回放日志位置，Follow 模式下禁用
                    AppButton {
                        id: logLocateBtn
                        objectName: "logLocateButton"
                        iconSource: ":/ui_icons/locate.png"
                        iconSize: 15
                        borderless: true
                        implicitWidth: Theme.controlHeight
                        enabledState: !AppViewModel.logViewFollow
                        tooltipText: TooltipBus.text("logs.locate_button")
                        statusHint: TooltipBus.text("status.log_locate_button")
                        onClicked: mainWindow.locateActiveLog()
                    }

                    AppToggle {
                        id: logFollowToggle
                        objectName: "logFollowToggle"
                        implicitWidth: 66
                        label: "Follow"
                        checked: AppViewModel.logViewFollow
                        tooltipText: TooltipBus.text("logs.follow_toggle")
                        statusHint: TooltipBus.text("status.log_follow_toggle")
                        onToggled: function(nextVal) {
                            const rid = AppViewModel.activeLogViewId
                            if (rid.length > 0) {
                                AppViewModel.setRendererFollow(rid, nextVal)
                            }
                        }
                    }

                    AppToggle {
                        id: logShowTagToggle
                        objectName: "logShowTagToggle"
                        implicitWidth: 82
                        label: "Show Tag"
                        checked: AppViewModel.logViewShowTag
                        tooltipText: TooltipBus.text("logs.show_tag_toggle")
                        onToggled: function(nextVal) {
                            const rid = AppViewModel.activeLogViewId
                            if (rid.length > 0) {
                                AppViewModel.setRendererShowTag(rid, nextVal)
                            }
                        }
                    }

                    // 仅在多 tag 视图（All 或 Tagged）下显示“彩虹色”开关；单 tag 过滤时隐藏并统一普通配色
                    AppToggle {
                        id: logRainbowColorsToggle
                        objectName: "logRainbowColorsToggle"
                        visible: AppViewModel.logViewTagFilter === "All" ||
                                 AppViewModel.logViewTagFilter === "Tagged"
                        implicitWidth: 78
                        label: "Rainbow"
                        checked: AppViewModel.logViewRainbowColors
                        tooltipText: TooltipBus.text("logs.rainbow_toggle")
                        onToggled: function(nextVal) {
                            const rid = AppViewModel.activeLogViewId
                            if (rid.length > 0) {
                                AppViewModel.setRendererRainbowColors(rid, nextVal)
                            }
                        }
                    }
                }

                Rectangle {
                    id: logToolbarDivider
                    anchors.top: logToolbar.bottom
                    anchors.topMargin: Theme.spacingXs
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: Theme.borderSubtle
                }

                ListView {
                    id: logListView
                    objectName: "logListView"
                    anchors.top: logToolbarDivider.bottom
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: Theme.spacingXs
                    anchors.rightMargin: Theme.spacingXs + 6
                    clip: true
                    spacing: 2
                    boundsBehavior: Flickable.StopAtBounds
                    // Follow 开启时严禁手动拖拽/滚轮滚动；关闭后恢复完全自由滚动
                    interactive: !AppViewModel.logViewFollow
                    model: logListModel

                    onHeightChanged: {
                        if (AppViewModel.logViewFollow) {
                            Qt.callLater(mainWindow.applyLogFollowScroll)
                        }
                    }

                    delegate: Rectangle {
                        id: logRowRect
                        objectName: "logRowItem"
                        required property double tsMs
                        required property string tag
                        required property string content
                        required property bool isCurrent

                        // 仅当过滤视图包含多种 tag（All / Tagged）且 Rainbow Colors 开启时启用彩色区分；单 tag 过滤或关闭彩虹色时统一普通配色
                        readonly property bool useRainbowColors: AppViewModel.logViewRainbowColors &&
                                                                 (AppViewModel.logViewTagFilter === "All" ||
                                                                  AppViewModel.logViewTagFilter === "Tagged")
                        readonly property bool showTagPill: AppViewModel.logViewShowTag && tag.length > 0
                        readonly property color neutralTextColor: isCurrent ? Theme.textPrimary : Theme.textSecondary
                        readonly property color effectiveAccentColor: useRainbowColors
                                                                          ? mainWindow.resolveLogTagColor(tag)
                                                                          : neutralTextColor
                        readonly property bool isHovered: logRowMouse.containsMouse
                        // 纯文本模式下用等宽空格仅缩进第一行让出胶囊宽度，使换行第 2~10 行直接顶格并原生支持 10 行省略
                        readonly property int indentSpaces: showTagPill
                                                                ? Math.max(1, Math.ceil((logTagPill.width + 6) / Math.max(1, logCharMetrics.advanceWidth)))
                                                                : 0
                        readonly property string displayLogText: showTagPill
                                                                     ? (" ".repeat(indentSpaces) + content)
                                                                     : content

                        width: logListView.width
                        height: Math.max(
                            showTagPill ? (logTagPill.height + 4) : 0,
                            logRowText.implicitHeight + 4
                        )
                        radius: Theme.radiusSm
                        // 当前回放行始终高亮背景；鼠标悬浮时叠加轻微灰色高亮反馈
                        color: {
                            if (isCurrent) {
                                return isHovered ? Theme.accentSoftHover : Theme.accentSoft
                            }
                            return isHovered ? Theme.bgHover : "transparent"
                        }

                        // 悬浮轻微灰显 + 延迟弹出大型可滚动完整内容 Tooltip + 实时状态栏提示；单击拷贝并在行旁弹出带勾选图标的 "Copied"
                        MouseArea {
                            id: logRowMouse
                            objectName: "logRowMouseArea"
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onContainsMouseChanged: {
                                TooltipBus.handleHover(
                                    logRowRect,
                                    containsMouse,
                                    logRowRect.content,
                                    {
                                        interactive: true,
                                        monospace: true,
                                        maxWidth: 520,
                                        maxHeight: 280
                                    }
                                )
                                TooltipBus.setStatusHint(logRowRect, containsMouse, TooltipBus.text("status.log_row"))
                            }
                            onClicked: {
                                AppViewModel.copyToClipboard(logRowRect.content)
                                TooltipBus.showNotice(logRowRect, "Copied", ":/ui_icons/checked.png", 1200)
                            }
                        }

                        Component.onDestruction: {
                            TooltipBus.hideFor(logRowRect)
                            TooltipBus.clearStatusHintFor(logRowRect)
                        }

                        // Show Tag 开启时在日志首行开头绘制胶囊标签（保留原始大小写；颜色联动彩虹色开关；不占后续换行缩进）
                        Rectangle {
                            id: logTagPill
                            objectName: "logTagPill"
                            z: 2
                            visible: logRowRect.showTagPill
                            anchors.left: parent.left
                            anchors.leftMargin: 5
                            anchors.top: parent.top
                            anchors.topMargin: 2
                            width: Math.min(logTagPillText.implicitWidth + 10,
                                            Math.max(40, logRowRect.width - 16))
                            height: Math.max(14, logTagPillText.implicitHeight + 2)
                            radius: height * 0.5
                            color: Qt.rgba(
                                logRowRect.effectiveAccentColor.r,
                                logRowRect.effectiveAccentColor.g,
                                logRowRect.effectiveAccentColor.b,
                                logRowRect.useRainbowColors
                                    ? (Theme.isLight ? 0.16 : 0.22)
                                    : (Theme.isLight ? 0.10 : 0.14)
                            )
                            border.width: 1
                            border.color: Qt.rgba(
                                logRowRect.effectiveAccentColor.r,
                                logRowRect.effectiveAccentColor.g,
                                logRowRect.effectiveAccentColor.b,
                                logRowRect.useRainbowColors
                                    ? (Theme.isLight ? 0.55 : 0.65)
                                    : 0.35
                            )

                            Text {
                                id: logTagPillText
                                objectName: "logTagPillText"
                                anchors.centerIn: parent
                                width: Math.min(implicitWidth, parent.width - 10)
                                elide: Text.ElideRight
                                text: logRowRect.tag
                                font.family: Theme.monoFontFamily
                                font.pixelSize: 9
                                font.weight: Font.DemiBold
                                color: logRowRect.effectiveAccentColor
                            }
                        }

                        // 完整日志正文占满整行宽度：仅首行用等宽空格让出胶囊位置，第 2~10 行顶格显示，超过 10 行以 "..." 省略
                        Text {
                            id: logRowText
                            objectName: "logRowText"
                            readonly property string plainLogText: logRowRect.content
                            anchors.left: parent.left
                            anchors.leftMargin: 5
                            anchors.right: parent.right
                            anchors.rightMargin: 3
                            anchors.top: parent.top
                            anchors.topMargin: 2
                            wrapMode: Text.WrapAnywhere
                            maximumLineCount: 10
                            elide: Text.ElideRight
                            font.family: Theme.monoFontFamily
                            font.pixelSize: 10
                            color: logRowRect.useRainbowColors
                                       ? logRowRect.effectiveAccentColor
                                       : logRowRect.neutralTextColor
                            textFormat: Text.PlainText
                            text: logRowRect.displayLogText
                        }
                    }
                }

                // Follow 开启时拦截一切滚轮与触控板滚动事件，彻底锁定视野
                MouseArea {
                    id: logFollowScrollLock
                    objectName: "logFollowScrollLock"
                    anchors.fill: logListView
                    enabled: AppViewModel.logViewFollow
                    acceptedButtons: Qt.NoButton
                    onWheel: function(wheel) {
                        wheel.accepted = true
                    }
                }

                // 轻量化右侧滚动位置指示条（直观看清滚动条是否在 100% 底部）
                Rectangle {
                    visible: logListView.contentHeight > logListView.height
                    anchors.top: logListView.top
                    anchors.bottom: logListView.bottom
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    width: 3
                    radius: 1
                    color: Theme.bgBase

                    Rectangle {
                        width: parent.width
                        radius: 1
                        color: Theme.borderStrong
                        y: Math.max(0, Math.min(parent.height - height,
                            logListView.visibleArea.yPosition * parent.height))
                        height: Math.max(16, logListView.visibleArea.heightRatio * parent.height)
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
                closeTooltipText: TooltipBus.text("debug.panel_close")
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
                        height: parent.height - Theme.controlHeight - Theme.spacingSm * 2 - 1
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

                    // 内存与队列调试标签页：同屏展示待分发队列、当前快照仓库各类型消息计数与去重总内存占用
                    Flickable {
                        id: memoryDebugView
                        objectName: "memoryDebugView"
                        visible: mainWindow.activeInspectorTab === "memory"
                        width: parent.width
                        height: parent.height - Theme.controlHeight - Theme.spacingSm * 2 - 1
                        contentWidth: width
                        contentHeight: memoryDebugCol.implicitHeight
                        clip: true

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
                                        text: "Total: " + AppViewModel.memoryStatsModel.totalEstimatedText +
                                              "  (Payloads: " + AppViewModel.memoryStatsModel.dedupPayloadText +
                                              ", Meta: " + AppViewModel.memoryStatsModel.overheadText + ")"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: 10
                                        color: Theme.accent
                                    }

                                    Text {
                                        text: "Payloads: " + AppViewModel.memoryStatsModel.uniquePayloads +
                                              " unique  /  " + AppViewModel.memoryStatsModel.totalRefs +
                                              " refs  (shared: " + AppViewModel.memoryStatsModel.sharedRefs + ")"
                                        font.family: Theme.monoFontFamily
                                        font.pixelSize: 10
                                        color: Theme.textSecondary
                                    }

                                    Text {
                                        text: "Feed Mode: " + AppViewModel.memoryStatsModel.feedMode +
                                              (AppViewModel.memoryStatsModel.feedMode === "Fixed Speed"
                                                   ? (" (" + AppViewModel.memoryStatsModel.simSpeed + ")")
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
                                            text: AppViewModel.memoryStatsModel.stagingTotalRecords +
                                                  " msgs  ·  " + AppViewModel.memoryStatsModel.stagingBytesText
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: 10
                                            color: Theme.textSecondary
                                        }
                                    }

                                    Repeater {
                                        model: AppViewModel.memoryStatsModel.stagingTracks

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
                                        visible: !AppViewModel.memoryStatsModel.stagingTracks ||
                                                 AppViewModel.memoryStatsModel.stagingTracks.length === 0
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
                                            text: AppViewModel.memoryStatsModel.snapshotTotalRecords +
                                                  " msgs  ·  " + AppViewModel.memoryStatsModel.snapshotBytesText
                                            font.family: Theme.monoFontFamily
                                            font.pixelSize: 10
                                            color: Theme.textSecondary
                                        }
                                    }

                                    Repeater {
                                        model: AppViewModel.memoryStatsModel.snapshotTracks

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
                                        visible: !AppViewModel.memoryStatsModel.snapshotTracks ||
                                                 AppViewModel.memoryStatsModel.snapshotTracks.length === 0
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
                        height: parent.height - Theme.controlHeight - Theme.spacingSm * 2 - 1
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
