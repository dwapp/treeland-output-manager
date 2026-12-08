// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: root
    width: 440
    height: 650
    minimumWidth: 360
    minimumHeight: 520
    visible: true
    title: qsTr("Display")
    flags: Qt.Window | Qt.FramelessWindowHint
    color: palette.window

    // 当前选中的物理屏幕（来自 display.screens，含禁用/被镜像的屏）。
    property var currentScreen: null
    property real worldScale: 0.1

    // Switch/MenuItem 等 AbstractButton 自带 `display` 枚举属性，会把
    // context property `display` 遮拦掉；取个别名供控件内部使用。
    property var displayModule: display

    property bool compact: root.width < 420
    property real pageMargin: 20
    property real contentMaxWidth: 560

    // 强调色（原界面粉色主色）。
    readonly property color accent: "#ff5d8f"

    // ---- 派生状态 ----
    function isConnected() { return displayModule.screens.length > 0 }
    function enabledCount() {
        var n = 0
        for (var i = 0; i < displayModule.screens.length; i++)
            if (displayModule.screens[i].enable) n++
        return n
    }
    function monitorTitle() {
        if (!currentScreen) return "—"
        var m = currentScreen.model || ""
        var v = currentScreen.manufacturer || ""
        if (m && v) return v + " " + m
        return m || v || currentScreen.name
    }
    function summaryText() {
        if (!currentScreen) return "—"
        var r = currentScreen.currentResolution
        var parts = [ currentScreen.name ]
        if (r.width > 0 && r.height > 0) parts.push(r.width + "×" + r.height)
        if (currentScreen.currentRate > 0) parts.push((Math.round(currentScreen.currentRate * 10) / 10) + " Hz")
        parts.push(Math.round(currentScreen.scale * 100) + "%")
        return parts.join(" · ")
    }

    // ---- 数据模型辅助函数 ----
    function resolutionModel() {
        if (!currentScreen) return []
        var model = []
        var list = currentScreen.resolutionList
        var best = currentScreen.bestResolution
        for (var i = 0; i < list.length; i++) {
            var r = list[i]
            if (r.width === best.width && r.height === best.height)
                model.unshift({ "text": qsTr("%1×%2 (Recommended)").arg(r.width).arg(r.height), "value": r })
            else
                model.push({ "text": qsTr("%1×%2").arg(r.width).arg(r.height), "value": r })
        }
        return model
    }
    function indexOfResolution(model, size) {
        for (var i = 0; i < model.length; i++)
            if (model[i].value.width === size.width && model[i].value.height === size.height) return i
        return -1
    }
    function rateModel() {
        if (!currentScreen) return []
        var model = []
        var list = currentScreen.rateList
        var best = currentScreen.bestRate
        for (var i = 0; i < list.length; i++) {
            var r = list[i]
            var text = qsTr("%1Hz").arg((Math.round(r * 100) / 100))
            if (r === best) text = qsTr("%1Hz (Recommended)").arg((Math.round(r * 100) / 100))
            model.push({ "text": text, "value": r })
        }
        return model
    }
    function indexOfRate(model, rate) {
        for (var i = 0; i < model.length; i++)
            if (model[i].value === rate) return i
        return -1
    }
    function scaleModel() {
        var max = currentScreen ? currentScreen.maxScale : 1.0
        var consts = [1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 2.5, 2.75, 3.0]
        var model = []
        for (var i = 0; i < consts.length; i++)
            if (consts[i] <= max) model.push({ "text": qsTr("%1%").arg(Math.round(consts[i] * 100)), "value": consts[i] })
        return model
    }
    function indexOfScale(model, scale) {
        for (var i = 0; i < model.length; i++)
            if (model[i].value === scale) return i
        return -1
    }
    function rotateModel() {
        return [
            { "text": qsTr("Standard"), "value": 1 },
            { "text": qsTr("90°"), "value": 2 },
            { "text": qsTr("180°"), "value": 4 },
            { "text": qsTr("270°"), "value": 8 }
        ]
    }
    function indexOfRotate(model, rotate) {
        for (var i = 0; i < model.length; i++)
            if (model[i].value === rotate) return i
        return -1
    }

    // ---- 镜像（与 COSMIC 相同文案与模型） ----
    // 不镜像 / 投影到 X / 镜像到 X，逐屏选择，映射到 setScreenMirroring 原语。
    function mirroringModel() {
        var m = [ { "text": qsTr("Don't mirror"), "mode": "none", "peer": "" } ]
        if (!currentScreen) return m
        // currentScreen may be a physical screen (from the tabs) or a virtual
        // screen (from the layout canvas) — different DccScreen instances that
        // wrap the same monitor(s). Exclude by name/membership instead of
        // object identity, otherwise clicking the canvas would make the combo
        // offer the current screen itself as a mirror/project target.
        function isSelf(s) {
            if (s === currentScreen) return true
            if (s.name === currentScreen.name) return true
            for (var i = 0; i < currentScreen.screenItems.length; i++)
                if (currentScreen.screenItems[i].name === s.name) return true
            return false
        }
        for (var i = 0; i < displayModule.screens.length; i++) {
            var s = displayModule.screens[i]
            if (isSelf(s)) continue
            m.push({ "text": qsTr("Project to %1").arg(s.name), "mode": "project", "peer": s.name })
        }
        for (var j = 0; j < displayModule.screens.length; j++) {
            var t = displayModule.screens[j]
            if (isSelf(t)) continue
            m.push({ "text": qsTr("Mirror %1").arg(t.name), "mode": "mirror", "peer": t.name })
        }
        return m
    }
    function mirroringIndex(model) {
        if (!currentScreen) return 0
        var state = currentScreen.mirroringState
        if (state === "mirror") {
            var peer = currentScreen.mirroringPeer
            for (var i = 0; i < model.length; i++)
                if (model[i].mode === "mirror" && model[i].peer === peer) return i
        } else if (state === "project") {
            var peer2 = currentScreen.mirroringPeer
            for (var i = 0; i < model.length; i++)
                if (model[i].mode === "project" && model[i].peer === peer2) return i
        }
        return 0
    }
    function primaryName() {
        return displayModule.primaryScreen ? displayModule.primaryScreen.name : ""
    }

    // ---- 布局画布坐标换算 ----
    function layoutBounds() {
        var minX = 0, minY = 0, maxX = 0, maxY = 0
        for (var i = 0; i < displayModule.virtualScreens.length; i++) {
            var s = displayModule.virtualScreens[i]
            if (i === 0 || s.x < minX) minX = s.x
            if (i === 0 || s.y < minY) minY = s.y
            if (i === 0 || s.x + s.width > maxX) maxX = s.x + s.width
            if (i === 0 || s.y + s.height > maxY) maxY = s.y + s.height
        }
        return { minX: minX, minY: minY, w: maxX - minX, h: maxY - minY }
    }
    function layoutScale(canvasW, canvasH) {
        var b = layoutBounds()
        if (b.w <= 0 || b.h <= 0) return 0.05
        return Math.min(canvasW / b.w, canvasH / b.h) * 0.9
    }
    function screenX(s) {
        var b = layoutBounds()
        return (s.x - b.minX) * worldScale
    }
    function screenY(s) {
        var b = layoutBounds()
        return (s.y - b.minY) * worldScale
    }
    function virtualContainsScreen(vscreen, cs) {
        if (!vscreen || !cs) return false
        if (vscreen.name === cs.name) return true
        for (var i = 0; i < vscreen.screenItems.length; i++)
            if (vscreen.screenItems[i].name === cs.name) return true
        return false
    }

    Connections {
        target: display
        function onScreensChanged() {
            if (!currentScreen || display.screens.indexOf(currentScreen) < 0)
                currentScreen = display.screens.length > 0 ? display.screens[0] : null
        }
        function onVirtualScreensChanged() {
            if (!currentScreen && display.screens.length > 0)
                currentScreen = display.screens[0]
        }
    }

    // ---- 可复用：44px 设置行 ----
    component FieldRow: RowLayout {
        required property string label
        default property alias control: right.data
        spacing: 12
        Layout.fillWidth: true
        implicitHeight: 44

        Text {
            text: label
            color: palette.text
            font.pixelSize: 14
            Layout.fillWidth: true
            Layout.leftMargin: root.pageMargin
            elide: Text.ElideRight
        }
        RowLayout {
            id: right
            Layout.rightMargin: root.pageMargin
            spacing: 8
        }
    }

    component Divider: Rectangle {
        Layout.fillWidth: true
        implicitHeight: 1
        color: palette.mid
        opacity: 0.35
        Layout.leftMargin: root.pageMargin
        Layout.rightMargin: root.pageMargin
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ================= 顶部标题栏 =================
        Rectangle {
            id: header
            Layout.fillWidth: true
            implicitHeight: 44
            color: "transparent"

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton
                onPressed: root.startSystemMove()
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: root.pageMargin
                anchors.rightMargin: root.pageMargin
                spacing: 8

                Image {
                    source: "qrc:/icons/deepin/builtin/icons/dcc_nav_display_42px.svg"
                    sourceSize: Qt.size(22, 22)
                    Layout.preferredWidth: 22
                    Layout.preferredHeight: 22
                    smooth: true
                }
                Text {
                    text: qsTr("Display")
                    font.pixelSize: 15
                    font.bold: true
                    color: palette.text
                    Layout.fillWidth: true
                }
                ToolButton {
                    id: closeButton
                    implicitWidth: 28
                    implicitHeight: 28
                    flat: true
                    padding: 0
                    onClicked: root.close()
                    Accessible.name: qsTr("Close")
                    contentItem: Text {
                        text: "✕"
                        font.pixelSize: 16
                        color: palette.text
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        // ================= 内容区 =================
        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth

            Item {
                id: contentHost
                width: Math.min(scroll.availableWidth, root.contentMaxWidth)
                height: contentColumn.implicitHeight
                x: (scroll.availableWidth - width) / 2

                ColumnLayout {
                    id: contentColumn
                    width: parent.width
                    spacing: 0

                    // ===== 屏幕排列画布（标题栏正下方） =====
                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 180
                        visible: displayModule.virtualScreens.length > 1

                        Rectangle {
                            id: canvas
                            anchors.fill: parent
                            anchors.leftMargin: root.pageMargin
                            anchors.rightMargin: root.pageMargin
                            anchors.topMargin: 16
                            anchors.bottomMargin: 8
                            radius: 10
                            color: palette.base
                            border.color: palette.mid
                            border.width: 1

                            Repeater {
                                id: monitorRepeater
                                model: displayModule.virtualScreens
                                delegate: Item {
                                    id: screenItem
                                    property var screen: modelData
                                    property bool hasMove: false
                                    property bool isActive: root.virtualContainsScreen(screen, root.currentScreen)

                                    width: screen.width * root.worldScale
                                    height: screen.height * root.worldScale
                                    x: root.screenX(screen)
                                    y: root.screenY(screen)

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: 8
                                        color: "transparent"
                                        border.color: screenItem.isActive ? root.accent : palette.mid
                                        border.width: screenItem.isActive ? 2 : 1
                                        Image {
                                            anchors.fill: parent
                                            anchors.margins: 2
                                            source: screen.wallpaper.length > 0 ? "file://" + screen.wallpaper : ""
                                            fillMode: Image.PreserveAspectCrop
                                            asynchronous: true
                                            visible: status === Image.Ready
                                            mipmap: true
                                        }
                                    }
                                    Text {
                                        anchors.centerIn: parent
                                        text: screen.name
                                        color: "white"
                                        font.pixelSize: 12
                                        style: Text.Outline
                                        styleColor: "#60000000"
                                    }
                                    // 主屏幕标签（替代无说明的圆点）
                                    Rectangle {
                                        visible: root.primaryName() === screen.name
                                        anchors.bottom: parent.bottom
                                        anchors.right: parent.right
                                        anchors.margins: 4
                                        radius: 4
                                        color: root.accent
                                        implicitWidth: primaryChip.implicitWidth + 10
                                        implicitHeight: 16
                                        Text {
                                            id: primaryChip
                                            anchors.centerIn: parent
                                            text: qsTr("Primary")
                                            font.pixelSize: 10
                                            color: "white"
                                        }
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        drag.target: parent
                                        cursorShape: Qt.OpenHandCursor
                                        onPressed: {
                                            screenItem.hasMove = false
                                            root.worldScale = root.layoutScale(canvas.width, canvas.height)
                                            root.currentScreen = screen
                                        }
                                        onPositionChanged: {
                                            screenItem.hasMove = true
                                            if (displayModule.virtualScreens.length < 2) return
                                            var items = []
                                            for (var i = 0; i < monitorRepeater.count; i++)
                                                items.push(monitorRepeater.itemAt(i))
                                            displayModule.adsorptionScreen(items, screenItem, root.worldScale)
                                        }
                                        onReleased: {
                                            if (displayModule.virtualScreens.length < 2) return
                                            if (!screenItem.hasMove) {
                                                root.currentScreen = screen
                                                return
                                            }
                                            var items = []
                                            for (var i = 0; i < monitorRepeater.count; i++)
                                                items.push(monitorRepeater.itemAt(i))
                                            displayModule.executemultiScreenAlgo(items, screenItem, root.worldScale)
                                            displayModule.applySettings(items, root.worldScale)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // ===== 画布下方：提示 + 识别屏幕 =====
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: root.pageMargin
                        Layout.rightMargin: root.pageMargin
                        Layout.topMargin: 4
                        Layout.bottomMargin: 12
                        visible: displayModule.virtualScreens.length > 1
                        Text {
                            text: qsTr("Drag to rearrange")
                            font.pixelSize: 12
                            color: palette.text
                            opacity: 0.6
                            Layout.fillWidth: true
                        }
                        Text {
                            id: identifyButton
                            text: qsTr("Identify")
                            font.pixelSize: 13
                            color: root.accent
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: identifyDialog.open()
                            }
                        }
                    }

                    // ===== 显示器摘要（替代 Connected 状态卡） =====
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: root.pageMargin
                        Layout.rightMargin: root.pageMargin
                        Layout.topMargin: 8
                        Layout.bottomMargin: 16
                        spacing: 4

                        Text {
                            text: monitorTitle()
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            color: palette.text
                        }
                        Text {
                            text: summaryText()
                            font.pixelSize: 12
                            color: palette.text
                            opacity: 0.6
                        }
                    }

                    // ===== 屏幕切换标签（含被禁用的屏幕） =====
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: root.pageMargin
                        Layout.rightMargin: root.pageMargin
                        Layout.bottomMargin: 8
                        spacing: 8
                        visible: displayModule.screens.length > 1

                        Repeater {
                            id: screenTabRepeater
                            model: displayModule.screens
                            delegate: Rectangle {
                                id: screenTab
                                property var screen: modelData
                                property bool isSelect: screen === root.currentScreen
                                implicitWidth: tabLabel.implicitWidth + 20
                                implicitHeight: 30
                                radius: 8
                                color: isSelect ? root.accent : palette.base
                                border.color: isSelect ? root.accent : palette.mid
                                border.width: 1
                                opacity: screen.enable ? 1.0 : 0.5

                                Text {
                                    id: tabLabel
                                    anchors.centerIn: parent
                                    text: screen.name
                                    font.pixelSize: 13
                                    color: isSelect ? "white" : palette.text
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        if (!screenTab.isSelect)
                                            root.currentScreen = screenTab.screen
                                    }
                                }
                            }
                        }
                    }

                    // ===== 设置列表（44px 行 + 分隔线） =====
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0

                        FieldRow {
                            label: qsTr("Enable")
                            Switch {
                                id: enableSwitch
                                checked: currentScreen ? currentScreen.enable : false
                                Accessible.name: qsTr("Enable screen")
                                onToggled: {
                                    if (!currentScreen)
                                        return
                                    if (!checked) {
                                        if (enabledCount() <= 1) {
                                            checked = Qt.binding(function() { return currentScreen.enable })
                                            return
                                        }
                                    }
                                    displayModule.setScreenEnable(currentScreen, checked)
                                    checked = Qt.binding(function() { return currentScreen ? currentScreen.enable : false })
                                }
                            }
                        }
                        Divider { }

                        FieldRow {
                            label: qsTr("Mirroring")
                            visible: displayModule.screens.length > 1
                            ComboBox {
                                flat: true
                                Layout.preferredWidth: root.compact ? 150 : 190
                                textRole: "text"
                                model: root.mirroringModel()
                                currentIndex: root.mirroringIndex(model)
                                onActivated: {
                                    if (!currentScreen) return
                                    var entry = model[currentIndex]
                                    displayModule.setScreenMirroring(currentScreen, entry.mode, entry.peer)
                                }
                            }
                        }
                        Divider { visible: displayModule.screens.length > 1 }

                        FieldRow {
                            label: qsTr("Resolution")
                            visible: currentScreen && currentScreen.mirroringState !== "mirror"
                            ComboBox {
                                flat: true
                                Layout.preferredWidth: root.compact ? 150 : 190
                                textRole: "text"
                                valueRole: "value"
                                model: root.resolutionModel()
                                currentIndex: root.indexOfResolution(model, currentScreen ? currentScreen.currentResolution : Qt.size(0, 0))
                                onActivated: {
                                    if (currentScreen && currentScreen.currentResolution !== currentValue)
                                        currentScreen.currentResolution = currentValue
                                }
                            }
                        }
                        Divider { visible: currentScreen && currentScreen.mirroringState !== "mirror" }

                        FieldRow {
                            label: qsTr("Refresh Rate")
                            visible: currentScreen && currentScreen.mirroringState !== "mirror"
                            ComboBox {
                                flat: true
                                Layout.preferredWidth: root.compact ? 150 : 190
                                textRole: "text"
                                valueRole: "value"
                                model: root.rateModel()
                                currentIndex: root.indexOfRate(model, currentScreen ? currentScreen.currentRate : 0)
                                onActivated: {
                                    if (currentScreen && currentScreen.currentRate !== currentValue)
                                        currentScreen.currentRate = currentValue
                                }
                            }
                        }
                        Divider { visible: currentScreen && currentScreen.mirroringState !== "mirror" }

                        FieldRow {
                            label: qsTr("Scaling")
                            visible: currentScreen && currentScreen.mirroringState !== "mirror"
                            ComboBox {
                                flat: true
                                Layout.preferredWidth: root.compact ? 150 : 190
                                textRole: "text"
                                valueRole: "value"
                                model: root.scaleModel()
                                currentIndex: root.indexOfScale(model, currentScreen ? currentScreen.scale : 1.0)
                                onActivated: {
                                    if (currentScreen && currentScreen.scale !== currentValue)
                                        currentScreen.scale = currentValue
                                }
                            }
                        }
                        Divider { visible: currentScreen && currentScreen.mirroringState !== "mirror" }

                        FieldRow {
                            label: qsTr("Rotation")
                            visible: currentScreen && currentScreen.mirroringState !== "mirror"
                            ComboBox {
                                flat: true
                                Layout.preferredWidth: root.compact ? 150 : 190
                                textRole: "text"
                                valueRole: "value"
                                model: root.rotateModel()
                                currentIndex: root.indexOfRotate(model, currentScreen ? currentScreen.rotate : 1)
                                onActivated: {
                                    if (currentScreen && currentScreen.rotate !== currentValue)
                                        currentScreen.rotate = currentValue
                                }
                            }
                        }
                        Divider { visible: currentScreen && currentScreen.mirroringState !== "mirror" }

                        FieldRow {
                            label: qsTr("Set as Primary Screen")
                            visible: displayModule.screens.length > 1
                            Switch {
                                id: primarySwitch
                                checked: currentScreen ? primaryName() === currentScreen.name : false
                                Accessible.name: qsTr("Set as primary screen")
                                onToggled: {
                                    if (checked && currentScreen)
                                        displayModule.primaryScreen = currentScreen
                                    else
                                        checked = Qt.binding(function() { return currentScreen ? primaryName() === currentScreen.name : false })
                                }
                            }
                        }
                        Divider { visible: displayModule.screens.length > 1 }
                    }

                    // ===== 亮度（分屏，每行一个滑块） =====
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        visible: currentScreen && currentScreen.screenItems.length > 0
                                 && currentScreen.screenItems[0].canBrightness()

                        Repeater {
                            model: currentScreen ? currentScreen.screenItems : []
                            delegate: ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                property var itemData: modelData
                                FieldRow {
                                    label: qsTr("Brightness")
                                    Slider {
                                        Layout.fillWidth: true
                                        Layout.preferredWidth: root.compact ? 120 : 150
                                        from: displayModule.minimumBrightness
                                        to: 1.0
                                        value: itemData.brightness
                                        onMoved: itemData.brightness = value
                                        Accessible.name: qsTr("Brightness")
                                    }
                                    Text {
                                        text: Math.round(itemData.brightness * 100) + "%"
                                        color: palette.text
                                        Layout.preferredWidth: 40
                                        horizontalAlignment: Text.AlignRight
                                    }
                                }
                                Divider { }
                            }
                        }
                    }

                    // ===== 色温 =====
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        visible: displayModule.colorTemperatureSupported

                        FieldRow {
                            label: qsTr("Color Temperature")
                            Slider {
                                Layout.fillWidth: true
                                Layout.preferredWidth: root.compact ? 120 : 150
                                from: 0
                                to: 100
                                stepSize: 1
                                value: displayModule.colorTemperature
                                onMoved: displayModule.colorTemperature = value
                                Accessible.name: qsTr("Color temperature")
                            }
                            Text {
                                text: Math.round(displayModule.colorTemperature) + "%"
                                color: palette.text
                                Layout.preferredWidth: 40
                                horizontalAlignment: Text.AlignRight
                            }
                        }
                        Divider { }
                    }

                    Item { Layout.preferredHeight: 16 }
                }
            }
        }
    }

    // ================= 识别屏幕弹窗 =================
    Popup {
        id: identifyDialog
        modal: true
        anchors.centerIn: parent
        width: 220
        padding: 20

        ColumnLayout {
            spacing: 12
            Text {
                text: qsTr("Identify Screens")
                font.pixelSize: 15
                font.bold: true
                color: palette.text
            }
            Repeater {
                model: displayModule.virtualScreens
                delegate: Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 36
                    radius: 8
                    color: palette.base
                    border.color: root.accent
                    border.width: 1
                    Text {
                        anchors.centerIn: parent
                        text: modelData.name
                        font.pixelSize: 14
                        font.bold: true
                        color: palette.text
                    }
                }
            }
            Button {
                Layout.fillWidth: true
                implicitHeight: 40
                text: qsTr("Close")
                onClicked: identifyDialog.close()
            }
        }
    }

    // ================= 窗口缩放热区（frameless） =================
    component ResizeHandle: MouseArea {
        required property int edges
        required property int resizeCursor
        cursorShape: resizeCursor
        acceptedButtons: Qt.LeftButton
        onPressed: root.startSystemResize(edges)
    }

    ResizeHandle { edges: Qt.LeftEdge; resizeCursor: Qt.SizeHorCursor; x: 0; y: 6; width: 4; height: root.height - 12 }
    ResizeHandle { edges: Qt.RightEdge; resizeCursor: Qt.SizeHorCursor; x: root.width - 4; y: 6; width: 4; height: root.height - 12 }
    ResizeHandle { edges: Qt.TopEdge; resizeCursor: Qt.SizeVerCursor; x: 6; y: 0; width: root.width - 12; height: 4 }
    ResizeHandle { edges: Qt.BottomEdge; resizeCursor: Qt.SizeVerCursor; x: 6; y: root.height - 4; width: root.width - 12; height: 4 }
    ResizeHandle { edges: Qt.LeftEdge | Qt.TopEdge; resizeCursor: Qt.SizeFDiagCursor; x: 0; y: 0; width: 6; height: 6 }
    ResizeHandle { edges: Qt.RightEdge | Qt.TopEdge; resizeCursor: Qt.SizeBDiagCursor; x: root.width - 6; y: 0; width: 6; height: 6 }
    ResizeHandle { edges: Qt.LeftEdge | Qt.BottomEdge; resizeCursor: Qt.SizeBDiagCursor; x: 0; y: root.height - 6; width: 6; height: 6 }
    ResizeHandle { edges: Qt.RightEdge | Qt.BottomEdge; resizeCursor: Qt.SizeFDiagCursor; x: root.width - 6; y: root.height - 6; width: 6; height: 6 }

    // ================= 应用遮罩（apply 期间阻断所有操作） =================
    // Treeland 的屏幕配置修改是异步的：commit 后到 compositor 返回结果期间，
    // 用户不应再发起新修改，否则多次提交会互相覆盖。遮罩铺满窗口并拦截一切
    // 点击/拖拽，同时展示转圈，收到成功/失败后自动解除。
    Item {
        id: applyingOverlay
        anchors.fill: parent
        visible: displayModule.applying
        z: 1000

        Rectangle {
            anchors.fill: parent
            color: "#66000000"
        }

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
        }

        Rectangle {
            anchors.centerIn: parent
            width: applyingColumn.width + 48
            height: applyingColumn.height + 40
            radius: 12
            color: palette.window
            border.color: palette.mid
            border.width: 1

            Column {
                id: applyingColumn
                anchors.centerIn: parent
                spacing: 10

                BusyIndicator {
                    anchors.horizontalCenter: parent.horizontalCenter
                    running: true
                    implicitWidth: 28
                    implicitHeight: 28
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Applying…")
                    font.pixelSize: 13
                    color: palette.text
                }
            }
        }
    }
}
