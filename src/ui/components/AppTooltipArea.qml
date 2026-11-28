import QtQuick

// 轻量非侵入式悬浮提示探测器：
// - 基于 Qt 6 HoverHandler，完全不拦截父级或兄弟元素的点击、右键、拖拽与滚轮事件；
// - 同时支持延迟 Tooltip（tooltipText）与 0ms 实时状态栏操作提示（statusHint）。
Item {
    id: root
    objectName: "appTooltipArea"

    property string tooltipText: ""
    property string statusHint: ""
    anchors.fill: parent

    HoverHandler {
        id: hoverHandler
        enabled: (root.tooltipText.length > 0 || root.statusHint.length > 0) && root.visible
        onHoveredChanged: {
            if (root.tooltipText.length > 0) {
                TooltipBus.handleHover(root, hovered, root.tooltipText)
            }
            if (root.statusHint.length > 0) {
                TooltipBus.setStatusHint(root, hovered, root.statusHint)
            }
        }
    }

    onTooltipTextChanged: {
        if (hoverHandler.hovered) {
            TooltipBus.handleHover(root, tooltipText.length > 0, tooltipText)
        }
    }

    onStatusHintChanged: {
        if (hoverHandler.hovered) {
            TooltipBus.setStatusHint(root, statusHint.length > 0, statusHint)
        }
    }

    onVisibleChanged: {
        if (!visible) {
            TooltipBus.hideFor(root)
            TooltipBus.clearStatusHintFor(root)
        }
    }

    Component.onDestruction: {
        TooltipBus.hideFor(root)
        TooltipBus.clearStatusHintFor(root)
    }
}
