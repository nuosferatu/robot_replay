pragma Singleton
import QtQuick

// 工业软件全局设计变量单例：
// 坚持中性灰阶为主、颜色只承载明确语义、紧凑高信息密度与硬朗 1px 分隔线。
QtObject {
    // 当前是否处于亮色主题（由主窗口单向绑定核心状态）
    property bool isLight: false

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

    // 字体配置：优先使用随软件绑定的字体，加载失败时回退至系统默认字体
    property string bundledUiFont: ""
    property string bundledMonoFont: ""

    readonly property string fontFamily: bundledUiFont.length > 0
                                             ? bundledUiFont
                                             : (Qt.platform.os === "osx"
                                                    ? "Helvetica Neue"
                                                    : (Qt.platform.os === "windows" ? "Segoe UI" : "Sans Serif"))
    readonly property string monoFontFamily: bundledMonoFont.length > 0
                                                 ? bundledMonoFont
                                                 : (Qt.platform.os === "osx"
                                                        ? "Menlo"
                                                        : (Qt.platform.os === "windows" ? "Consolas" : "Monospace"))
    readonly property int fontSizeXs: 11
    readonly property int fontSizeSm: 12
    readonly property int fontSizeMd: 12
    readonly property int fontSizeLg: 13

    // 紧凑工业几何尺寸：极小微角/直角，最大化有效信息显示面积
    readonly property int radiusSm: 2
    readonly property int radiusMd: 2
    readonly property int spacingXs: 4
    readonly property int spacingSm: 6
    readonly property int spacingMd: 10
    readonly property int spacingLg: 14
    readonly property int controlHeight: 24
    readonly property int toolbarHeight: 34
    readonly property int titleBarHeight: 28
    readonly property int panelHeaderHeight: 28
    readonly property int statusBarHeight: 22
}
