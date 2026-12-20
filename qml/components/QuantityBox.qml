import QtQuick
import QtQuick.Controls.Basic

SpinBox {
    id: box
    implicitWidth: 116
    implicitHeight: 32
    leftPadding: 34
    rightPadding: 34
    hoverEnabled: true
    component Step: Rectangle {
        required property bool increase
        implicitWidth: 30
        implicitHeight: 28
        y: 2
        x: increase ? box.width - width - 2 : 2
        radius: 6
        color: (increase ? box.up.pressed : box.down.pressed) ? win.colors.pressed :
               (increase ? box.up.hovered : box.down.hovered) ? win.colors.selected : "transparent"
        LabelText {
            anchors.centerIn: parent
            text: parent.increase ? "+" : "−"
            font.pixelSize: 18
            color: parent.enabled ? win.colors.accent : win.colors.strongBorder
        }
    }
    up.indicator: Step { increase: true }
    down.indicator: Step { increase: false }
    contentItem: LabelText {
        text: box.displayText
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: 8
        color: win.colors.window
        border.color: box.visualFocus ? win.colors.focus : box.hovered ? win.colors.strongBorder : win.colors.border
    }
}
