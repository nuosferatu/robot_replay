import QtQuick

// 紧凑工业风格自建按钮：硬朗 1px 边框、2px 微角、支持纯文字、纯图标或图标+文字。
Item {
    id: root

    property string text: ""
    property string iconSource: ""
    property int iconSize: Theme.iconSizeSm
    property bool borderless: false
    property bool showBorderlessBackground: true
    property color activeForegroundColor: Theme.accent
    property bool active: false
    property bool primary: false
    property bool enabledState: true
    property int horizontalPadding: Theme.spacingMd
    property int fontSize: Theme.fontSizeSm
    property int minWidth: Theme.buttonMinWidth
    property string tooltipText: ""
    property string statusHint: ""

    signal clicked()

    implicitHeight: (text.length === 0 && iconSource.length > 0)
                        ? Math.max(Theme.controlHeight, iconSize + 4)
                        : Theme.controlHeight
    implicitWidth: {
        if (text.length === 0 && iconSource.length > 0) {
            return Math.max(Theme.controlHeight, iconSize + 4)
        }
        return Math.max(root.minWidth, contentRow.implicitWidth + horizontalPadding * 2)
    }

    readonly property color foregroundColor: {
        if (!root.enabledState) {
            return Theme.textMuted
        }
        return root.primary ? Theme.textOnAccent : Theme.textPrimary
    }

    // 图标遵循全项目统一规则：可用默认白(深色)/黑(浅色)或指定语义色，不可用为灰；悬浮与按下叠加灰阶遮罩
    readonly property color iconBaseColor: {
        if (!root.enabledState) {
            return Theme.iconDisabled
        }
        if (root.borderless) {
            return root.active ? root.activeForegroundColor : Theme.iconDefault
        }
        return root.primary ? Theme.textOnAccent : Theme.iconDefault
    }

    readonly property color iconOverlay: {
        if (!root.enabledState) {
            return "transparent"
        }
        if (mouseArea.pressed) {
            return Theme.iconPressedOverlay
        }
        if ((!root.borderless || !root.showBorderlessBackground) && mouseArea.containsMouse) {
            return Theme.iconHoverOverlay
        }
        return "transparent"
    }

    // 无形状按钮交互背景（常态透明，悬浮呈灰色高亮，按下呈加深按压态；showBorderlessBackground=false 时始终无形状）
    Rectangle {
        visible: root.borderless && root.showBorderlessBackground
        anchors.fill: parent
        radius: Theme.radiusSm + 1
        color: {
            if (!root.enabledState) {
                return "transparent"
            }
            if (mouseArea.pressed) {
                return Theme.isLight
                           ? Qt.rgba(0.10, 0.14, 0.20, 0.18)
                           : Qt.rgba(0.0, 0.0, 0.0, 0.28)
            }
            if (mouseArea.containsMouse) {
                return Theme.isLight
                           ? Qt.rgba(0.10, 0.14, 0.20, 0.09)
                           : Qt.rgba(0.85, 0.88, 0.94, 0.12)
            }
            return "transparent"
        }
        border.width: (root.enabledState && mouseArea.pressed) ? 1 : 0
        border.color: Theme.isLight
                          ? Qt.rgba(0.0, 0.0, 0.0, 0.10)
                          : Qt.rgba(1.0, 1.0, 1.0, 0.08)
    }

    Rectangle {
        visible: !root.borderless
        anchors.fill: parent
        radius: Theme.radiusSm

        color: {
            if (!root.enabledState) {
                return Theme.bgSurface
            }
            if (mouseArea.pressed) {
                return root.primary ? Theme.accent : Theme.bgPressed
            }
            if (root.primary) {
                return mouseArea.containsMouse ? Theme.accentHover : Theme.accent
            }
            if (root.active) {
                return mouseArea.containsMouse ? Theme.accentSoftHover : Theme.accentSoft
            }
            return mouseArea.containsMouse ? Theme.bgHover : Theme.bgElevated
        }

        border.width: 1
        border.color: {
            if (root.primary || root.active) {
                return Theme.borderAccent
            }
            return (root.enabledState && mouseArea.containsMouse) ? Theme.borderStrong : Theme.borderSubtle
        }
    }

    Row {
        id: contentRow
        anchors.centerIn: parent
        spacing: (root.iconSource.length > 0 && root.text.length > 0) ? Theme.spacingXs : 0
        scale: (root.borderless && root.enabledState && mouseArea.pressed) ? 0.92 : 1.0

        AppIcon {
            visible: root.iconSource.length > 0
            anchors.verticalCenter: parent.verticalCenter
            width: root.iconSize
            height: root.iconSize
            source: root.iconSource
            color: root.iconBaseColor
            overlayColor: root.iconOverlay
        }

        Text {
            id: label
            visible: root.text.length > 0
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            font.family: Theme.fontFamily
            font.pixelSize: root.fontSize
            font.weight: (root.primary || root.active) ? Font.Medium : Font.Normal
            color: root.foregroundColor
        }
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: root.enabledState ? Qt.PointingHandCursor : Qt.ArrowCursor

        onContainsMouseChanged: {
            TooltipBus.handleHover(root, containsMouse, root.tooltipText)
            TooltipBus.setStatusHint(root, containsMouse, root.statusHint)
        }
        onPressed: TooltipBus.hideAll()
        onClicked: {
            if (root.enabledState) {
                root.clicked()
            }
        }
    }

    onTooltipTextChanged: {
        if (mouseArea.containsMouse) {
            TooltipBus.handleHover(root, true, tooltipText)
        }
    }
    onStatusHintChanged: {
        if (mouseArea.containsMouse) {
            TooltipBus.setStatusHint(root, true, statusHint)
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
