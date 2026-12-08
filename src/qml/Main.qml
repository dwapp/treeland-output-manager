// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: root
    width: 520
    height: 680
    visible: true
    title: qsTr("Display Settings")

    // 当前选中的物理屏幕（来自 display.screens，含禁用/被镜像的屏）。
    property var currentScreen: null
    property real worldScale: 0.1

    // Switch 等控件自身有 `display` 属性（AbstractButton 的图标枚举），会把
    // context property `display` 遮拦掉；这里给它取个别名，供控件内部使用。
    property var displayModule: display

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

    // ---- 逐屏镜像（COSMIC 模型） ----
    // 每个可选目标屏提供两项：让它镜像我（Project to）/ 我镜像它（Mirror）。
    function mirrorModel() {
        var model = [ { "text": qsTr("Do not mirror"), "value": "none", "peer": "" } ]
        if (!currentScreen) return model
        for (var i = 0; i < display.screens.length; i++) {
            var s = display.screens[i]
            if (s === currentScreen || !s.enable) continue
            model.push({ "text": qsTr("Project to %1").arg(s.name), "value": "project", "peer": s.name })
            model.push({ "text": qsTr("Mirror %1").arg(s.name), "value": "mirror", "peer": s.name })
        }
        return model
    }
    function indexOfMirror(model) {
        if (!currentScreen) return 0
        if (currentScreen.mirroringState === "mirror") {
            for (var i = 0; i < model.length; i++)
                if (model[i].value === "mirror" && model[i].peer === currentScreen.mirroringPeer) return i
        } else if (currentScreen.mirroringState === "project") {
            for (var j = 0; j < model.length; j++)
                if (model[j].value === "project" && model[j].peer === currentScreen.mirroringPeer) return j
        }
        return 0
    }
    function isMirrored() {
        return currentScreen && currentScreen.mirroringState === "mirror"
    }

    // 布局画布：把虚拟屏幕坐标缩放到画布坐标系。
    function layoutBounds() {
        var minX = 0, minY = 0, maxX = 0, maxY = 0
        for (var i = 0; i < display.virtualScreens.length; i++) {
            var s = display.virtualScreens[i]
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
    // 虚拟屏（可能折叠了镜像组）是否包含某个物理屏。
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

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        // ---- 多屏布局 ----
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 180
            visible: display.virtualScreens.length > 1

            Rectangle {
                id: canvas
                anchors.fill: parent
                color: palette.base
                radius: 8
                border.color: palette.mid
                border.width: 1

                Repeater {
                    id: monitorRepeater
                    model: display.virtualScreens
                    delegate: Item {
                        id: screenItem
                        // 属性名必须是 screen：DisplayModule::applySettings 通过
                        // item->property("screen") 反查 DccScreen*。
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
                            border.color: screenItem.isActive ? palette.highlight : palette.mid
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
                            font.pixelSize: 14
                            style: Text.Outline
                            styleColor: "#60000000"
                        }
                        Rectangle {
                            visible: display.primaryScreen && screen.name === display.primaryScreen.name
                            anchors.bottom: parent.bottom
                            anchors.right: parent.right
                            anchors.margins: 4
                            width: 10; height: 10; radius: 5
                            color: palette.highlight
                        }
                        MouseArea {
                            anchors.fill: parent
                            drag.target: parent
                            onPressed: {
                                screenItem.hasMove = false
                                root.worldScale = root.layoutScale(canvas.width, canvas.height)
                                root.currentScreen = screen
                            }
                            onPositionChanged: {
                                screenItem.hasMove = true
                                if (display.virtualScreens.length < 2) return
                                var items = []
                                for (var i = 0; i < monitorRepeater.count; i++)
                                    items.push(monitorRepeater.itemAt(i))
                                display.adsorptionScreen(items, screenItem, root.worldScale)
                            }
                            onReleased: {
                                if (display.virtualScreens.length < 2) return
                                // 未拖拽视为点击选中，不触发布局应用
                                if (!screenItem.hasMove) {
                                    root.currentScreen = screen
                                    return
                                }
                                var items = []
                                for (var i = 0; i < monitorRepeater.count; i++)
                                    items.push(monitorRepeater.itemAt(i))
                                display.executemultiScreenAlgo(items, screenItem, root.worldScale)
                                display.applySettings(items, root.worldScale)
                            }
                        }
                    }
                }
            }
        }

        // ---- 屏幕选择标签 ----
        Flow {
            Layout.fillWidth: true
            visible: display.screens.length > 1
            spacing: 4
            Repeater {
                model: display.screens
                delegate: Rectangle {
                    property var scr: modelData
                    property bool isSelect: root.currentScreen && root.currentScreen.name === scr.name
                    implicitWidth: nameLabel.implicitWidth + 20
                    implicitHeight: 30
                    radius: 8
                    color: isSelect ? palette.mid : "transparent"
                    opacity: scr.enable ? 1.0 : 0.5
                    Text {
                        id: nameLabel
                        anchors.centerIn: parent
                        text: scr.mirroringState === "mirror" ? scr.name + " ⟳" : scr.name
                        color: isSelect ? palette.highlight : palette.text
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.currentScreen = scr
                    }
                }
            }
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            ColumnLayout {
                width: parent.width
                spacing: 8

                // ---- 主屏 ----
                GroupBox {
                    title: qsTr("Primary Screen")
                    Layout.fillWidth: true
                    visible: display.virtualScreens.length > 1
                    RowLayout {
                        anchors.fill: parent
                        ComboBox {
                            flat: true
                            textRole: "name"
                            model: display.virtualScreens
                            currentIndex: {
                                if (!display.primaryScreen) return -1
                                for (var i = 0; i < model.length; i++)
                                    if (model[i].name === display.primaryScreen.name) return i
                                return -1
                            }
                            onActivated: {
                                if (display.primaryScreen !== currentValue)
                                    display.primaryScreen = currentValue
                            }
                        }
                    }
                }

                // ---- 当前屏参数 ----
                GroupBox {
                    title: currentScreen ? currentScreen.name : ""
                    Layout.fillWidth: true
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 8

                        // 启用开关
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                text: qsTr("Enable")
                                color: palette.text
                                Layout.fillWidth: true
                            }
                            Switch {
                                id: enableSwitch
                                checked: currentScreen ? currentScreen.enable : false
                                onToggled: {
                                    if (!currentScreen)
                                        return
                                    // 最后一块启用的屏幕不允许禁用（worker 也会再拒一次）。
                                    if (!checked) {
                                        var enabledCount = 0
                                        for (var i = 0; i < displayModule.screens.length; i++)
                                            if (displayModule.screens[i].enable)
                                                enabledCount++
                                        if (enabledCount <= 1) {
                                            checked = Qt.binding(function() { return currentScreen.enable })
                                            return
                                        }
                                    }
                                    displayModule.setScreenEnable(currentScreen, checked)
                                    // 以模型为准重建绑定，避免失败时开关状态与模型脱节。
                                    checked = Qt.binding(function() { return currentScreen ? currentScreen.enable : false })
                                }
                            }
                        }

                        // 镜像下拉（COSMIC：Don't mirror / Project to X / Mirror X）
                        RowLayout {
                            Layout.fillWidth: true
                            visible: display.screens.length > 1
                            Text {
                                text: qsTr("Mirroring")
                                color: palette.text
                                Layout.preferredWidth: 120
                            }
                            ComboBox {
                                id: mirrorCombo
                                flat: true
                                Layout.fillWidth: true
                                textRole: "text"
                                valueRole: "value"
                                model: root.mirrorModel()
                                currentIndex: root.indexOfMirror(model)
                                onActivated: {
                                    var m = model[currentIndex]
                                    if (currentScreen)
                                        display.setScreenMirroring(currentScreen, m.value, m.peer)
                                }
                            }
                        }

                        // 分辨率 / 刷新率 / 缩放 / 旋转（被镜像时隐藏）
                        GridLayout {
                            Layout.fillWidth: true
                            visible: !root.isMirrored()
                            columns: 2
                            columnSpacing: 12
                            rowSpacing: 8

                            Text { text: qsTr("Resolution"); color: palette.text }
                            ComboBox {
                                flat: true
                                Layout.fillWidth: true
                                textRole: "text"
                                valueRole: "value"
                                model: root.resolutionModel()
                                currentIndex: root.indexOfResolution(model, currentScreen ? currentScreen.currentResolution : Qt.size(0, 0))
                                onActivated: {
                                    if (currentScreen && currentScreen.currentResolution !== currentValue)
                                        currentScreen.currentResolution = currentValue
                                }
                            }

                            Text { text: qsTr("Refresh Rate"); color: palette.text }
                            ComboBox {
                                flat: true
                                Layout.fillWidth: true
                                textRole: "text"
                                valueRole: "value"
                                model: root.rateModel()
                                currentIndex: root.indexOfRate(model, currentScreen ? currentScreen.currentRate : 0)
                                onActivated: {
                                    if (currentScreen && currentScreen.currentRate !== currentValue)
                                        currentScreen.currentRate = currentValue
                                }
                            }

                            Text { text: qsTr("Scaling"); color: palette.text }
                            ComboBox {
                                flat: true
                                Layout.fillWidth: true
                                textRole: "text"
                                valueRole: "value"
                                model: root.scaleModel()
                                currentIndex: root.indexOfScale(model, currentScreen ? currentScreen.scale : 1.0)
                                onActivated: {
                                    if (currentScreen && currentScreen.scale !== currentValue)
                                        currentScreen.scale = currentValue
                                }
                            }

                            Text { text: qsTr("Rotation"); color: palette.text }
                            ComboBox {
                                flat: true
                                Layout.fillWidth: true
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
                    }
                }

                // ---- 亮度 ----
                GroupBox {
                    title: qsTr("Brightness")
                    Layout.fillWidth: true
                    visible: currentScreen && currentScreen.screenItems.length > 0
                            && currentScreen.screenItems[0].canBrightness()

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 8
                        Repeater {
                            model: currentScreen ? currentScreen.screenItems : []
                            delegate: RowLayout {
                                property var itemData: modelData
                                Slider {
                                    Layout.fillWidth: true
                                    from: display.minimumBrightness
                                    to: 1.0
                                    value: itemData.brightness
                                    onMoved: itemData.brightness = value
                                }
                                Text {
                                    text: Math.round(itemData.brightness * 100) + "%"
                                    color: palette.text
                                }
                            }
                        }
                    }
                }

                // ---- 色温 ----
                GroupBox {
                    title: qsTr("Color Temperature")
                    Layout.fillWidth: true
                    visible: display.colorTemperatureSupported
                    RowLayout {
                        anchors.fill: parent
                        Slider {
                            Layout.fillWidth: true
                            from: 0
                            to: 100
                            stepSize: 1
                            value: display.colorTemperature
                            onMoved: display.colorTemperature = value
                        }
                        Text {
                            text: Math.round(display.colorTemperature) + "%"
                            color: palette.text
                        }
                    }
                }
            }
        }
    }
}
