import QtQuick

Rectangle {
    id: box
    property string text
    property color ink: win.colors.accent
    implicitWidth: label.implicitWidth + 16
    implicitHeight: 23
    color: win.colors.selected
    radius: 7
    LabelText {
        id: label
        anchors.centerIn: parent
        text: box.text
        color: box.ink
        font.pixelSize: 12
        font.weight: Font.Medium
    }
}
