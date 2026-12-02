import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 工业风模态偏好设置窗口（标准原生系统窗体）：
// - 固定尺寸，底部内置 3 行实时状态栏展示当前悬浮设置项的完整说明；
// - 每行设置项名称在左、可选项目在右。
Window {
    id: settingsWindow
    objectName: "settingsWindow"

    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    readonly property int contentPadding: Theme.spacingMd
    readonly property int rowWidth: Theme.settingsRowWidth
    readonly property int rowHeight: Math.max(Theme.controlHeight, Theme.cardHeaderHeight + 2)
    readonly property int themeOptionWidth: Theme.settingsOptionWidth
    readonly property int iconOptionWidth: Theme.settingsOptionWidth
    readonly property int defaultControlColWidth: settingsWindow.themeOptionWidth * 2 + Theme.radioItemSpacing + Theme.radioFramePadding * 2
    property real customLabelRatio: -1
    readonly property int minLabelColWidth: Theme.dp(72)
    readonly property int minControlColWidth: Theme.dp(150)
    readonly property int maxLabelColWidth: Math.max(minLabelColWidth, rowWidth - minControlColWidth)
    readonly property int labelColWidth: Math.max(
        minLabelColWidth,
        Math.min(
            maxLabelColWidth,
            customLabelRatio >= 0
                ? Math.round(rowWidth * customLabelRatio)
                : (rowWidth - defaultControlColWidth)
        )
    )
    readonly property int controlColWidth: Math.max(minControlColWidth, rowWidth - labelColWidth)
    readonly property int fontSizeDropdownWidth: Math.min(
        Theme.dp(Theme.isComfortable ? 72 : 58),
        Math.max(Theme.dp(48), Math.floor(controlColWidth * 0.34))
    )
    readonly property int fontDropdownWidth: Math.max(
        Theme.dp(80),
        controlColWidth - fontSizeDropdownWidth - Theme.spacingXs
    )
    readonly property int statusBarHeight: Theme.settingsStatusBarHeight
    readonly property int targetWidth: rowWidth + contentPadding * 2
    readonly property int targetHeight: contentColumn.implicitHeight + contentPadding * 2 + statusBarHeight

    readonly property var uiFontItems: [
        { id: "sarasa_ui_sc", label: "Sarasa UI SC" },
        { id: "ibm_plex_sans_sc", label: "IBM Plex Sans SC" },
        { id: "glow_sans_sc", label: "Glow Sans SC" },
        { id: "noto_sans_sc", label: "Noto Sans SC" }
    ]
    readonly property var monoFontItems: [
        { id: "maple_mono_cn", label: "Maple Mono CN" },
        { id: "sarasa_mono_sc", label: "Sarasa Mono SC" }
    ]
    readonly property var fontSizeOptions: ["9", "10", "11", "12", "13", "14", "15", "16", "18", "20"]

    function fontLabelById(items, fontId) {
        for (let i = 0; i < items.length; ++i) {
            if (items[i].id === fontId) {
                return items[i].label
            }
        }
        return items.length > 0 ? items[0].label : ""
    }

    function fontIdByLabel(items, label) {
        for (let i = 0; i < items.length; ++i) {
            if (items[i].label === label) {
                return items[i].id
            }
        }
        return items.length > 0 ? items[0].id : ""
    }

    function fontLabels(items) {
        const list = []
        for (let i = 0; i < items.length; ++i) {
            list.push(items[i].label)
        }
        return list
    }

    function closeAllDropdowns(exceptDropdown) {
        if (uiFontDropdown !== exceptDropdown) {
            uiFontDropdown.expanded = false
        }
        if (uiFontSizeDropdown !== exceptDropdown) {
            uiFontSizeDropdown.expanded = false
        }
        if (monoFontDropdown !== exceptDropdown) {
            monoFontDropdown.expanded = false
        }
        if (monoFontSizeDropdown !== exceptDropdown) {
            monoFontSizeDropdown.expanded = false
        }
    }

    width: targetWidth
    height: targetHeight
    minimumWidth: targetWidth
    minimumHeight: targetHeight
    maximumWidth: targetWidth
    maximumHeight: targetHeight

    title: I18n.tr("pref.title")
    color: Theme.bgSurface
    modality: Qt.ApplicationModal
    flags: Qt.Dialog
    visible: AppViewModel.settingsWindowOpen

    onVisibleChanged: {
        closeAllDropdowns()
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(settingsWindow.contentItem)
    }

    onClosing: function(closeEvent) {
        void closeEvent
        closeAllDropdowns()
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(settingsWindow.contentItem)
        if (AppViewModel.settingsWindowOpen) {
            AppViewModel.setSettingsWindowOpen(false)
        }
    }

    Item {
        id: settingsWindowRoot
        anchors.fill: parent

        // 点击窗口空白处收起已展开的字体下拉列表
        MouseArea {
            anchors.fill: parent
            z: 0
            acceptedButtons: Qt.LeftButton
            onPressed: settingsWindow.closeAllDropdowns()
        }

        Column {
            id: contentColumn
            objectName: "settingsContent"
            z: (uiFontDropdown.expanded || uiFontSizeDropdown.expanded ||
                monoFontDropdown.expanded || monoFontSizeDropdown.expanded) ? 10 : 1
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: settingsWindow.contentPadding
            spacing: Theme.spacingSm

        // 设置项 1：界面语言（English / 简体中文）
        Item {
            objectName: "settingsRowLanguage"
            width: parent.width
            height: settingsWindow.rowHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.language_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.language")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppRadioGroup {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.controlColWidth
                equalWidth: true
                currentValue: AppViewModel.language
                options: [
                    {
                        value: "en",
                        label: "English",
                        objectName: "prefLanguageEn",
                        statusHint: TooltipBus.text("preferences.language_en")
                    },
                    {
                        value: "zh_CN",
                        label: "简体中文",
                        objectName: "prefLanguageZhCn",
                        statusHint: TooltipBus.text("preferences.language_zh_cn")
                    }
                ]
                onSelected: function(val) { AppViewModel.setLanguage(val) }
            }
        }

        // 设置项 2：主题模式（左标签，右可选项：Dark / Light）
        Item {
            objectName: "settingsRowTheme"
            width: parent.width
            height: settingsWindow.rowHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.theme_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.theme")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppRadioGroup {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.controlColWidth
                equalWidth: true
                currentValue: AppViewModel.themeMode
                options: [
                    {
                        value: "dark",
                        label: I18n.tr("pref.theme_dark"),
                        statusHint: TooltipBus.text("preferences.theme_dark")
                    },
                    {
                        value: "light",
                        label: I18n.tr("pref.theme_light"),
                        statusHint: TooltipBus.text("preferences.theme_light")
                    }
                ]
                onSelected: function(val) { AppViewModel.setTheme(val) }
            }
        }

        // 设置项 3：界面布局密度（Compact 紧凑 / Comfortable 宽松）
        Item {
            objectName: "settingsRowLayoutDensity"
            width: parent.width
            height: settingsWindow.rowHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.layout_density_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.layout_density")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppRadioGroup {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.controlColWidth
                equalWidth: true
                currentValue: AppViewModel.layoutDensity
                options: [
                    {
                        value: "compact",
                        label: I18n.tr("pref.layout_compact"),
                        objectName: "prefLayoutDensityCompact",
                        statusHint: TooltipBus.text("preferences.layout_density_compact")
                    },
                    {
                        value: "comfortable",
                        label: I18n.tr("pref.layout_comfortable"),
                        objectName: "prefLayoutDensityComfortable",
                        statusHint: TooltipBus.text("preferences.layout_density_comfortable")
                    }
                ]
                onSelected: function(val) { AppViewModel.setLayoutDensity(val) }
            }
        }

        // 设置项 3.5：界面缩放比（100% / 125% / 150%）
        Item {
            objectName: "settingsRowUiScale"
            width: parent.width
            height: settingsWindow.rowHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.ui_scale_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.ui_scale")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppRadioGroup {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.controlColWidth
                equalWidth: true
                currentValue: AppViewModel.uiScale
                options: [
                    {
                        value: "100%",
                        label: "100%",
                        objectName: "prefUiScale100",
                        statusHint: TooltipBus.text("preferences.ui_scale_100")
                    },
                    {
                        value: "125%",
                        label: "125%",
                        objectName: "prefUiScale125",
                        statusHint: TooltipBus.text("preferences.ui_scale_125")
                    },
                    {
                        value: "150%",
                        label: "150%",
                        objectName: "prefUiScale150",
                        statusHint: TooltipBus.text("preferences.ui_scale_150")
                    }
                ]
                onSelected: function(val) { AppViewModel.setUiScale(val) }
            }
        }

        // 设置项 4：应用图标风格（左标签，右可选项）
        Item {
            objectName: "settingsRowAppIcon"
            width: parent.width
            height: settingsWindow.rowHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.app_icon_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.app_icon")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppRadioGroup {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.controlColWidth
                equalWidth: true
                currentValue: AppViewModel.iconStyle
                options: [
                    {
                        value: "rounded",
                        label: I18n.tr("pref.icon_rounded"),
                        statusHint: TooltipBus.text("preferences.app_icon_rounded")
                    },
                    {
                        value: "borderless",
                        label: I18n.tr("pref.icon_borderless"),
                        statusHint: TooltipBus.text("preferences.app_icon_borderless")
                    }
                ]
                onSelected: function(val) { AppViewModel.setIconStyle(val) }
            }
        }

        // 设置项 5：工作区存在未保存变更时，切换工作区或关闭窗口是否弹窗提示（默认关闭）
        Item {
            objectName: "settingsRowUnsavedPrompt"
            width: parent.width
            height: settingsWindow.rowHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.unsaved_prompt_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.unsaved_prompt")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppRadioGroup {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.controlColWidth
                equalWidth: true
                currentValue: AppViewModel.confirmUnsavedWorkspace ? "on" : "off"
                options: [
                    {
                        value: "off",
                        label: I18n.tr("common.off"),
                        objectName: "prefUnsavedPromptOff",
                        statusHint: TooltipBus.text("preferences.unsaved_prompt_off")
                    },
                    {
                        value: "on",
                        label: I18n.tr("common.on"),
                        objectName: "prefUnsavedPromptOn",
                        statusHint: TooltipBus.text("preferences.unsaved_prompt_on")
                    }
                ]
                onSelected: function(val) { AppViewModel.setConfirmUnsavedWorkspace(val === "on") }
            }
        }

        // 设置项 6：异步增量数据加载模式（Full Speed 全速加载 / Adaptive 自适应按需加载）
        Item {
            objectName: "settingsRowAsyncLoadMode"
            width: parent.width
            height: settingsWindow.rowHeight

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.async_load_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.async_loading")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppRadioGroup {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.controlColWidth
                equalWidth: true
                currentValue: AppViewModel.asyncLoadMode
                options: [
                    {
                        value: "full_speed",
                        label: I18n.tr("pref.async_full_speed"),
                        objectName: "prefAsyncLoadFullSpeed",
                        statusHint: TooltipBus.text("preferences.async_load_full_speed")
                    },
                    {
                        value: "adaptive",
                        label: I18n.tr("pref.async_adaptive"),
                        objectName: "prefAsyncLoadAdaptive",
                        statusHint: TooltipBus.text("preferences.async_load_adaptive")
                    }
                ]
                onSelected: function(val) { AppViewModel.setAsyncLoadMode(val) }
            }
        }

        // 设置项 7：非等宽字体（字体族 + 字号下拉列表选择）
        Item {
            objectName: "settingsRowUiFont"
            width: parent.width
            height: settingsWindow.rowHeight
            z: (uiFontDropdown.expanded || uiFontSizeDropdown.expanded) ? 100 : 1

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.ui_font_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.ui_font")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppDropdown {
                id: uiFontDropdown
                objectName: "prefUiFontDropdown"
                anchors.right: uiFontSizeDropdown.left
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.fontDropdownWidth
                options: settingsWindow.fontLabels(settingsWindow.uiFontItems)
                currentValue: settingsWindow.fontLabelById(settingsWindow.uiFontItems,
                                                           AppViewModel.uiFont)
                statusHint: TooltipBus.text("preferences.ui_font_label")
                onExpandedChanged: {
                    if (expanded) {
                        settingsWindow.closeAllDropdowns(uiFontDropdown)
                    }
                }
                onToggleRequested: {
                    const nextExpanded = !expanded
                    settingsWindow.closeAllDropdowns(uiFontDropdown)
                    expanded = nextExpanded
                }
                onOptionSelected: function(label) {
                    AppViewModel.setUiFont(
                        settingsWindow.fontIdByLabel(settingsWindow.uiFontItems, label))
                }
            }

            AppDropdown {
                id: uiFontSizeDropdown
                objectName: "prefUiFontSizeDropdown"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.fontSizeDropdownWidth
                openUpward: true
                maxPopupHeight: Theme.dp(Theme.isComfortable ? 240 : 196)
                options: settingsWindow.fontSizeOptions
                currentValue: String(AppViewModel.uiFontSize)
                statusHint: TooltipBus.text("preferences.ui_font_size")
                onExpandedChanged: {
                    if (expanded) {
                        settingsWindow.closeAllDropdowns(uiFontSizeDropdown)
                    }
                }
                onToggleRequested: {
                    const nextExpanded = !expanded
                    settingsWindow.closeAllDropdowns(uiFontSizeDropdown)
                    expanded = nextExpanded
                }
                onOptionSelected: function(sizeText) {
                    const parsed = parseInt(sizeText, 10)
                    if (!isNaN(parsed)) {
                        AppViewModel.setUiFontSize(parsed)
                    }
                }
            }
        }

        // 设置项 8：等宽字体（字体族 + 字号下拉列表选择）
        Item {
            objectName: "settingsRowMonoFont"
            width: parent.width
            height: settingsWindow.rowHeight
            z: (monoFontDropdown.expanded || monoFontSizeDropdown.expanded) ? 100 : 1

            AppTooltipArea {
                statusHint: TooltipBus.text("preferences.mono_font_label")
            }

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, settingsWindow.labelColWidth - Theme.spacingSm)
                elide: Text.ElideRight
                text: I18n.tr("pref.mono_font")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                color: Theme.textPrimary
            }

            AppDropdown {
                id: monoFontDropdown
                objectName: "prefMonoFontDropdown"
                anchors.right: monoFontSizeDropdown.left
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.fontDropdownWidth
                options: settingsWindow.fontLabels(settingsWindow.monoFontItems)
                currentValue: settingsWindow.fontLabelById(settingsWindow.monoFontItems,
                                                           AppViewModel.monoFont)
                statusHint: TooltipBus.text("preferences.mono_font_label")
                onExpandedChanged: {
                    if (expanded) {
                        settingsWindow.closeAllDropdowns(monoFontDropdown)
                    }
                }
                onToggleRequested: {
                    const nextExpanded = !expanded
                    settingsWindow.closeAllDropdowns(monoFontDropdown)
                    expanded = nextExpanded
                }
                onOptionSelected: function(label) {
                    AppViewModel.setMonoFont(
                        settingsWindow.fontIdByLabel(settingsWindow.monoFontItems, label))
                }
            }

            AppDropdown {
                id: monoFontSizeDropdown
                objectName: "prefMonoFontSizeDropdown"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: settingsWindow.fontSizeDropdownWidth
                openUpward: true
                maxPopupHeight: Theme.dp(Theme.isComfortable ? 240 : 196)
                options: settingsWindow.fontSizeOptions
                currentValue: String(AppViewModel.monoFontSize)
                statusHint: TooltipBus.text("preferences.mono_font_size")
                onExpandedChanged: {
                    if (expanded) {
                        settingsWindow.closeAllDropdowns(monoFontSizeDropdown)
                    }
                }
                onToggleRequested: {
                    const nextExpanded = !expanded
                    settingsWindow.closeAllDropdowns(monoFontSizeDropdown)
                    expanded = nextExpanded
                }
                onOptionSelected: function(sizeText) {
                    const parsed = parseInt(sizeText, 10)
                    if (!isNaN(parsed)) {
                        AppViewModel.setMonoFontSize(parsed)
                    }
                }
            }
        }
    }

    // 贯穿整个设置区域的可调整隐藏分割线（平时透明，悬停/拖拽显示 3px 蓝色高亮 + 6px 热区）
    Item {
        id: settingsLabelDivider
        objectName: "settingsLabelDivider"
        x: contentColumn.x + settingsWindow.labelColWidth - Math.max(3, Math.floor(Theme.spacingSm / 2))
        anchors.top: parent.top
        anchors.bottom: settingsStatusBar.top
        width: 1
        z: 5

        Rectangle {
            objectName: "settingsLabelDividerHighlight"
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: (settingsLabelDividerMouse.containsMouse || settingsLabelDividerMouse.pressed) ? 3 : 1
            color: (settingsLabelDividerMouse.containsMouse || settingsLabelDividerMouse.pressed)
                       ? Theme.borderAccent
                       : "transparent"
        }

        MouseArea {
            id: settingsLabelDividerMouse
            objectName: "settingsLabelDividerMouse"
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
                settingsWindow.closeAllDropdowns()
                TooltipBus.hideAll()
                pressLocalX = mapToItem(contentColumn, mouse.x, 0).x
                startLabelWidth = settingsWindow.labelColWidth
            }

            onPositionChanged: function(mouse) {
                if (!pressed) {
                    return
                }
                const curX = mapToItem(contentColumn, mouse.x, 0).x
                const nextWidth = Math.max(
                    settingsWindow.minLabelColWidth,
                    Math.min(settingsWindow.maxLabelColWidth, Math.round(startLabelWidth + (curX - pressLocalX)))
                )
                settingsWindow.customLabelRatio = nextWidth / Math.max(1, settingsWindow.rowWidth)
            }
        }
    }

    // 底部 4 行实时详细说明状态栏（0ms 响应鼠标悬浮）
    Rectangle {
        id: settingsStatusBar
        objectName: "settingsStatusBar"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: settingsWindow.statusBarHeight
        color: Theme.bgHeader

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.borderSubtle
        }

        readonly property string liveHint: TooltipBus.statusHintFor(settingsWindow.contentItem)

        Text {
            id: settingsStatusText
            objectName: "settingsStatusText"
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingMd
            anchors.rightMargin: Theme.spacingMd
            anchors.topMargin: Theme.spacingSm
            anchors.bottomMargin: Theme.spacingSm
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            lineHeight: 1.35
            text: settingsStatusBar.liveHint.length > 0
                      ? settingsStatusBar.liveHint
                      : TooltipBus.text("preferences.default_hint")
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
            color: settingsStatusBar.liveHint.length > 0
                       ? Theme.textPrimary
                       : Theme.textMuted
        }
    }
    }

    // 独立窗口内点击穿透悬浮提示层
    AppTooltipLayer {
        anchors.fill: parent
    }

    // 独立窗口内点击穿透 UI 布局调试叠加层
    UiDebugOverlay {
        id: settingsUiDebugOverlay
        objectName: "settingsUiDebugOverlay"
        anchors.fill: parent
        active: settingsWindow.visible && settingsWindow.uiDebugActive
        showLabels: settingsWindow.uiDebugShowLabels
        targetRoot: contentColumn
    }
}
