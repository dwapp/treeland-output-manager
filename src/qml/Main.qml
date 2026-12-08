// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.deepin.dtk 1.0 as D

ApplicationWindow {
    id: root
    width: 520
    height: 680
    visible: true
    title: qsTr("Display Settings")

    property var currentScreen: null
    property bool isExtendMode: display.displayMode === "EXTEND"
    property real worldScale: 0.1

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
    function modeModel() {
        var model = [
            { "text": qsTr("Duplicate"), "value": "MERGE" },
            { "text": qsTr("Extend"), "value": "EXTEND" }
        ]
        for (var i = 0; i < display.screens.length; i++)
            model.push({ "text": qsTr("Only on %1").arg(display.screens[i].name), "value": display.screens[i].name })
        return model
    }
    function indexOfMode(model, mode) {
        for (var i = 0; i < model.length; i++)
            if (model[i].value === mode) return i
        return -1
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

    Connections {
        target: display
        function onVirtualScreensChanged() {
            if (!currentScreen || display.virtualScreens.indexOf(currentScreen) < 0)
                currentScreen = display.virtualScreens.length > 0 ? display.virtualScreens[0] : null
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

                        width: screen.width * root.worldScale
                        height: screen.height * root.worldScale
                        x: root.screenX(screen)
                        y: root.screenY(screen)

                        Rectangle {
                            anchors.fill: parent
                            radius: 8
                            color: "transparent"
                            border.color: screen === root.currentScreen ? palette.highlight : palette.mid
                            border.width: screen === root.currentScreen ? 2 : 1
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
            visible: display.virtualScreens.length > 1
            spacing: 4
            Repeater {
                model: display.virtualScreens
                delegate: Rectangle {
                    property var scr: modelData
                    property bool isSelect: root.currentScreen && root.currentScreen.name === scr.name
                    implicitWidth: nameLabel.implicitWidth + 20
                    implicitHeight: 30
                    radius: 8
                    color: isSelect ? palette.mid : "transparent"
                    Text {
                        id: nameLabel
                        anchors.centerIn: parent
                        text: scr.name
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

                // ---- 模式 ----
                GroupBox {
                    title: qsTr("Mode")
                    Layout.fillWidth: true
                    visible: display.screens.length > 1
                    RowLayout {
                        anchors.fill: parent
                        ComboBox {
                            flat: true
                            textRole: "text"
                            valueRole: "value"
                            model: root.modeModel()
                            currentIndex: root.indexOfMode(model, display.displayMode)
                            onActivated: {
                                if (display.displayMode !== currentValue)
                                    display.displayMode = currentValue
                            }
                        }
                    }
                }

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
                    GridLayout {
                        anchors.fill: parent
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
                                Text {
                                    text: itemData.name
                                    color: palette.text
                                    Layout.preferredWidth: 120
                                }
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
            }
        }
    }
}
