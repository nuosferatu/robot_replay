import QtQuick

// 通用、完全点击穿透的 UI 布局调试叠加层组件：
// - 供各独立原生模态窗口（Preferences / Configuration / Unsaved Changes 等）直接挂载使用；
// - enabled 恒为 false 且内部不包含任何 MouseArea，绝不拦截任何鼠标/滚轮/键盘交互；
// - 仅在 active 为真时自动递归采集目标子树与附加弹出层中的可见布局元素并绘制 1px 线框与可选尺寸角标。
Item {
    id: overlayRoot

    property bool active: false
    property bool showLabels: true
    property Item targetRoot: null
    property var extraRoots: []
    property int refreshIntervalMs: 120
    property var frameColors: [
        "#FF4D6D", "#00C8FF", "#FFB703", "#39E58C", "#B565FF", "#FF7B00"
    ]
    property var frames: []

    enabled: false
    z: 999
    visible: active && frames.length > 0

    function isEffectivelyVisible(item) {
        let cur = item
        while (cur) {
            if (!cur.visible || cur.opacity <= 0) {
                return false
            }
            cur = cur.parent
        }
        return true
    }

    function shortText(raw) {
        if (!raw) {
            return ""
        }
        const trimmed = raw.toString().replace(/\s+/g, " ").trim()
        if (trimmed.length <= 18) {
            return trimmed
        }
        return trimmed.slice(0, 16) + ".."
    }

    function inspectSubtree(item, outList) {
        if (!item || !item.visible || item.opacity <= 0) {
            return
        }
        if (item.objectName && item.objectName.indexOf("uiDebugSkip") === 0) {
            return
        }

        const typeStr = item.toString()
        if (typeStr.indexOf("MouseArea") >= 0 ||
            typeStr.indexOf("Repeater") >= 0 ||
            typeStr.indexOf("HoverHandler") >= 0 ||
            typeStr.indexOf("AppTooltip") >= 0 ||
            typeStr.indexOf("TintedIconItem") >= 0) {
            return
        }

        const w = Math.round(item.width || 0)
        const h = Math.round(item.height || 0)
        const hasArea = (w > 2 && h > 2)

        // 1) 原子控件直接作为叶节点框出，不再下钻其内部装饰元素，保持视图清晰
        if (typeStr.indexOf("AppButton") >= 0) {
            if (hasArea) {
                const lbl = item.text ? ("Btn: " + shortText(item.text)) : (item.objectName || "Button")
                outList.push({ item: item, label: lbl })
            }
            return
        }
        if (typeStr.indexOf("AppDropdown") >= 0) {
            if (hasArea) {
                outList.push({ item: item, label: item.objectName || "Dropdown" })
            }
            return
        }
        if (typeStr.indexOf("AppTextField") >= 0) {
            if (hasArea) {
                outList.push({ item: item, label: item.objectName || "TextField" })
            }
            return
        }
        if (typeStr.indexOf("AppToggle") >= 0) {
            if (hasArea) {
                const lbl = item.label ? ("Toggle: " + shortText(item.label)) : (item.objectName || "Toggle")
                outList.push({ item: item, label: lbl })
            }
            return
        }
        if (typeStr.indexOf("AppSliderInput") >= 0) {
            if (hasArea) {
                outList.push({ item: item, label: item.objectName || "SliderInput" })
            }
            return
        }
        if (typeStr.indexOf("AppPopupMenu") >= 0) {
            if (hasArea) {
                outList.push({ item: item, label: "Popup Menu" })
                if (item.menuColumnItem && item.menuColumnItem.children) {
                    const rows = item.menuColumnItem.children
                    for (let r = 0; r < rows.length; ++r) {
                        const row = rows[r]
                        if (row && row.objectName === "popupMenuItemRow" &&
                            row.visible && row.width > 2 && row.height > 2) {
                            outList.push({
                                item: row,
                                label: "Item: " + shortText(row.itemLabel || "")
                            })
                            if (row.deleteButtonItem && row.deleteButtonItem.visible &&
                                row.deleteButtonItem.width > 2 && row.deleteButtonItem.height > 2) {
                                outList.push({ item: row.deleteButtonItem, label: "Delete Btn" })
                            }
                        }
                    }
                }
            }
            return
        }

        // 2) 文本节点框出文字区域后即停止下钻
        if (typeStr.indexOf("QQuickText") >= 0) {
            if (hasArea) {
                const lbl = item.text ? shortText(item.text) : (item.objectName || "Text")
                outList.push({ item: item, label: lbl })
            }
            return
        }

        // 3) 显式命名的结构容器或自定义控件（如复选框、分组行、内容区）框出并继续遍历子节点
        if (hasArea && item.objectName && item.objectName.length > 0) {
            outList.push({ item: item, label: item.objectName })
        }

        if (item.children) {
            for (let i = 0; i < item.children.length; ++i) {
                inspectSubtree(item.children[i], outList)
            }
        }
    }

    function refreshFrames() {
        if (!active) {
            if (frames.length > 0) {
                frames = []
            }
            return
        }

        let collected = []
        if (targetRoot) {
            inspectSubtree(targetRoot, collected)
        }
        if (extraRoots && extraRoots.length > 0) {
            for (let i = 0; i < extraRoots.length; ++i) {
                if (extraRoots[i]) {
                    inspectSubtree(extraRoots[i], collected)
                }
            }
        }

        let nextFrames = []
        for (let i = 0; i < collected.length; ++i) {
            const entry = collected[i]
            const target = entry.item
            if (!target || !isEffectivelyVisible(target)) {
                continue
            }
            const w = Math.round(target.width)
            const h = Math.round(target.height)
            if (w <= 0 || h <= 0) {
                continue
            }
            const pt = target.mapToItem(overlayRoot, 0, 0)
            nextFrames.push({
                label: entry.label,
                color: frameColors[i % frameColors.length],
                x: Math.round(pt.x),
                y: Math.round(pt.y),
                w: w,
                h: h
            })
        }
        frames = nextFrames
    }

    function scheduleRefresh() {
        Qt.callLater(refreshFrames)
    }

    onActiveChanged: scheduleRefresh()
    onTargetRootChanged: scheduleRefresh()
    onExtraRootsChanged: scheduleRefresh()
    Component.onCompleted: scheduleRefresh()

    Timer {
        interval: overlayRoot.refreshIntervalMs
        repeat: true
        running: overlayRoot.active
        onTriggered: overlayRoot.refreshFrames()
    }

    Repeater {
        model: overlayRoot.frames

        Item {
            required property var modelData
            required property int index
            x: modelData.x
            y: modelData.y
            width: modelData.w
            height: modelData.h
            z: index + 1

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

            Rectangle {
                id: tagBadge
                objectName: "uiDebugTagBadge"
                visible: overlayRoot.showLabels
                width: Math.min(overlayRoot.width, tagText.implicitWidth + 6)
                height: 13
                readonly property real desiredGlobalX: modelData.x
                readonly property real clampedGlobalX: Math.max(
                    0, Math.min(overlayRoot.width - width, desiredGlobalX)
                )
                readonly property real desiredGlobalY: (modelData.y >= height)
                                                           ? (modelData.y - height)
                                                           : modelData.y
                readonly property real clampedGlobalY: Math.max(
                    0, Math.min(overlayRoot.height - height, desiredGlobalY)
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
