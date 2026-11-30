import QtQuick
import QtQuick.Window
import RobotReplay
import RobotReplay.App 1.0

// 全平台统一自建 QML 模态日志目录选择器（替代系统原生 FileDialog）：
// - 统一无边框直角外壳 + 1px 外框 + 自绘标题栏，支持窗口自由调整大小与最大化；
// - 顶部导航栏支持后退 / 前进 / 上一级、手输路径 + Go / 回车跳转，以及 Workdir 与 COPY_LOG_HERE 两个固定快捷按钮；
// - 支持 Show Files 与 Show Hidden 复选开关（实时刷新并保持列表状态正确）；
// - 支持 Name / Type / Modified 三列展示、点击表头升/降序排序及拖拽列分隔线调整列宽。
Window {
    id: pickerWindow
    objectName: "directoryPickerWindow"

    property bool uiDebugActive: false
    property bool uiDebugShowLabels: true

    // 当前浏览状态
    property string currentPath: ""
    property string parentPath: ""
    property bool canGoUp: false
    property string selectedDirPath: ""
    property string errorMessage: ""
    property int dirCount: 0
    property int fileCount: 0
    property int totalFileCount: 0

    // 过滤与排序状态
    property bool showFiles: false
    property bool showHidden: false
    property string sortField: "name"
    property bool sortAscending: true

    // 前进 / 后退历史栈
    property var historyPaths: []
    property int historyIndex: -1
    readonly property bool canGoBack: historyIndex > 0
    readonly property bool canGoForward: historyIndex >= 0 && historyIndex < historyPaths.length - 1
    readonly property string effectiveSelectedPath: selectedDirPath.length > 0 ? selectedDirPath : currentPath

    // 三列可调列宽（随窗口尺寸安全收敛，拖拽列分隔线无跳变）
    readonly property int minNameColWidth: 180
    readonly property int minTypeColWidth: 76
    readonly property int minModifiedColWidth: 132
    property real desiredTypeColWidth: 112
    property real desiredModifiedColWidth: 164

    readonly property real tableContentWidth: Math.max(
        minNameColWidth + minTypeColWidth + minModifiedColWidth,
        tableContainer.width
    )
    readonly property real modifiedColWidth: Math.round(
        Math.max(minModifiedColWidth,
                 Math.min(desiredModifiedColWidth,
                          tableContentWidth - minNameColWidth - minTypeColWidth))
    )
    readonly property real typeColWidth: Math.round(
        Math.max(minTypeColWidth,
                 Math.min(desiredTypeColWidth,
                          tableContentWidth - minNameColWidth - modifiedColWidth))
    )
    readonly property real nameColWidth: Math.max(
        minNameColWidth,
        tableContentWidth - typeColWidth - modifiedColWidth
    )

    signal directorySelected(string path)
    signal cancelRequested()

    width: 780
    height: 520
    minimumWidth: 580
    minimumHeight: 360

    title: "Select Log Directory"
    color: Theme.bgSurface
    modality: Qt.ApplicationModal
    flags: Qt.Window | Qt.FramelessWindowHint

    ListModel {
        id: entriesModel
    }

    function applyBrowseResult(res, preserveScroll) {
        if (!res || !res.ok) {
            errorMessage = (res && res.error) ? res.error : "Failed to open directory"
            return false
        }

        const prevY = entryListView.contentY
        const prevSelected = selectedDirPath

        errorMessage = ""
        currentPath = res.currentPath
        parentPath = res.parentPath || ""
        canGoUp = Boolean(res.canGoUp)
        dirCount = res.dirCount || 0
        fileCount = res.fileCount || 0
        totalFileCount = res.totalFileCount || 0
        pathTextInput.text = currentPath
        pathTextInput.cursorPosition = pathTextInput.text.length

        entriesModel.clear()
        const list = res.entries || []
        let selectedStillExists = false
        for (let i = 0; i < list.length; ++i) {
            const item = list[i]
            entriesModel.append({
                name: item.name || "",
                path: item.path || "",
                typeLabel: item.typeLabel || "",
                modifiedText: item.modifiedText || "--",
                isDir: Boolean(item.isDir),
                isHidden: Boolean(item.isHidden)
            })
            if (prevSelected.length > 0 && item.isDir && item.path === prevSelected) {
                selectedStillExists = true
            }
        }

        selectedDirPath = selectedStillExists ? prevSelected : ""

        if (preserveScroll) {
            Qt.callLater(function() {
                const maxY = Math.max(0, entryListView.contentHeight - entryListView.height)
                entryListView.contentY = Math.max(0, Math.min(prevY, maxY))
            })
        } else {
            entryListView.positionViewAtBeginning()
        }
        return true
    }

    function navigateTo(targetPath, recordHistory) {
        const res = AppViewModel.browseDirectory(
            targetPath,
            showFiles,
            showHidden,
            sortField,
            sortAscending
        )
        if (!applyBrowseResult(res, false)) {
            return false
        }

        if (recordHistory) {
            if (historyIndex < 0 || historyPaths[historyIndex] !== currentPath) {
                let nextHistory = historyPaths.slice(0, historyIndex + 1)
                nextHistory.push(currentPath)
                historyPaths = nextHistory
                historyIndex = nextHistory.length - 1
            }
        }
        return true
    }

    function refreshCurrentDirectory() {
        if (currentPath.length === 0) {
            return
        }
        const res = AppViewModel.browseDirectory(
            currentPath,
            showFiles,
            showHidden,
            sortField,
            sortAscending
        )
        applyBrowseResult(res, true)
    }

    function goBack() {
        if (!canGoBack) {
            return
        }
        historyIndex = historyIndex - 1
        navigateTo(historyPaths[historyIndex], false)
    }

    function goForward() {
        if (!canGoForward) {
            return
        }
        historyIndex = historyIndex + 1
        navigateTo(historyPaths[historyIndex], false)
    }

    function goUp() {
        if (!canGoUp || parentPath.length === 0) {
            return
        }
        navigateTo(parentPath, true)
    }

    function goToInputPath() {
        pathTextInput.focus = false
        navigateTo(pathTextInput.text, true)
    }

    function goToWorkingDirectory() {
        pathTextInput.focus = false
        navigateTo(AppViewModel.workingDirectoryPath(), true)
    }

    function goToSharedLogDirectory() {
        pathTextInput.focus = false
        navigateTo(AppViewModel.sharedLogDirectoryPath(), true)
    }

    function toggleSort(field) {
        if (sortField === field) {
            sortAscending = !sortAscending
        } else {
            sortField = field
            sortAscending = true
        }
        refreshCurrentDirectory()
    }

    function openWithInitialPath(initialPath) {
        historyPaths = []
        historyIndex = -1
        selectedDirPath = ""
        errorMessage = ""

        let opened = false
        if (initialPath && initialPath.length > 0) {
            opened = navigateTo(initialPath, true)
        }
        if (!opened) {
            navigateTo(AppViewModel.workingDirectoryPath(), true)
        }
    }

    function confirmSelection() {
        const chosen = effectiveSelectedPath
        if (chosen.length === 0) {
            return
        }
        pickerWindow.directorySelected(chosen)
    }

    onVisibleChanged: {
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(pickerWindow.contentItem)
        pickerWindowFrame.closeContextMenu()
        if (visible) {
            AppViewModel.configureWindow(pickerWindow, false)
        } else {
            AppViewModel.restoreWindow(pickerWindow)
            AppViewModel.scheduleRepaintAllWindows()
        }
    }

    onClosing: function(closeEvent) {
        void closeEvent
        TooltipBus.hideAll()
        TooltipBus.clearStatusHintForRoot(pickerWindow.contentItem)
        pickerWindowFrame.closeContextMenu()
        if (pickerWindow.visible) {
            pickerWindow.cancelRequested()
        }
    }

    Shortcut {
        sequence: "Escape"
        context: Qt.WindowShortcut
        onActivated: pickerWindow.cancelRequested()
    }

    Shortcut {
        sequence: "Alt+Left"
        context: Qt.WindowShortcut
        enabled: pickerWindow.canGoBack
        onActivated: pickerWindow.goBack()
    }

    Shortcut {
        sequence: "Alt+Right"
        context: Qt.WindowShortcut
        enabled: pickerWindow.canGoForward
        onActivated: pickerWindow.goForward()
    }

    AppWindowFrame {
        id: pickerWindowFrame
        objectName: "directoryPickerFrame"
        anchors.fill: parent
        targetWindow: pickerWindow
        title: pickerWindow.title
        backgroundColor: Theme.bgSurface
        resizable: true
        showMaximize: true
        showClose: true
        titleBarContextMenuItems: [
            { id: "maximize", label: pickerWindowFrame.isMaximized ? "Restore" : "Maximize" },
            { id: "close", label: "Close" }
        ]
        onMaximizeRequested: AppViewModel.zoomWindow(pickerWindow)
        onCloseRequested: pickerWindow.cancelRequested()
        onContextMenuActionTriggered: function(actionId) {
            if (actionId === "maximize") {
                AppViewModel.zoomWindow(pickerWindow)
            } else if (actionId === "close") {
                pickerWindow.cancelRequested()
            }
        }

        // 1. 顶部路径导航栏（后退 / 前进 / 上级 / 当前路径输入 / Go / Workdir / COPY_LOG_HERE）
        Rectangle {
            id: navBar
            objectName: "dirPickerNavBar"
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 36
            color: Theme.bgHeader

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: Theme.borderSubtle
            }

            Row {
                id: leftNavButtons
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingMd
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                AppButton {
                    objectName: "dirPickerBackButton"
                    text: "<"
                    implicitWidth: 26
                    horizontalPadding: 4
                    enabledState: pickerWindow.canGoBack
                    tooltipText: TooltipBus.text("dir_picker.back")
                    onClicked: pickerWindow.goBack()
                }

                AppButton {
                    objectName: "dirPickerForwardButton"
                    text: ">"
                    implicitWidth: 26
                    horizontalPadding: 4
                    enabledState: pickerWindow.canGoForward
                    tooltipText: TooltipBus.text("dir_picker.forward")
                    onClicked: pickerWindow.goForward()
                }

                AppButton {
                    objectName: "dirPickerUpButton"
                    text: "Up"
                    implicitWidth: 34
                    horizontalPadding: 6
                    enabledState: pickerWindow.canGoUp
                    tooltipText: TooltipBus.text("dir_picker.up")
                    onClicked: pickerWindow.goUp()
                }
            }

            Row {
                id: rightNavButtons
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingMd
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                AppButton {
                    objectName: "dirPickerGoButton"
                    text: "Go"
                    implicitWidth: 42
                    horizontalPadding: 8
                    tooltipText: TooltipBus.text("dir_picker.go")
                    onClicked: pickerWindow.goToInputPath()
                }

                Rectangle {
                    width: 1
                    height: 16
                    anchors.verticalCenter: parent.verticalCenter
                    color: Theme.borderSubtle
                }

                AppButton {
                    objectName: "dirPickerWorkdirButton"
                    text: "Work Dir"
                    implicitWidth: 72
                    horizontalPadding: 8
                    tooltipText: TooltipBus.text("dir_picker.workdir")
                    onClicked: pickerWindow.goToWorkingDirectory()
                }

                AppButton {
                    objectName: "dirPickerSharedDirButton"
                    text: "COPY_LOG_HERE"
                    implicitWidth: 112
                    horizontalPadding: 8
                    tooltipText: TooltipBus.text("dir_picker.shared_dir")
                    onClicked: pickerWindow.goToSharedLogDirectory()
                }
            }

            Rectangle {
                id: pathInputFrame
                objectName: "dirPickerPathFrame"
                anchors.left: leftNavButtons.right
                anchors.leftMargin: Theme.spacingSm
                anchors.right: rightNavButtons.left
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                height: Theme.controlHeight
                radius: Theme.radiusSm
                color: Theme.bgBase
                border.width: 1
                border.color: pathTextInput.activeFocus ? Theme.borderAccent : Theme.borderSubtle

                TextInput {
                    id: pathTextInput
                    objectName: "dirPickerPathInput"
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    verticalAlignment: TextInput.AlignVCenter
                    selectByMouse: true
                    clip: true
                    font.family: Theme.monoFontFamily
                    font.pixelSize: Theme.fontSizeSm
                    color: Theme.textPrimary
                    selectionColor: Theme.accent
                    selectedTextColor: Theme.textOnAccent

                    Keys.onReturnPressed: pickerWindow.goToInputPath()
                    Keys.onEnterPressed: pickerWindow.goToInputPath()
                }
            }
        }

        // 2. 路径跳转错误提示条（仅出错时显示，不破坏当前列表）
        Rectangle {
            id: errorBanner
            objectName: "dirPickerErrorBanner"
            visible: pickerWindow.errorMessage.length > 0
            anchors.top: navBar.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            height: visible ? 24 : 0
            color: Theme.bgElevated

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: Theme.statusError
            }

            Text {
                anchors.fill: parent
                anchors.leftMargin: Theme.spacingMd
                anchors.rightMargin: Theme.spacingMd
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                text: pickerWindow.errorMessage
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                color: Theme.statusError
            }
        }

        // 3. 三列目录/文件表格（Name / Type / Modified，支持点击排序与列宽拖拽）
        Item {
            id: tableContainer
            objectName: "dirPickerTableContainer"
            anchors.top: errorBanner.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: footerBar.top
            clip: true

            // 表头栏
            Rectangle {
                id: tableHeader
                objectName: "dirPickerTableHeader"
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: 26
                color: Theme.bgHeader
                z: 2

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: Theme.borderSubtle
                }

                // 列头 1：Name
                Item {
                    objectName: "dirPickerHeaderName"
                    x: 0
                    y: 0
                    width: pickerWindow.nameColWidth
                    height: parent.height

                    Rectangle {
                        anchors.fill: parent
                        anchors.bottomMargin: 1
                        color: nameHeaderMouse.containsMouse ? Theme.bgHover : "transparent"
                    }

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingMd
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacingSm
                        spacing: 4

                        Text {
                            text: "Name"
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeXs
                            font.weight: Font.Medium
                            color: pickerWindow.sortField === "name" ? Theme.textPrimary : Theme.textSecondary
                        }

                        Text {
                            visible: pickerWindow.sortField === "name"
                            text: pickerWindow.sortAscending ? "▲" : "▼"
                            font.family: Theme.fontFamily
                            font.pixelSize: 9
                            anchors.verticalCenter: parent.verticalCenter
                            color: Theme.accent
                        }
                    }

                    MouseArea {
                        id: nameHeaderMouse
                        anchors.fill: parent
                        anchors.rightMargin: 3
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: pickerWindow.toggleSort("name")
                    }
                }

                // 列头 2：Type
                Item {
                    objectName: "dirPickerHeaderType"
                    x: pickerWindow.nameColWidth
                    y: 0
                    width: pickerWindow.typeColWidth
                    height: parent.height

                    Rectangle {
                        anchors.fill: parent
                        anchors.bottomMargin: 1
                        color: typeHeaderMouse.containsMouse ? Theme.bgHover : "transparent"
                    }

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingSm
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacingSm
                        spacing: 4

                        Text {
                            text: "Type"
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeXs
                            font.weight: Font.Medium
                            color: pickerWindow.sortField === "type" ? Theme.textPrimary : Theme.textSecondary
                        }

                        Text {
                            visible: pickerWindow.sortField === "type"
                            text: pickerWindow.sortAscending ? "▲" : "▼"
                            font.family: Theme.fontFamily
                            font.pixelSize: 9
                            anchors.verticalCenter: parent.verticalCenter
                            color: Theme.accent
                        }
                    }

                    MouseArea {
                        id: typeHeaderMouse
                        anchors.fill: parent
                        anchors.leftMargin: 3
                        anchors.rightMargin: 3
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: pickerWindow.toggleSort("type")
                    }
                }

                // 列头 3：Modified
                Item {
                    objectName: "dirPickerHeaderModified"
                    x: pickerWindow.nameColWidth + pickerWindow.typeColWidth
                    y: 0
                    width: pickerWindow.modifiedColWidth
                    height: parent.height

                    Rectangle {
                        anchors.fill: parent
                        anchors.bottomMargin: 1
                        color: modHeaderMouse.containsMouse ? Theme.bgHover : "transparent"
                    }

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.spacingSm
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacingSm
                        spacing: 4

                        Text {
                            text: "Modified"
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeXs
                            font.weight: Font.Medium
                            color: pickerWindow.sortField === "modified" ? Theme.textPrimary : Theme.textSecondary
                        }

                        Text {
                            visible: pickerWindow.sortField === "modified"
                            text: pickerWindow.sortAscending ? "▲" : "▼"
                            font.family: Theme.fontFamily
                            font.pixelSize: 9
                            anchors.verticalCenter: parent.verticalCenter
                            color: Theme.accent
                        }
                    }

                    MouseArea {
                        id: modHeaderMouse
                        anchors.fill: parent
                        anchors.leftMargin: 3
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: pickerWindow.toggleSort("modified")
                    }
                }
            }

            // 列表主体
            Rectangle {
                anchors.top: tableHeader.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                color: Theme.bgBase

                // 点击空白区取消单行选中（此时 Select 将选中当前目录）
                MouseArea {
                    anchors.fill: parent
                    onClicked: pickerWindow.selectedDirPath = ""
                }

                ListView {
                    id: entryListView
                    objectName: "dirPickerListView"
                    anchors.fill: parent
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: entriesModel

                    delegate: Item {
                        id: entryRow
                        objectName: "dirPickerRow_" + index
                        width: entryListView.width
                        height: 24

                        required property int index
                        required property string name
                        required property string path
                        required property string typeLabel
                        required property string modifiedText
                        required property bool isDir
                        required property bool isHidden

                        readonly property bool isSelected: isDir && pickerWindow.selectedDirPath === path

                        Rectangle {
                            anchors.fill: parent
                            color: entryRow.isSelected
                                       ? Theme.accentSoft
                                       : (rowMouse.containsMouse ? Theme.bgHover : "transparent")
                        }

                        Rectangle {
                            visible: entryRow.isSelected
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            width: 2
                            color: Theme.accent
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: Theme.borderSubtle
                            opacity: 0.35
                        }

                        // 列 1：Name（带自绘工业风文件夹 / 文件小标识）
                        Item {
                            x: 0
                            y: 0
                            width: pickerWindow.nameColWidth
                            height: parent.height
                            clip: true

                            // 极简几何图标：文件夹为实心带折耳小方盒，文件为细框文档块
                            Item {
                                id: kindGlyph
                                anchors.left: parent.left
                                anchors.leftMargin: Theme.spacingMd
                                anchors.verticalCenter: parent.verticalCenter
                                width: 14
                                height: 12
                                opacity: entryRow.isHidden ? 0.55 : 1.0

                                // 文件夹图标
                                Item {
                                    visible: entryRow.isDir
                                    anchors.fill: parent

                                    Rectangle {
                                        x: 0
                                        y: 1
                                        width: 6
                                        height: 3
                                        radius: 1
                                        color: Theme.accent
                                    }
                                    Rectangle {
                                        x: 0
                                        y: 3
                                        width: 13
                                        height: 8
                                        radius: 1
                                        color: Theme.accent
                                        border.width: 1
                                        border.color: Theme.borderAccent
                                    }
                                }

                                // 文件图标
                                Rectangle {
                                    visible: !entryRow.isDir
                                    x: 2
                                    y: 0
                                    width: 9
                                    height: 12
                                    radius: 1
                                    color: "transparent"
                                    border.width: 1
                                    border.color: Theme.textMuted

                                    Rectangle {
                                        x: 2
                                        y: 4
                                        width: 5
                                        height: 1
                                        color: Theme.textMuted
                                    }
                                    Rectangle {
                                        x: 2
                                        y: 7
                                        width: 5
                                        height: 1
                                        color: Theme.textMuted
                                    }
                                }
                            }

                            Text {
                                anchors.left: kindGlyph.right
                                anchors.leftMargin: Theme.spacingSm
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.spacingSm
                                anchors.verticalCenter: parent.verticalCenter
                                text: entryRow.name
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeSm
                                font.weight: entryRow.isDir ? Font.Medium : Font.Normal
                                color: entryRow.isDir ? Theme.textPrimary : Theme.textSecondary
                                opacity: entryRow.isHidden ? 0.72 : 1.0
                            }
                        }

                        // 列 2：Type
                        Item {
                            x: pickerWindow.nameColWidth
                            y: 0
                            width: pickerWindow.typeColWidth
                            height: parent.height
                            clip: true

                            Text {
                                anchors.left: parent.left
                                anchors.leftMargin: Theme.spacingSm
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.spacingSm
                                anchors.verticalCenter: parent.verticalCenter
                                text: entryRow.typeLabel
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeXs
                                color: Theme.textSecondary
                            }
                        }

                        // 列 3：Modified
                        Item {
                            x: pickerWindow.nameColWidth + pickerWindow.typeColWidth
                            y: 0
                            width: pickerWindow.modifiedColWidth
                            height: parent.height
                            clip: true

                            Text {
                                anchors.left: parent.left
                                anchors.leftMargin: Theme.spacingSm
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.spacingMd
                                anchors.verticalCenter: parent.verticalCenter
                                text: entryRow.modifiedText
                                elide: Text.ElideRight
                                font.family: Theme.monoFontFamily
                                font.pixelSize: Theme.fontSizeXs
                                color: Theme.textSecondary
                            }
                        }

                        MouseArea {
                            id: rowMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: entryRow.isDir ? Qt.PointingHandCursor : Qt.ArrowCursor

                            onClicked: {
                                if (entryRow.isDir) {
                                    pickerWindow.selectedDirPath = entryRow.path
                                } else {
                                    pickerWindow.selectedDirPath = ""
                                }
                            }

                            onDoubleClicked: {
                                if (entryRow.isDir) {
                                    pickerWindow.navigateTo(entryRow.path, true)
                                }
                            }
                        }
                    }
                }

                // 空目录提示
                Text {
                    visible: entriesModel.count === 0
                    anchors.centerIn: parent
                    text: (!pickerWindow.showFiles && pickerWindow.totalFileCount > 0)
                              ? "No subdirectories (enable 'Show Files' to view " + pickerWindow.totalFileCount + " files)"
                              : "Empty directory"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    color: Theme.textMuted
                }

                // 轻量自绘右侧滚动条指示器
                Rectangle {
                    visible: entryListView.contentHeight > entryListView.height + 1
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    width: 4
                    radius: 2
                    color: Theme.borderStrong
                    opacity: 0.7
                    y: entryListView.contentHeight > 0
                           ? Math.max(2, (entryListView.contentY / entryListView.contentHeight) * parent.height)
                           : 0
                    height: entryListView.contentHeight > 0
                                ? Math.max(20, (entryListView.height / entryListView.contentHeight) * parent.height - 4)
                                : 0
                }
            }

            // 贯穿表头与列表的列分隔线 + 可拖拽调整列宽手柄（Name | Type）
            Item {
                id: splitterNameType
                objectName: "dirPickerColSplitterNameType"
                x: Math.round(pickerWindow.nameColWidth) - 3
                y: 0
                width: 6
                height: parent.height
                z: 4

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 1
                    height: parent.height
                    color: (splitterNameTypeMouse.containsMouse || splitterNameTypeMouse.pressed)
                               ? Theme.borderAccent
                               : Theme.borderSubtle
                }

                MouseArea {
                    id: splitterNameTypeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SplitHCursor

                    property real startX: 0
                    property real startTypeWidth: 0

                    onPressed: function(mouse) {
                        startX = splitterNameType.mapToItem(tableContainer, mouse.x, 0).x
                        startTypeWidth = pickerWindow.typeColWidth
                    }

                    onPositionChanged: function(mouse) {
                        if (!pressed) {
                            return
                        }
                        const curX = splitterNameType.mapToItem(tableContainer, mouse.x, 0).x
                        const dx = curX - startX
                        const maxTypeW = Math.max(
                            pickerWindow.minTypeColWidth,
                            pickerWindow.tableContentWidth - pickerWindow.minNameColWidth - pickerWindow.modifiedColWidth
                        )
                        pickerWindow.desiredTypeColWidth = Math.max(
                            pickerWindow.minTypeColWidth,
                            Math.min(maxTypeW, startTypeWidth - dx)
                        )
                    }
                }
            }

            // 贯穿表头与列表的列分隔线 + 可拖拽调整列宽手柄（Type | Modified）
            Item {
                id: splitterTypeMod
                objectName: "dirPickerColSplitterTypeMod"
                x: Math.round(pickerWindow.nameColWidth + pickerWindow.typeColWidth) - 3
                y: 0
                width: 6
                height: parent.height
                z: 4

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 1
                    height: parent.height
                    color: (splitterTypeModMouse.containsMouse || splitterTypeModMouse.pressed)
                               ? Theme.borderAccent
                               : Theme.borderSubtle
                }

                MouseArea {
                    id: splitterTypeModMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SplitHCursor

                    property real startX: 0
                    property real startTypeWidth: 0
                    property real startModWidth: 0

                    onPressed: function(mouse) {
                        startX = splitterTypeMod.mapToItem(tableContainer, mouse.x, 0).x
                        startTypeWidth = pickerWindow.typeColWidth
                        startModWidth = pickerWindow.modifiedColWidth
                    }

                    onPositionChanged: function(mouse) {
                        if (!pressed) {
                            return
                        }
                        const curX = splitterTypeMod.mapToItem(tableContainer, mouse.x, 0).x
                        const dx = curX - startX
                        const minDx = pickerWindow.minTypeColWidth - startTypeWidth
                        const maxDx = startModWidth - pickerWindow.minModifiedColWidth
                        const clampedDx = Math.max(minDx, Math.min(maxDx, dx))
                        pickerWindow.desiredTypeColWidth = startTypeWidth + clampedDx
                        pickerWindow.desiredModifiedColWidth = startModWidth - clampedDx
                    }
                }
            }
        }

        // 4. 底部操作栏（左侧 Show Files / Show Hidden 复选框，右侧 Cancel / Select）
        Rectangle {
            id: footerBar
            objectName: "dirPickerFooterBar"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 40
            color: Theme.bgHeader

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: 1
                color: Theme.borderSubtle
            }

            Row {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingSm
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingSm

                AppToggle {
                    objectName: "dirPickerShowFilesToggle"
                    label: "Show Files"
                    implicitWidth: 96
                    checked: pickerWindow.showFiles
                    tooltipText: TooltipBus.text("dir_picker.show_files")
                    onToggled: function(nextChecked) {
                        pickerWindow.showFiles = nextChecked
                        pickerWindow.refreshCurrentDirectory()
                    }
                }

                AppToggle {
                    objectName: "dirPickerShowHiddenToggle"
                    label: "Show Hidden"
                    implicitWidth: 112
                    checked: pickerWindow.showHidden
                    tooltipText: TooltipBus.text("dir_picker.show_hidden")
                    onToggled: function(nextChecked) {
                        pickerWindow.showHidden = nextChecked
                        pickerWindow.refreshCurrentDirectory()
                    }
                }
            }

            Row {
                id: footerActions
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingMd
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingSm

                AppButton {
                    objectName: "dirPickerCancelButton"
                    text: "Cancel"
                    implicitWidth: 74
                    onClicked: pickerWindow.cancelRequested()
                }

                AppButton {
                    objectName: "dirPickerSelectButton"
                    text: "Select"
                    implicitWidth: 80
                    primary: true
                    enabledState: pickerWindow.effectiveSelectedPath.length > 0
                    onClicked: pickerWindow.confirmSelection()
                }
            }
        }
    }

    // 独立窗口内点击穿透悬浮提示层
    AppTooltipLayer {
        anchors.fill: parent
    }

    // 独立模态窗口 UI 布局调试覆盖层（仅点击穿透展示框线，不阻塞交互）
    UiDebugOverlay {
        id: pickerUiDebugOverlay
        objectName: "directoryPickerUiDebugOverlay"
        anchors.fill: parent
        visible: pickerWindow.uiDebugActive && pickerWindow.visible
        showLabels: pickerWindow.uiDebugShowLabels
        z: 1000
        frames: {
            void pickerWindow.width
            void pickerWindow.height
            void pickerWindow.visible
            void pickerWindow.errorMessage
            if (!pickerWindow.uiDebugActive || !pickerWindow.visible) {
                return []
            }
            const targets = [
                { id: "dirPickerNavBar", label: "Navigation Bar", item: navBar, color: "#00C8FF" },
                { id: "dirPickerTableContainer", label: "Directory Table", item: tableContainer, color: "#FFB703" },
                { id: "dirPickerFooterBar", label: "Action Footer", item: footerBar, color: "#B565FF" }
            ]
            let out = []
            for (let i = 0; i < targets.length; ++i) {
                const t = targets[i]
                if (!t.item || !t.item.visible || t.item.width <= 0 || t.item.height <= 0) {
                    continue
                }
                const pt = t.item.mapToItem(pickerWindow.contentItem, 0, 0)
                out.push({
                    elemId: t.id,
                    label: t.label,
                    color: t.color,
                    x: pt.x,
                    y: pt.y,
                    width: t.item.width,
                    height: t.item.height
                })
            }
            return out
        }
    }
}
