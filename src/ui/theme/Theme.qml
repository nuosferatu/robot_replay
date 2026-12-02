pragma Singleton
import QtQuick

// 工业软件全局设计变量单例：
// 坚持中性灰阶为主、颜色只承载明确语义、紧凑高信息密度与硬朗 1px 分隔线。
QtObject {
    // 当前是否处于亮色主题（由主窗口单向绑定核心状态）
    property bool isLight: false

    // 当前全局布局密度（"compact" | "comfortable"，由主窗口单向绑定核心状态）
    property string density: "compact"
    readonly property bool isComfortable: density === "comfortable"

    // 当前全局界面缩放比（1.0 | 1.25 | 1.5，由主窗口单向绑定核心状态）
    property real uiScale: 1.0
    function dp(value) {
        return Math.max(1, Math.round(value * uiScale))
    }

    // 布局密度预设表：所有几何尺寸与间距集中在此定义，业务组件只消费下方语义化 Token，零条件分支耦合
    readonly property var _densityPresets: ({
        compact: {
            fontSizeXs: 11,
            fontSizeSm: 12,
            fontSizeMd: 12,
            fontSizeLg: 13,
            radiusSm: 2,
            radiusMd: 2,
            spacingXs: 4,
            spacingSm: 6,
            spacingMd: 10,
            spacingLg: 14,
            controlHeight: 24,
            rowHeight: 24,
            cardHeaderHeight: 28,
            menuItemHeight: 24,
            menuItemPadV: 8,
            directoryBarHeight: 38,
            toolbarHeight: 34,
            panelHeaderHeight: 28,
            statusBarHeight: 22,
            settingsStatusBarHeight: 80,
            playbackBarHeight: 116,
            playbackControlRowHeight: 62,
            timelineHeight: 38,
            radioFramePadding: 3,
            radioItemSpacing: 2,
            buttonMinWidth: 54,
            dropdownMinWidth: 100,
            workspaceDropdownWidth: 152,
            fieldMinWidth: 120,
            fieldPadH: 6,
            sliderInputWidth: 42,
            statusMiddleWidth: 168,
            iconSizeXs: 12,
            iconSizeSm: 14,
            iconSizeMd: 16,
            iconSizeLg: 19,
            playIconSize: 48,
            playbackIconSize: 28,
            dropdownArrowSize: 11,
            badgeHeight: 16,
            badgeFontSize: 10,
            checkboxSize: 12,
            labelColWidth: 84,
            settingsRowWidth: 420,
            settingsOptionWidth: 113,
            configRowWidth: 440,
            configControlWidth: 188,
            trackHeaderHeight: 34,
            trackRulerHeight: 26,
            trackTopicRowHeight: 26,
            tracksGroupDropdownWidth: 92,
            tracksGroupDropdownHeight: 24,
            tracksLeftPaneWidth: 270,
            tracksMinLeftPaneWidth: 230,
            minLeftPanelWidth: 280,
            minRightPanelWidth: 400,
            minDetachedPanelWidth: 400
        },
        comfortable: {
            fontSizeXs: 13,
            fontSizeSm: 14,
            fontSizeMd: 14,
            fontSizeLg: 15,
            radiusSm: 3,
            radiusMd: 3,
            spacingXs: 6,
            spacingSm: 10,
            spacingMd: 14,
            spacingLg: 20,
            controlHeight: 34,
            rowHeight: 34,
            cardHeaderHeight: 36,
            menuItemHeight: 34,
            menuItemPadV: 14,
            directoryBarHeight: 48,
            toolbarHeight: 46,
            panelHeaderHeight: 38,
            statusBarHeight: 32,
            settingsStatusBarHeight: 100,
            playbackBarHeight: 144,
            playbackControlRowHeight: 78,
            timelineHeight: 48,
            radioFramePadding: 4,
            radioItemSpacing: 5,
            buttonMinWidth: 72,
            dropdownMinWidth: 130,
            workspaceDropdownWidth: 180,
            fieldMinWidth: 150,
            fieldPadH: 10,
            sliderInputWidth: 54,
            statusMiddleWidth: 210,
            iconSizeXs: 14,
            iconSizeSm: 18,
            iconSizeMd: 20,
            iconSizeLg: 24,
            playIconSize: 58,
            playbackIconSize: 34,
            dropdownArrowSize: 13,
            badgeHeight: 22,
            badgeFontSize: 12,
            checkboxSize: 16,
            labelColWidth: 108,
            settingsRowWidth: 510,
            settingsOptionWidth: 146,
            configRowWidth: 530,
            configControlWidth: 232,
            trackHeaderHeight: 42,
            trackRulerHeight: 34,
            trackTopicRowHeight: 36,
            tracksGroupDropdownWidth: 132,
            tracksGroupDropdownHeight: 30,
            tracksLeftPaneWidth: 350,
            tracksMinLeftPaneWidth: 280,
            minLeftPanelWidth: 350,
            minRightPanelWidth: 500,
            minDetachedPanelWidth: 500
        }
    })
    readonly property var _m: _densityPresets[density] || _densityPresets.compact

    // 中性工业灰阶表面色板（按功能层级区分明度，避免花哨色调）
    readonly property color bgBase: isLight ? "#D7DBE0" : "#1B1D20"
    readonly property color bgSurface: isLight ? "#E6E9ED" : "#23262A"
    readonly property color bgHeader: isLight ? "#DCE0E6" : "#2A2D32"
    readonly property color bgElevated: isLight ? "#F2F4F7" : "#2D3137"
    readonly property color bgHover: isLight ? "#CFD6E0" : "#363B42"
    readonly property color bgPressed: isLight ? "#C1CAD6" : "#1F2226"

    // 硬朗 1px 分割线与控件边框
    readonly property color borderSubtle: isLight ? "#BCC3CD" : "#383C44"
    readonly property color borderStrong: isLight ? "#9AA3B0" : "#4E5460"
    readonly property color borderAccent: isLight ? "#245EC7" : "#4A85D8"

    // 清晰分级的文字对比度
    readonly property color textPrimary: isLight ? "#1B1F24" : "#DCDEE3"
    readonly property color textSecondary: isLight ? "#454D59" : "#9BA1AC"
    readonly property color textMuted: isLight ? "#6B7482" : "#6E7480"
    readonly property color textOnAccent: "#FFFFFF"

    // 全项目统一图标语义色与灰阶遮罩（深色默认白、浅色默认黑；禁用/悬浮/按下统一呈现不同程度灰阶）
    readonly property color iconDefault: isLight ? "#14171C" : "#F2F4F7"
    readonly property color iconDisabled: isLight ? "#9DA5B1" : "#565C66"
    readonly property color iconHoverOverlay: isLight
                                                  ? Qt.rgba(0.54, 0.57, 0.62, 0.42)
                                                  : Qt.rgba(0.42, 0.46, 0.52, 0.42)
    readonly property color iconPressedOverlay: isLight
                                                    ? Qt.rgba(0.50, 0.53, 0.58, 0.62)
                                                    : Qt.rgba(0.32, 0.36, 0.42, 0.62)

    // 极度克制的语义色（仅用于激活指示与真实告警级别）
    readonly property color accent: isLight ? "#245EC7" : "#4A85D8"
    readonly property color accentHover: isLight ? "#1D4FA8" : "#5A92E0"
    readonly property color accentSoft: isLight ? "#D0DDF2" : "#2B3A50"
    readonly property color accentSoftHover: isLight ? "#C0D2EE" : "#334661"
    readonly property color statusInfo: isLight ? "#2E8B57" : "#4FA373"
    readonly property color statusWarn: isLight ? "#C27D12" : "#D69A32"
    readonly property color statusError: isLight ? "#C83737" : "#D9534F"

    // 字体配置：全平台统一强制使用随软件绑定的开源字体（不回退系统字体）
    property string bundledUiFont: "Noto Sans SC"
    property string bundledMonoFont: "Maple Mono CN"
    property int uiFontSize: 12
    property int monoFontSize: 12
    readonly property int uiFontSizeDelta: uiFontSize - 12
    readonly property int monoFontSizeDelta: monoFontSize - 12

    function uiFontPx(basePx) {
        return Math.max(6, dp(Math.max(6, basePx + uiFontSizeDelta)))
    }

    function monoFontPx(basePx) {
        return Math.max(6, dp(Math.max(6, basePx + monoFontSizeDelta)))
    }

    readonly property string fontFamily: bundledUiFont.length > 0 ? bundledUiFont : "Noto Sans SC"
    readonly property string monoFontFamily: bundledMonoFont.length > 0 ? bundledMonoFont : "Maple Mono CN"
    readonly property int fontSizeMicro: uiFontPx(9)
    readonly property int fontSizeTiny: uiFontPx(10)
    readonly property int fontSizeXs: uiFontPx(_m.fontSizeXs)
    readonly property int fontSizeSm: uiFontPx(_m.fontSizeSm)
    readonly property int fontSizeMd: uiFontPx(_m.fontSizeMd)
    readonly property int fontSizeLg: uiFontPx(_m.fontSizeLg)
    readonly property int monoFontSizeMicro: monoFontPx(9)
    readonly property int monoFontSizeTiny: monoFontPx(10)
    readonly property int monoFontSizeXs: monoFontPx(_m.fontSizeXs)
    readonly property int monoFontSizeSm: monoFontPx(_m.fontSizeSm)
    readonly property int monoFontSizeMd: monoFontPx(_m.fontSizeMd)
    readonly property int monoFontSizeLg: monoFontPx(_m.fontSizeLg)

    // 布局几何尺寸语义 Token（随 density 与 uiScale 实时热切换）
    readonly property int radiusSm: dp(_m.radiusSm)
    readonly property int radiusMd: dp(_m.radiusMd)
    readonly property int spacingXs: dp(_m.spacingXs)
    readonly property int spacingSm: dp(_m.spacingSm)
    readonly property int spacingMd: dp(_m.spacingMd)
    readonly property int spacingLg: dp(_m.spacingLg)
    readonly property int controlHeight: Math.max(dp(_m.controlHeight), fontSizeSm + dp(8))
    readonly property int rowHeight: Math.max(dp(_m.rowHeight), fontSizeSm + dp(8))
    readonly property int cardHeaderHeight: dp(_m.cardHeaderHeight)
    readonly property int menuItemHeight: Math.max(dp(_m.menuItemHeight), fontSizeSm + dp(8))
    readonly property int menuItemPadV: dp(_m.menuItemPadV)
    readonly property int directoryBarHeight: dp(_m.directoryBarHeight)
    readonly property int toolbarHeight: dp(_m.toolbarHeight)
    readonly property int panelHeaderHeight: dp(_m.panelHeaderHeight)
    readonly property int statusBarHeight: dp(_m.statusBarHeight)
    readonly property int settingsStatusBarHeight: dp(_m.settingsStatusBarHeight)
    readonly property int playbackBarHeight: dp(_m.playbackBarHeight)
    readonly property int playbackControlRowHeight: dp(_m.playbackControlRowHeight)
    readonly property int timelineHeight: dp(_m.timelineHeight)
    readonly property int radioFramePadding: dp(_m.radioFramePadding)
    readonly property int radioItemSpacing: dp(_m.radioItemSpacing)
    readonly property int buttonMinWidth: dp(_m.buttonMinWidth)
    readonly property int dropdownMinWidth: dp(_m.dropdownMinWidth)
    readonly property int workspaceDropdownWidth: dp(_m.workspaceDropdownWidth)
    readonly property int fieldMinWidth: dp(_m.fieldMinWidth)
    readonly property int fieldPadH: dp(_m.fieldPadH)
    readonly property int sliderInputWidth: dp(_m.sliderInputWidth)
    readonly property int statusMiddleWidth: dp(_m.statusMiddleWidth)
    readonly property int iconSizeXs: dp(_m.iconSizeXs)
    readonly property int iconSizeSm: dp(_m.iconSizeSm)
    readonly property int iconSizeMd: dp(_m.iconSizeMd)
    readonly property int iconSizeLg: dp(_m.iconSizeLg)
    readonly property int playIconSize: dp(_m.playIconSize)
    readonly property int playbackIconSize: dp(_m.playbackIconSize)
    readonly property int dropdownArrowSize: dp(_m.dropdownArrowSize)
    readonly property int badgeHeight: dp(_m.badgeHeight)
    readonly property int badgeFontSize: uiFontPx(_m.badgeFontSize)
    readonly property int checkboxSize: dp(_m.checkboxSize)
    readonly property int labelColWidth: dp(_m.labelColWidth)
    readonly property int settingsRowWidth: dp(_m.settingsRowWidth)
    readonly property int settingsOptionWidth: dp(_m.settingsOptionWidth)
    readonly property int configRowWidth: dp(_m.configRowWidth)
    readonly property int configControlWidth: dp(_m.configControlWidth)
    readonly property int trackHeaderHeight: dp(_m.trackHeaderHeight)
    readonly property int trackRulerHeight: dp(_m.trackRulerHeight)
    readonly property int trackTopicRowHeight: dp(_m.trackTopicRowHeight)
    readonly property int tracksGroupDropdownWidth: dp(_m.tracksGroupDropdownWidth)
    readonly property int tracksGroupDropdownHeight: dp(_m.tracksGroupDropdownHeight)
    readonly property int tracksLeftPaneWidth: dp(_m.tracksLeftPaneWidth)
    readonly property int tracksMinLeftPaneWidth: dp(_m.tracksMinLeftPaneWidth)
    readonly property int minLeftPanelWidth: dp(_m.minLeftPanelWidth)
    readonly property int minRightPanelWidth: dp(_m.minRightPanelWidth)
    readonly property int minDetachedPanelWidth: dp(_m.minDetachedPanelWidth)
}
