import QtQuick

// 统一单选互斥按钮组组件：
// - 外层自带浅色微凹外轮廓（1px 细边框 + 2px 内边距），直观标识整组选项的互斥关系；
// - 支持横向（horizontal）、纵向（vertical）以及自动换行流式（wrap: true）三种布局形态；
// - 支持纯字符串数组 ["a", "b"] 或富对象数组 [{ value, label, objectName, tooltip, statusHint, enabled, width }]；
// - 横向支持 equalWidth 等宽平分父容器，纵向自动按 itemWidth 或最长选项等宽对齐；
// - 不使用 Loader，保证所有子按钮都挂在 QObject 对象树下，完全兼容 findChild 与自动化 UI 测试。
Item {
    id: root

    property var options: []
    property var currentValue: ""
    property string orientation: "horizontal"  // "horizontal" | "vertical"
    property bool wrap: false
    property bool equalWidth: false
    property int itemWidth: 0
    property int minItemWidth: 32
    property int horizontalPadding: Theme.spacingSm
    property int fontSize: Theme.fontSizeSm
    property int spacing: Theme.radioItemSpacing
    property int framePadding: Theme.radioFramePadding
    property bool showFrame: true
    property bool enabledState: true
    property string tooltipText: ""
    property string statusHint: ""

    signal selected(string value)

    property int verticalAutoWidth: 54

    readonly property int pad: showFrame ? framePadding : 0
    // 单行横向模式内缩按钮高度以保证整个 Radio 组总高严格等于 Theme.controlHeight，与输入框/下拉框齐平
    readonly property int itemHeight: (!wrap && orientation === "horizontal")
                                          ? Math.max(18, Theme.controlHeight - pad * 2)
                                          : Theme.controlHeight

    implicitWidth: (root.wrap ? flowContainer.implicitWidth : gridContainer.implicitWidth) + pad * 2
    implicitHeight: (root.wrap ? flowContainer.implicitHeight : gridContainer.implicitHeight) + pad * 2

    function optionValue(opt) {
        if (opt !== null && typeof opt === "object") {
            return opt.value !== undefined ? String(opt.value) : ""
        }
        return (opt !== undefined && opt !== null) ? String(opt) : ""
    }

    function optionLabel(opt) {
        if (opt !== null && typeof opt === "object") {
            return opt.label !== undefined ? String(opt.label) : optionValue(opt)
        }
        return optionValue(opt)
    }

    function optionField(opt, key, fallback) {
        if (opt !== null && typeof opt === "object" && opt[key] !== undefined) {
            return opt[key]
        }
        return fallback
    }

    function recomputeVerticalAutoWidth() {
        if (root.orientation !== "vertical" || root.itemWidth > 0) {
            return
        }
        const list = root.options || []
        let maxW = root.minItemWidth
        for (let i = 0; i < list.length; ++i) {
            const explicitW = Number(optionField(list[i], "width", 0))
            if (explicitW > maxW) {
                maxW = explicitW
            }
            labelMeasure.text = optionLabel(list[i])
            const naturalW = Math.ceil(labelMeasure.advanceWidth) + root.horizontalPadding * 2 + 4
            if (naturalW > maxW) {
                maxW = naturalW
            }
        }
        if (root.verticalAutoWidth !== maxW) {
            root.verticalAutoWidth = maxW
        }
    }

    Component.onCompleted: recomputeVerticalAutoWidth()
    onOptionsChanged: recomputeVerticalAutoWidth()
    onOrientationChanged: recomputeVerticalAutoWidth()
    onFontSizeChanged: recomputeVerticalAutoWidth()
    onHorizontalPaddingChanged: recomputeVerticalAutoWidth()
    onMinItemWidthChanged: recomputeVerticalAutoWidth()

    TextMetrics {
        id: labelMeasure
        font.family: Theme.fontFamily
        font.pixelSize: root.fontSize
        font.weight: Font.Medium
    }

    function resolveHorizontalEqualWidth(idx) {
        const list = root.options || []
        const count = Math.max(1, list.length)
        const totalGap = root.spacing * (count - 1)
        const avail = Math.max(0, Math.round(root.width) - root.pad * 2 - totalGap)
        const baseW = Math.max(18, Math.floor(avail / count))
        const rem = Math.max(0, avail - baseW * count)
        return baseW + (idx < rem ? 1 : 0)
    }

    // 统一浅色外轮廓容器（微凹底色 + 1px 浅边框）
    Rectangle {
        id: groupFrame
        visible: root.showFrame
        anchors.fill: parent
        radius: Theme.radiusSm + 1
        color: Theme.isLight ? Qt.rgba(0.75, 0.78, 0.83, 0.45) : Qt.rgba(0.08, 0.09, 0.11, 0.55)
        border.width: 1
        border.color: Theme.borderSubtle
    }

    // 非换行模式（horizontal / vertical）
    Grid {
        id: gridContainer
        visible: !root.wrap
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.leftMargin: root.pad
        anchors.topMargin: root.pad
        columns: root.orientation === "vertical"
                     ? 1
                     : Math.max(1, (root.options || []).length)
        rowSpacing: root.spacing
        columnSpacing: root.spacing

        Repeater {
            model: root.wrap ? [] : (root.options || [])

            AppButton {
                required property var modelData
                required property int index

                readonly property string optVal: root.optionValue(modelData)
                readonly property int optExplicitW: Number(root.optionField(modelData, "width", 0))
                readonly property bool useCustomWidth: optExplicitW > 0 ||
                                                       root.itemWidth > 0 ||
                                                       root.equalWidth ||
                                                       root.orientation === "vertical"
                readonly property int resolvedW: {
                    if (optExplicitW > 0) {
                        return optExplicitW
                    }
                    if (root.itemWidth > 0) {
                        return root.itemWidth
                    }
                    if (root.orientation === "vertical") {
                        return root.equalWidth && root.width > 0
                                   ? Math.max(20, Math.round(root.width) - root.pad * 2)
                                   : root.verticalAutoWidth
                    }
                    if (root.equalWidth && root.width > 0) {
                        return root.resolveHorizontalEqualWidth(index)
                    }
                    return 0
                }

                objectName: String(root.optionField(modelData, "objectName", ""))
                text: root.optionLabel(modelData)
                fontSize: root.fontSize
                horizontalPadding: root.horizontalPadding
                minWidth: root.minItemWidth
                width: useCustomWidth ? resolvedW : implicitWidth
                height: root.itemHeight
                implicitHeight: root.itemHeight
                active: root.currentValue !== undefined &&
                        root.currentValue !== null &&
                        String(root.currentValue) === optVal
                enabledState: root.enabledState && Boolean(root.optionField(modelData, "enabled", true))
                tooltipText: String(root.optionField(modelData, "tooltip", ""))
                statusHint: String(root.optionField(modelData, "statusHint", root.statusHint))
                onClicked: root.selected(optVal)
            }
        }
    }

    // 自动换行流式模式（wrap: true）
    Flow {
        id: flowContainer
        visible: root.wrap
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.leftMargin: root.pad
        anchors.topMargin: root.pad
        width: Math.max(0, root.width - root.pad * 2)
        spacing: root.spacing

        Repeater {
            model: root.wrap ? (root.options || []) : []

            AppButton {
                required property var modelData
                required property int index

                readonly property string optVal: root.optionValue(modelData)
                readonly property int optExplicitW: Number(root.optionField(modelData, "width", 0))

                objectName: String(root.optionField(modelData, "objectName", ""))
                text: root.optionLabel(modelData)
                fontSize: root.fontSize
                horizontalPadding: root.horizontalPadding
                minWidth: root.minItemWidth
                width: optExplicitW > 0
                           ? optExplicitW
                           : (root.itemWidth > 0 ? root.itemWidth : implicitWidth)
                height: root.itemHeight
                implicitHeight: root.itemHeight
                active: root.currentValue !== undefined &&
                        root.currentValue !== null &&
                        String(root.currentValue) === optVal
                enabledState: root.enabledState && Boolean(root.optionField(modelData, "enabled", true))
                tooltipText: String(root.optionField(modelData, "tooltip", ""))
                statusHint: String(root.optionField(modelData, "statusHint", root.statusHint))
                onClicked: root.selected(optVal)
            }
        }
    }
}
