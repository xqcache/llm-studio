import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Card {
    id: picker
    objectName: "appearanceSelector"
    readonly property var modes: ["system", "light", "dark"]
    readonly property int selected: Math.max(0, modes.indexOf(win.appearance))
    readonly property int previewWidth: Math.floor(Math.min(win.compact ? 210 : 248, width * 0.25))
    readonly property int previewHeight: Math.round(previewWidth * 0.58)
    implicitHeight: previewHeight + (win.compact ? 66 : 82)
    signal pick(int pos)
    onPick: pos => studio.setViewOption("appearance", modes[pos])

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Math.round(width * 0.023)
        anchors.rightMargin: anchors.leftMargin
        spacing: 0
        Repeater {
            model: [qsTr("跟随系统"), qsTr("浅色"), qsTr("深色")]
            delegate: AbstractButton {
                id: choice
                required property int index
                required property string modelData
                objectName: "theme-" + picker.modes[index]
                Accessible.name: modelData
                Accessible.role: Accessible.RadioButton
                Accessible.checked: selected
                readonly property bool selected: index === picker.selected
                readonly property color highlight: win.darkMode ? "#72adff" : "#2866f4"
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                hoverEnabled: true
                padding: 0
                onClicked: picker.pick(index)
                Keys.onLeftPressed: picker.pick(Math.max(0, picker.selected - 1))
                Keys.onRightPressed: picker.pick(Math.min(2, picker.selected + 1))
                contentItem: Column {
                    spacing: 8
                    topPadding: Math.max(0, (height - picker.previewHeight - 42) / 2)
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: picker.previewWidth + 14
                        height: picker.previewHeight + 14
                        radius: 17
                        color: "transparent"
                        border.width: choice.selected ? 3 : 2
                        border.color: choice.selected ? choice.highlight :
                            choice.visualFocus || choice.hovered ? win.colors.strongBorder : "transparent"
                        Behavior on border.color { ColorAnimation { duration: win.motion ? 125 : 0 } }

                        Canvas {
                            anchors.fill: parent
                            anchors.margins: 7
                            antialiasing: true
                            onWidthChanged: requestPaint()
                            onHeightChanged: requestPaint()
                            onPaint: {
                                const c = getContext("2d")
                                c.reset()
                                c.scale(width / 240, height / 140)
                                function box(x, y, w, h, r, color) {
                                    c.beginPath()
                                    c.roundedRect(x, y, w, h, r, r)
                                    c.fillStyle = color
                                    c.fill()
                                }
                                function preview(dark, x, w) {
                                    c.save()
                                    c.beginPath()
                                    c.rect(x, 0, w, 140)
                                    c.clip()
                                    const sky = c.createLinearGradient(0, 0, 236, 90)
                                    sky.addColorStop(0, dark ? "#141942" : "#6898fc")
                                    sky.addColorStop(0.62, dark ? "#49235f" : "#87cfff")
                                    sky.addColorStop(1, dark ? "#953378" : "#c6dff4")
                                    c.fillStyle = sky
                                    c.fillRect(0, 0, 240, 140)
                                    const bands = dark ? ["#a48ae8","#756fab","#434664"] : ["#8bcbff","#789af6","#726ccd"]
                                    for (let i = 0; i < 3; ++i) {
                                        const y = i * 33
                                        const wave = c.createLinearGradient(0, 36, 240, 145)
                                        wave.addColorStop(0, bands[i])
                                        wave.addColorStop(1, (dark ? ["#7e63eb","#504c8b","#282d50"] : ["#67b5fd","#537ff2","#514ac7"])[i])
                                        c.fillStyle = wave
                                        c.beginPath()
                                        c.moveTo(0, 45 + y)
                                        c.bezierCurveTo(90, y, 112, 133 + y, 240, 22 + y)
                                        c.lineTo(240, 140)
                                        c.lineTo(0, 140)
                                        c.fill()
                                    }
                                    for (let s = 4; s > 0; --s)
                                        box(38-s, 24-s/2, 164+2*s, 98+s*1.6, 9+s, "#0a000020")
                                    box(38, 22, 164, 98, 9, dark ? "#222636" : "#ffffff")
                                    box(38, 22, 55, 98, 9, dark ? "#3a4055" : "#e7ecf7")
                                    c.fillStyle = dark ? "#3a4055" : "#e7ecf7"
                                    c.fillRect(79, 22, 14, 98)
                                    for (let i = 0; i < 3; ++i) {
                                        box(46 + i*8, 30, 4.5, 4.5, 2.25, ["#ff6058","#ffbd44","#16ac71"][i])
                                        box(103, 47+i*18, 83, 9, 4.5, dark ? "#555d72" : "#e8ecf3")
                                    }
                                    box(46, 47, 39, 12, 4, "#296af5")
                                    c.restore()
                                }
                                c.beginPath()
                                c.roundedRect(0, 0, 240, 140, 10, 10)
                                c.clip()
                                if (choice.index === 0) {
                                    preview(false, 0, 120)
                                    preview(true, 120, 120)
                                } else preview(choice.index === 2, 0, 240)
                            }
                        }
                    }
                    LabelText {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: choice.modelData
                        font.weight: Font.DemiBold
                        color: choice.selected ? choice.highlight : win.colors.text
                    }
                }
            }
        }
    }
}
