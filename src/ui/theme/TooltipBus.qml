pragma Singleton
import QtQuick

// 全局轻量化 Tooltip 与实时状态栏提示调度单例（纯 QtQuick，零业务耦合）：
// 1. 悬浮 Tooltip（550ms 延迟）：支持普通点击穿透气泡与大型可滚动交互式气泡（如长日志完整内容）；
// 2. 瞬时操作反馈气泡（showNotice，0ms 立即弹出）：如单击日志拷贝后在行旁弹出带勾选图标的 "Copied"；
// 3. 实时状态栏提示（setStatusHint，0ms 零延迟）：按所属 Window 独立隔离，分别驱动主窗口左下角与独立模态窗口底部多行状态栏。
QtObject {
    id: bus

    property var catalog: ({})
    property int hoverDelayMs: 550
    property int interactiveHideGraceMs: 220

    // -------------------- Tooltip & Notice 通道 --------------------
    property var activeTarget: null
    property var activeRoot: null
    property string activeText: ""
    property string activeIconSource: ""
    property bool activeNotice: false
    property bool activeInteractive: false
    property bool activeMonospace: false
    property int activeMaxWidth: 280
    property int activeMaxHeight: 240
    property bool tooltipVisible: false
    property bool tooltipHovered: false

    property var pendingTarget: null
    property string pendingText: ""
    property bool pendingInteractive: false
    property bool pendingMonospace: false
    property int pendingMaxWidth: 280
    property int pendingMaxHeight: 240

    // -------------------- 实时状态栏提示通道（0ms 延迟，按窗口隔离，支持父子嵌套悬浮栈） --------------------
    property var statusHintStack: []
    property var activeStatusRoot: null
    property string activeStatusText: ""

    function resolveRootContainer(item) {
        let cur = item
        while (cur && cur.parent) {
            cur = cur.parent
        }
        return cur
    }

    property Timer hoverTimer: Timer {
        interval: bus.hoverDelayMs
        repeat: false
        onTriggered: {
            if (!bus.pendingTarget || !bus.pendingText || bus.pendingText.length === 0) {
                if (!bus.activeNotice) {
                    bus.tooltipVisible = false
                }
                return
            }
            if (!bus.isItemVisible(bus.pendingTarget)) {
                bus.hideAll()
                return
            }
            bus.hideGraceTimer.stop()
            bus.noticeTimer.stop()
            bus.activeTarget = bus.pendingTarget
            bus.activeRoot = bus.resolveRootContainer(bus.pendingTarget)
            bus.activeText = bus.pendingText
            bus.activeIconSource = ""
            bus.activeNotice = false
            bus.activeInteractive = bus.pendingInteractive
            bus.activeMonospace = bus.pendingMonospace
            bus.activeMaxWidth = bus.pendingMaxWidth
            bus.activeMaxHeight = bus.pendingMaxHeight
            bus.tooltipVisible = (bus.activeRoot !== null && bus.activeRoot !== undefined)
        }
    }

    // 交互式可滚动气泡的移出宽限计时器：允许鼠标平滑从日志行移入气泡内部进行滚轮/拖拽阅读
    property Timer hideGraceTimer: Timer {
        interval: bus.interactiveHideGraceMs
        repeat: false
        onTriggered: {
            if (!bus.tooltipHovered && !bus.activeNotice) {
                bus.clearActiveTooltip()
            }
        }
    }

    // 瞬时反馈气泡（如 "Copied"）自动收起计时器
    property Timer noticeTimer: Timer {
        interval: 1200
        repeat: false
        onTriggered: {
            if (bus.activeNotice) {
                bus.clearActiveTooltip()
            }
        }
    }

    function clearActiveTooltip() {
        tooltipVisible = false
        tooltipHovered = false
        activeTarget = null
        activeRoot = null
        activeText = ""
        activeIconSource = ""
        activeNotice = false
        activeInteractive = false
    }

    function isItemVisible(item) {
        let cur = item
        while (cur) {
            if (!cur.visible) {
                return false
            }
            cur = cur.parent
        }
        return true
    }

    // 按点分隔路径（如 "playback.play_button" 或 "status.viewport_3d"）从配置字典读取提示文案
    function text(key) {
        if (!key || !catalog) {
            return ""
        }
        if (catalog[key] !== undefined && typeof catalog[key] === "string") {
            return catalog[key]
        }
        const parts = key.split(".")
        let cur = catalog
        for (let i = 0; i < parts.length; ++i) {
            if (!cur || typeof cur !== "object" || cur[parts[i]] === undefined) {
                return ""
            }
            cur = cur[parts[i]]
        }
        return (typeof cur === "string") ? cur : ""
    }

    function handleHover(targetItem, hovered, tipText, options) {
        if (!hovered || !targetItem || !tipText || tipText.length === 0) {
            hideFor(targetItem)
            return
        }

        // 若当前正展示同一目标的瞬时反馈（例如刚点击拷贝弹出的 "Copied"），不立即用普通悬浮气泡覆盖它
        if (tooltipVisible && activeNotice && activeTarget === targetItem) {
            return
        }

        const opts = options || {}
        const interactive = Boolean(opts.interactive)
        const monospace = Boolean(opts.monospace)
        const maxW = opts.maxWidth || (interactive ? 520 : 320)
        const maxH = opts.maxHeight || (interactive ? 280 : 240)

        hideGraceTimer.stop()

        // 若正在展示同一目标，原地刷新内容与样式
        if (tooltipVisible && !activeNotice && activeTarget === targetItem) {
            activeText = tipText
            activeInteractive = interactive
            activeMonospace = monospace
            activeMaxWidth = maxW
            activeMaxHeight = maxH
            return
        }

        pendingTarget = targetItem
        pendingText = tipText
        pendingInteractive = interactive
        pendingMonospace = monospace
        pendingMaxWidth = maxW
        pendingMaxHeight = maxH
        if (activeTarget !== targetItem) {
            noticeTimer.stop()
            clearActiveTooltip()
        }
        hoverTimer.restart()
    }

    // 在指定元素上方或下方立即弹出瞬时操作反馈气泡（带可选左侧小图标，自动定时隐藏）
    function showNotice(targetItem, noticeText, iconSource, durationMs) {
        if (!targetItem || !noticeText || noticeText.length === 0) {
            return
        }
        hoverTimer.stop()
        hideGraceTimer.stop()
        pendingTarget = null
        pendingText = ""

        activeTarget = targetItem
        activeRoot = resolveRootContainer(targetItem)
        activeText = noticeText
        activeIconSource = iconSource || ""
        activeNotice = true
        activeInteractive = false
        activeMonospace = false
        activeMaxWidth = 220
        activeMaxHeight = 40
        tooltipHovered = false
        tooltipVisible = (activeRoot !== null && activeRoot !== undefined)

        noticeTimer.interval = durationMs || 1200
        noticeTimer.restart()
    }

    function setTooltipHovered(hovered) {
        tooltipHovered = hovered
        if (hovered) {
            hideGraceTimer.stop()
        } else if (tooltipVisible && activeInteractive) {
            hideGraceTimer.restart()
        }
    }

    function hideFor(targetItem) {
        if (targetItem === null || targetItem === undefined) {
            return
        }
        if (pendingTarget === targetItem) {
            hoverTimer.stop()
            pendingTarget = null
            pendingText = ""
        }
        if (activeTarget === targetItem) {
            if (activeNotice) {
                return
            }
            if (activeInteractive) {
                hideGraceTimer.restart()
            } else {
                clearActiveTooltip()
            }
        }
    }

    function hideAll() {
        hoverTimer.stop()
        hideGraceTimer.stop()
        noticeTimer.stop()
        pendingTarget = null
        pendingText = ""
        clearActiveTooltip()
    }

    // -------------------- 实时状态栏提示接口（0ms 即时更新，仅保留真正包含当前目标的祖先悬浮项，彻底防止残留） --------------------
    function isAncestorOrSame(ancestor, item) {
        if (!ancestor || !item) {
            return false
        }
        let cur = item
        while (cur) {
            if (cur === ancestor) {
                return true
            }
            cur = cur.parent
        }
        return false
    }

    function resolveHintContainer(targetItem) {
        if (targetItem && targetItem.objectName === "appTooltipArea" && targetItem.parent) {
            return targetItem.parent
        }
        return targetItem
    }

    function syncActiveStatusHint() {
        // 自动剔除已销毁或已隐藏的条目，确保状态栏绝不残留无效提示
        const valid = []
        for (let i = 0; i < statusHintStack.length; ++i) {
            const entry = statusHintStack[i]
            if (entry.target && isItemVisible(entry.target)) {
                valid.push(entry)
            }
        }
        if (valid.length !== statusHintStack.length) {
            statusHintStack = valid
        }
        if (valid.length === 0) {
            activeStatusRoot = null
            activeStatusText = ""
            return
        }
        const top = valid[valid.length - 1]
        activeStatusRoot = top.root
        activeStatusText = top.text
    }

    function setStatusHint(targetItem, hovered, hintText) {
        if (!targetItem) {
            return
        }
        if (!hovered || !hintText || hintText.length === 0) {
            clearStatusHintFor(targetItem)
            return
        }
        const targetContainer = resolveHintContainer(targetItem)
        const next = []
        for (let i = 0; i < statusHintStack.length; ++i) {
            const entry = statusHintStack[i]
            if (entry.target &&
                entry.target !== targetItem &&
                isItemVisible(entry.target) &&
                isAncestorOrSame(entry.container, targetContainer)) {
                next.push(entry)
            }
        }
        next.push({
            target: targetItem,
            container: targetContainer,
            root: resolveRootContainer(targetItem),
            text: hintText
        })
        statusHintStack = next
        syncActiveStatusHint()
    }

    function clearStatusHintFor(targetItem) {
        if (!targetItem || statusHintStack.length === 0) {
            return
        }
        const next = []
        let changed = false
        for (let i = 0; i < statusHintStack.length; ++i) {
            if (statusHintStack[i].target === targetItem) {
                changed = true
            } else {
                next.push(statusHintStack[i])
            }
        }
        if (changed) {
            statusHintStack = next
            syncActiveStatusHint()
        }
    }

    function clearStatusHintForRoot(rootContainer) {
        if (!rootContainer || statusHintStack.length === 0) {
            return
        }
        const next = []
        let changed = false
        for (let i = 0; i < statusHintStack.length; ++i) {
            if (statusHintStack[i].root === rootContainer) {
                changed = true
            } else {
                next.push(statusHintStack[i])
            }
        }
        if (changed) {
            statusHintStack = next
            syncActiveStatusHint()
        }
    }

    function statusHintFor(rootContainer) {
        if (!rootContainer || activeStatusRoot !== rootContainer) {
            return ""
        }
        return activeStatusText
    }
}
