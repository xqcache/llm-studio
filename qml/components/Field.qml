import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: box
    selectByMouse: true
    implicitHeight: 35
    leftPadding: 11
    rightPadding: 11
    color: win.colors.text
    placeholderTextColor: win.colors.muted
    font.pixelSize: 13
    background: Rectangle {
        color: win.colors.panel
        radius: 8
        border.color: box.activeFocus ? win.colors.focus : win.colors.border
    }
}
